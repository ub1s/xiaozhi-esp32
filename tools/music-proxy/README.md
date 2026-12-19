# Tabymoji music proxy

Small Node.js service (no npm packages, no API keys) that lets the Tabymoji board play music from YouTube.
The ESP32-C3 can't decode YouTube streams, so this service resolves a track with `yt-dlp` and re-encodes it with
`ffmpeg` to mono Ogg/Opus (24 kHz, 60 ms frames), which the firmware already knows how to play.

## Run

Install `node` (18+), `yt-dlp` and `ffmpeg` (with libopus), then:

    node server.js

Env vars: `PORT` (8787), `HOST` (0.0.0.0), `BITRATE` (32k), `SAMPLE_RATE` (24000).

Check it from a PC: `http://localhost:8787/prepare?q=daft punk one more time`, then open the returned `stream` path
in VLC.

## Point the board at it

Set `CONFIG_TABYMOJI_MUSIC_PROXY_URL="http://<pc-ip>:8787"` (menuconfig → Xiaozhi Assistant, or `sdkconfig_append`
in `main/boards/tabymoji/config.json`). The proxy has no authentication, so keep it on your LAN.

Then say e.g. "play Daft Punk One More Time". Press the BOOT button to stop playback.

Keep yt-dlp updated (`yt-dlp -U`): YouTube changes often.
