#ifndef MAP_ALIAS_H
#define MAP_ALIAS_H

// Unified map.txt alias parser, single-key lookup, and atomic line-rewrite
// mutators (shared by nextui, minarch, scraper, and imageviewer).
// Pure libc + file_util.h (no SDL, no api.h).

#include <stdbool.h>
#include <stddef.h>

// Parse one mutable line from map.txt ("<key>\t<alias>[\t<extra>]"):
// strips CR/LF, splits on first '\t', cuts alias at any second '\t', trims
// trailing whitespace from alias, and rejects empty keys or empty/blank aliases.
bool MapAlias_parseLine(char* line, char** out_key, char** out_val);

// Stream-visit every valid (key, val) entry in a map.txt file (no fixed line
// truncation). Return false from cb to stop early (first match wins); return
// true to visit all entries. Returns false if the file cannot be opened.
typedef bool (*MapAliasVisitFn)(const char* key, const char* val, void* ctx);
bool MapAlias_readFile(const char* map_path, MapAliasVisitFn cb, void* ctx);

// Buffer variant of MapAlias_readFile (for pre-loaded text).
void MapAlias_readBuffer(const char* text, MapAliasVisitFn cb, void* ctx);

// Single-key lookup in `map_path` (first match wins); writes into `out`.
bool MapAlias_lookup(const char* map_path, const char* key, char* out, size_t out_size);

// Single-key lookup in a pre-loaded map.txt buffer (first match wins).
bool MapAlias_lookupBuffer(const char* text, const char* key, char* out, size_t out_size);

// Convenience for ROM path lookup: looks up basename(rom_path) in
// "<dirname(rom_path)>/map.txt". Returns false when rom_path has no '/'.
bool MapAlias_forPath(const char* rom_path, char* out, size_t out_size);

// Pure line-rewrite filter (map_key = true matches key before first '\t';
// map_key = false matches the whole line without CR/LF). Caller frees return.
char* LineRewrite_filter(const char* data, size_t len, const char* key, bool map_key,
						 const char* replacement, bool append_if_absent,
						 size_t* out_len, bool* changed);

// Atomically rewrite matching lines in `path` via LineRewrite_filter +
// file_write_atomic. Returns 1 if rewritten, 0 if unchanged, -1 on I/O error.
int MapFile_rewriteLines(const char* path, const char* key, bool map_key,
						 const char* replacement, bool append_if_absent);

// Upsert "<key>\t<value>\n" in `map_path` atomically. Returns false on error.
bool MapFile_setAlias(const char* map_path, const char* key, const char* value);

// Remove all lines keyed by `key` from `map_path` (no-op if file/key absent).
void MapFile_dropKey(const char* map_path, const char* key);

#endif // MAP_ALIAS_H
