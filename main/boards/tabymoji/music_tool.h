#ifndef TABYMOJI_MUSIC_TOOL_H_
#define TABYMOJI_MUSIC_TOOL_H_

// Registers the `self.music.play` MCP tool. It asks the music proxy (tools/music-proxy) to
// resolve a YouTube track and then plays the returned Ogg/Opus stream.
void RegisterTabymojiMusicTool();

#endif  // TABYMOJI_MUSIC_TOOL_H_
