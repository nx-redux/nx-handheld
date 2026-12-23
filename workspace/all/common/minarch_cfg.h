#ifndef MINARCH_CFG_H
#define MINARCH_CFG_H

// Shared minarch `.cfg` key/value, `-key = val` lock, and (base, device) tier
// mechanics used by minarch/ma_config.c and emu-options/opts_minarch.c.
// Pure libc + file_util.h (no SDL, no defines.h).

#include <stdbool.h>
#include <stddef.h>

#define MINARCH_CFG_LINE_MAX 1024

// Paired (base, device-override) cfg text buffers for one tier
// (e.g. default.cfg + default-brick.cfg).
typedef struct {
	char* base; // malloc'd text, or NULL
	char* dev;	// malloc'd device-override text, or NULL
} MinarchCfgTier;

// Returns getenv("DEVICE"), or NULL when unset or empty ("").
const char* MinarchCfg_deviceTag(void);

// Formats user-tier path:
//   alt_name == NULL -> "<config_dir>/minarch[-<device_tag>].cfg"
//   alt_name != NULL -> "<config_dir>/<alt_name>[-<device_tag>].cfg"
// Returns false if config_dir is NULL/empty or output would truncate out_size.
bool MinarchCfg_userPath(const char* config_dir, const char* alt_name,
						 const char* device_tag, char* out, size_t out_size);

// Copy current line at `cursor` into `buf` (NUL-terminated, truncated if >= buf_size)
// and return raw byte length in `cursor` (including '\n' if present).
size_t MinarchCfg_peekLine(const char* cursor, char* buf, size_t buf_size);

// Split a mutable line in-place on exact " = " anchored at column 0 (optional
// leading '-'). Strips trailing '\r'/'\n' only (preserves trailing spaces).
// Returns false for non-matching lines.
bool MinarchCfg_parseLine(char* line, char** out_key, char** out_val, bool* out_locked);

// Lookup first matching `key` in `cfg` (Config_getValue contract).
// If matched and prefixed with '-', sets *out_lock = 1 (never clears *out_lock
// if unprefixed). Copies value (without '\r'/'\n') into out_value (up to
// out_size - 1 bytes). Returns 1 on hit, 0 on miss.
int MinarchCfg_getValue(const char* cfg, const char* key, char* out_value, size_t out_size, int* out_lock);

// Evaluate `key` across a (base, dev) tier pair:
// - absent in both -> returns false (*out_tier_locked untouched)
// - in base only   -> out_value = base val, *out_tier_locked = base locked
// - in dev         -> out_value = dev val,  *out_tier_locked = dev locked (unlocks base if dev has no '-')
bool MinarchCfg_getTierValue(const MinarchCfgTier* tier, const char* key,
							 char* out_value, size_t out_size, bool* out_tier_locked);

// Load "<dir>/<stem>.cfg" into t->base and (when device_tag non-empty)
// "<dir>/<stem>-<device_tag>.cfg" into t->dev.
void MinarchCfgTier_loadDir(MinarchCfgTier* t, const char* dir, const char* stem, const char* device_tag);

// Load shell-resolved path: if resolved_path is "<dir>/<stem>-<dev>.cfg", loads
// sibling "<dir>/<stem>.cfg" into t->base and resolved_path into t->dev;
// otherwise loads resolved_path into t->base and sets t->dev = NULL.
void MinarchCfgTier_loadResolved(MinarchCfgTier* t, const char* resolved_path, const char* stem);

// Transform raw presets.cfg tier buffers in-place into GamePreset_extract(raw, game_id) snippets.
void MinarchCfgTier_extractPreset(MinarchCfgTier* t, const char* game_id);

void MinarchCfgTier_free(MinarchCfgTier* t);

#endif // MINARCH_CFG_H
