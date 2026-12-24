#ifndef M3U_EXT_H
#define M3U_EXT_H

// Extended M3U (#EXTM3U / #EXTINF) streaming line parser and attribute/title
// helpers shared by mediaplayer/m3u.c and musicplayer/playlist_m3u.c.
// Pure libc + str_trim.h (no SDL, no defines.h).

#include <stdbool.h>
#include <stddef.h>

// Extract attr="value" from an #EXTINF line into out (NUL-terminated when
// out_sz > 0). Returns:
//   1  if found and value fits in out_sz (val_len < out_sz)
//  -1  if found but value was truncated to fit out_sz - 1
//   0  if absent or malformed (out set to "")
int M3UExt_getAttr(const char* extinf_line, const char* attr, char* out, size_t out_sz);

// Extract the display title after the first comma outside quoted attributes
// (falling back to the last comma on unbalanced quotes or a comma preceding
// attributes). Strips leading spaces/tabs and trailing CR/LF/spaces.
// Returns false with out = "" when extinf_line has no comma or the title is empty.
bool M3UExt_getTitle(const char* extinf_line, char* out, size_t out_sz);

// Callback invoked for every non-empty, non-comment URI line in an M3U file.
// Return false to stop scanning early; return true to continue.
typedef bool (*M3UExtEntryFn)(const char* uri, const char* extinf_line, bool has_extinf, void* ctx);

// Stream-parse an M3U file. Lines longer than the internal 2048-byte buffer
// are drained to the next newline so huge #EXTINF tails are never mistaken
// for URIs. Returns false when path is NULL or cannot be opened; true otherwise.
bool M3UExt_parseFile(const char* path, M3UExtEntryFn cb, void* ctx);

#endif // M3U_EXT_H
