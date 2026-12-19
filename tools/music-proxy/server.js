#!/usr/bin/env node
// Music proxy for the Tabymoji board (no API keys, no npm dependencies).
//
//   GET /prepare?q=<search or URL>&src=youtube   -> {"title": "...", "stream": "/stream/<id>.ogg"}
//   GET /stream/<id>.ogg                         -> mono Ogg/Opus (24 kHz, 60 ms frames)
//
// Requires `yt-dlp` and `ffmpeg` (with libopus) on PATH.
// The device cannot decode YouTube itself, so /prepare resolves the track once (slow, 2-6 s)
// and /stream then starts immediately, which fits the firmware's 5 s HTTP timeout.

'use strict';
const http = require('http');
const crypto = require('crypto');
const { spawn, execFile } = require('child_process');

const PORT = parseInt(process.env.PORT || '8787', 10);
const HOST = process.env.HOST || '0.0.0.0';
const YTDLP = process.env.YTDLP || 'yt-dlp';
const FFMPEG = process.env.FFMPEG || 'ffmpeg';
const SAMPLE_RATE = process.env.SAMPLE_RATE || '24000';
const BITRATE = process.env.BITRATE || '32k';
const MAX_Q = 300;
const TTL_MS = 10 * 60 * 1000;

const tracks = new Map(); // id -> { url, headers, title, expires }

function sweep() {
  const now = Date.now();
  for (const [id, t] of tracks) if (t.expires < now) tracks.delete(id);
}
setInterval(sweep, 60 * 1000).unref();

function resolveYoutube(q) {
  const isUrl = /^https?:\/\//i.test(q);
  const target = isUrl ? q : `ytsearch1:${q}`;
  const args = ['-j', '--no-playlist', '--no-warnings', '-f', 'bestaudio/best', target];
  return new Promise((resolve, reject) => {
    execFile(YTDLP, args, { timeout: 30000, maxBuffer: 16 * 1024 * 1024 }, (err, stdout, stderr) => {
      if (err) return reject(new Error((stderr || err.message).split('\n').filter(Boolean).pop() || 'yt-dlp failed'));
      try {
        const line = stdout.split('\n').find((l) => l.trim().startsWith('{'));
        const info = JSON.parse(line);
        if (!info.url) throw new Error('no media url');
        resolve({ url: info.url, headers: info.http_headers || {}, title: info.title || q });
      } catch (e) {
        reject(new Error('could not parse yt-dlp output'));
      }
    });
  });
}

const sources = { youtube: resolveYoutube, yt: resolveYoutube };

function sendJson(res, code, obj) {
  const body = JSON.stringify(obj);
  res.writeHead(code, { 'Content-Type': 'application/json; charset=utf-8', 'Content-Length': Buffer.byteLength(body) });
  res.end(body);
}

const server = http.createServer(async (req, res) => {
  const u = new URL(req.url, 'http://x');

  if (u.pathname === '/prepare') {
    const q = (u.searchParams.get('q') || '').trim().slice(0, MAX_Q);
    const src = (u.searchParams.get('src') || 'youtube').toLowerCase();
    if (!q) return sendJson(res, 400, { error: 'empty query' });
    const resolver = sources[src];
    if (!resolver) return sendJson(res, 400, { error: `unknown source: ${src}` });
    try {
      const t = await resolver(q);
      const id = crypto.randomBytes(8).toString('hex');
      tracks.set(id, { ...t, expires: Date.now() + TTL_MS });
      console.log(`[prepare] ${src}: "${q}" -> ${t.title}`);
      return sendJson(res, 200, { title: t.title, stream: `/stream/${id}.ogg` });
    } catch (e) {
      console.error('[prepare] failed:', e.message);
      return sendJson(res, 502, { error: e.message });
    }
  }

  const m = u.pathname.match(/^\/stream\/([0-9a-f]{16})\.ogg$/);
  if (m) {
    const t = tracks.get(m[1]);
    if (!t) return sendJson(res, 404, { error: 'unknown or expired track' });
    const hdr = Object.entries(t.headers).map(([k, v]) => `${k}: ${v}`).join('\r\n') + '\r\n';
    const args = [
      '-hide_banner', '-loglevel', 'error',
      '-headers', hdr,
      '-reconnect', '1', '-reconnect_streamed', '1', '-reconnect_delay_max', '5',
      '-i', t.url, '-vn', '-ac', '1', '-ar', SAMPLE_RATE,
      '-c:a', 'libopus', '-b:a', BITRATE, '-application', 'audio', '-frame_duration', '60',
      '-f', 'ogg', 'pipe:1',
    ];
    const ff = spawn(FFMPEG, args, { stdio: ['ignore', 'pipe', 'pipe'] });
    res.writeHead(200, { 'Content-Type': 'audio/ogg', 'Cache-Control': 'no-store' });
    res.flushHeaders();
    ff.stdout.pipe(res);
    ff.stderr.on('data', (d) => process.stderr.write(`[ffmpeg] ${d}`));
    ff.on('error', (e) => { console.error('[stream] ffmpeg spawn failed:', e.message); res.destroy(); });
    ff.on('close', () => res.end());
    res.on('close', () => ff.kill('SIGKILL'));
    console.log(`[stream] ${t.title}`);
    return;
  }

  sendJson(res, 404, { error: 'not found' });
});

server.listen(PORT, HOST, () => console.log(`music proxy on http://${HOST}:${PORT}`));
