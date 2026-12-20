#ifndef MA_GAME_PRESET_H
#define MA_GAME_PRESET_H

#include <stdbool.h>
#include <stddef.h>

// Normalizes a game/disc ID to uppercase ASCII alphanumeric characters
// (stripping dashes, spaces, and punctuation). Example: "ULUS-10469" -> "ULUS10469".
// Returns true if the normalized ID is non-empty and fits in out_size.
bool GamePreset_normalizeId(const char* raw, char* out, size_t out_size);

// Detects a canonical game ID for a ROM path.
// Currently supports PSP images:
//   - ISO-9660 (.iso) via UMD_DATA.BIN
//   - CISO (.cso) via compressed sector read + UMD_DATA.BIN
//   - CHD (.chd, both CD and DVD hunks, when compiled with HAS_CHDR)
//   - PSN EBOOT (.pbp) via PARAM.SFO DISC_ID
//   - Filename fallback for bracketed serials like "[ULUS-10469]"
// Returns true and writes the normalized ID to out_id on success.
bool GamePreset_detectId(const char* rom_path, const char* core_tag, char* out_id, size_t out_size);

// Extracts the key=value lines belonging to sections matching `game_id` from a
// sectioned presets.cfg buffer. Section headers accept comma-separated IDs:
//   [ULUS10469, ULES01384, ULJM05621]
// ID matching is case-insensitive and ignores dashes/spaces.
// Returns a heap-allocated NUL-terminated cfg snippet (caller frees), or NULL
// if no section matched or contained any non-comment lines.
char* GamePreset_extract(const char* presets_text, const char* game_id);

#endif // MA_GAME_PRESET_H
