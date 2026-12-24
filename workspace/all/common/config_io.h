#ifndef CONFIG_IO_H
#define CONFIG_IO_H

// Pure buffer/file I/O helpers for minuisettings.txt (line-key matching,
// merge-preserving serialization, and JSON string escaping). Used by config.c
// and directly host-testable.

#include <stdbool.h>
#include <stddef.h>

#define CFG_FILE_MAX 16384

// Resolve active settings file path: $SHARED_USERDATA_PATH/minuisettings.txt,
// falling back to compile-time SHARED_USERDATA_PATH "/minuisettings.txt".
void CFG_settingsPath(char* out, size_t cap);

// Find "key=<int>" at the start of a line in a settings-file buffer and parse
// the decimal integer value. `key_eq` must include '='.
bool CFG_fileKeyInt(const char* buf, const char* key_eq, int* out);

// Length of the key portion ("key=...") of a line, or -1 if it has none.
int CFG_lineKeyLen(const char* line, size_t len);

// Merge canonical serialization `ours` into existing file text `old_buf`:
// - Known keys take their new value in their on-disk order (duplicates collapsed).
// - Unknown keys and comments/blank lines stay verbatim.
// - Known keys missing from `old_buf` are appended in canonical order.
// Returns true and sets *out_len on success; false on OOM or buffer overflow
// (caller should fall back to writing `ours` directly).
bool CFG_mergeSerialized(const char* old_buf, size_t old_len, const char* ours,
						 char* merged, size_t merged_cap, size_t* out_len);

// Format `src` as a double-quoted JSON string literal into `dst`, escaping
// '"', '\\', and control bytes < 0x20. Always NUL-terminated and closed with '"'.
void CFG_formatJsonString(const char* src, char* dst, size_t dst_cap);

#endif // CONFIG_IO_H
