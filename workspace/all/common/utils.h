#ifndef UTILS_H
#define UTILS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "file_util.h" // mkdir_p_mode, mkdir_parent_mode, allocFileCapped

extern volatile bool app_quit;
void sig_handler(int sig);
void setup_signal_handlers(void);

int prefixMatch(char* pre, const char* str);
int suffixMatch(char* suf, const char* str);
int exactMatch(const char* str1, const char* str2);
int containsString(char* haystack, char* needle);
int hide(char* file_name);

char* splitString(char* str, const char* delim);
char* replaceString2(const char* orig, char* rep, char* with);
int replaceString(char* line, size_t buf_size, const char* search, const char* replace);
// In place: ' -> '\'' for use inside a single-quoted shell argument. If the
// result does not fit in buf_size the string is emptied (never half-escaped).
char* escapeSingleQuotes(char* str, size_t buf_size);
// POSIX shell single-quoting (' -> '\'').
// shellEscapeQuotes writes the escaped body WITHOUT the surrounding quotes
// (the caller wraps it in '...'); returns its length, or -1 with dst = ""
// when it does not fit in dst_size. shellQuoteAlloc returns a malloc'd,
// fully quoted argument ('...'), or NULL on OOM; NULL src quotes as ''.
int shellEscapeQuotes(char* dst, size_t dst_size, const char* src);
char* shellQuoteAlloc(const char* src);
void truncateString(char* string, size_t max_len);
void wrapString(char* string, size_t max_len, size_t max_lines);
size_t trimString(char* out, size_t len, const char* str, bool first);
void removeParentheses(char* str_out, const char* str_in);
void serializeTime(char* dest_str, int nTime);
// Format duration as HH:MM:SS or MM:SS
void format_time(char* buf, int seconds);
int countChar(const char* str, char ch);
char* removeExtension(const char* myStr);
const char* baseName(const char* filename);
void folderPath(const char* filePath, char* folder_path);
void cleanName(char* name_out, const char* file_name);
bool pathRelativeTo(char* path_out, const char* dir_from, const char* file_to);

bool isFileExtension(const char* dot);
void getDisplayName(const char* in_name, char* out_name);
void getEmuName(const char* in_name, char* out_name);
void getEmuPath(char* emu_name, char* pak_path);

void normalizeNewline(char* line);
void trimTrailingNewlines(char* line);
void trimSortingMeta(char** str);

void mkdir_p(const char* path);
bool exists(char* path);
void touch(char* path);
int toggle(char* path); // creates or removes file
void putFile(char* path, char* contents);
int writeFileAtomic(const char* path, const char* data, size_t len); // tmp+fsync+rename; returns 1 on success
// Extract a JSON string value for `key` ("key":"value" or "key": "value") into out; returns out or NULL.
const char* json_extract_string(const char* json, const char* key, char* out, size_t out_size);
char* allocFile(char* path); // caller must free
void getFile(char* path, char* buffer, size_t buffer_size);
// Simple Mode PIN: reads SIMPLE_MODE_PATH's content. Returns true when the
// file holds exactly 4 ASCII digits (trailing whitespace ignored) and copies
// them NUL-terminated into pin_out (pass NULL to just probe). An empty or
// malformed file is a legacy enable flag: simple mode without a PIN gate.
// The length 4 must stay in sync with PINDIALOG_PIN_LEN (ui_pindialog.h).
bool SimpleMode_readPin(char pin_out[5]);
void putInt(char* path, int value);
int getInt(char* path);

// Run `cmd` via popen, capturing stdout into `output` (silently truncated,
// NUL-terminated; `output` may be NULL). Returns the command's exit code via
// WEXITSTATUS, or -1 if popen fails.
int run_cmd_capture(const char* cmd, char* output, size_t output_len);

uint64_t getMicroseconds(void);

int clamp(int x, int lower, int upper);


// Percent-encode src into dst (form style: space -> '+', unreserved kept, rest
// %XX). dst must hold up to 3x src plus a NUL; encoding stops early if it would
// overflow dst_size.
void urlEncode(const char* src, char* dst, size_t dst_size);

// DJB2 over the string's bytes (unsigned); used for cache filenames and hash buckets
unsigned int hashString(const char* str);

// <dir-of-rom>/.media/<basename-without-extension>.png ("." dir if rom_path has no slash); for a folder (a folder
// game) its whole name, dots included, as the scraper and the companion app name its art
void ROM_mediaArtPath(const char* rom_path, char* out, size_t out_size);
// ROM_mediaArtPath with a variant subfolder: "screenshot" / "boxart" live in
// <console>/.media/<variant>/<game>.png; NULL or "" gives the root mix path.
void ROM_mediaArtVariantPath(const char* rom_path, const char* variant,
							 char* out, size_t out_size);
// ROM_mediaArtVariantPath for a path that may be gone from disk (a deleted game): `folder` says what it was.
void ROM_mediaArtVariantPathAs(const char* rom_path, bool folder, const char* variant,
							   char* out, size_t out_size);
// True when the game art at `path` (a built .media/...png path) exists, as named or as the same name with
// .jpg or .jpeg (the companion app stores some fetched art as JPEG); `path` is then rewritten to the file
// found. A miss leaves `path` as given. Only for reading art: paths art is written to stay .png.
bool ROM_artExists(char* path, size_t size);
// Path the game lists should display for an ArtType (config.h). With
// `fallback_to_mix`, a missing variant resolves to the root mix composite
// (older libraries keep showing art); without it, `out` is left on the
// nonexistent variant path so the caller shows no art at all. A disc of a
// folder game (Home's recents and pins store the .m3u) also finds the variant
// beside its folder. When the path it would give does not exist, a PICO-8
// .p8.png cart gives its own ROM path (the cartridge picture), or for the
// screenshot (art_type 1) its label path (ROM_cartLabelPath). Always fills `out`.
void ROM_displayArtPath(const char* rom_path, int art_type, bool fallback_to_mix,
						char* out, size_t out_size);
// ROM_mediaArtPath, existence-checked, with multi-disc fallback to
// <parent>/.media/<containing-folder>.png, then a .p8.png cart's own ROM path (the cartridge
// picture). Returns whether the path in `out` exists.
bool ROM_findArt(const char* rom_path, char* out, size_t out_size);
// The game's screenshot for the views: .media/screenshot/<name>.png (scraped), else the root
// .media/<name>.png (PortMaster's convention, hand-made art, older libraries); for a disc of a
// folder game, then the same two beside its folder; last, a .p8.png cart's label path (the
// picture printed on the cart, ROM_cartLabelPath). false = none exists; out then names the
// screenshot path, so a caller can still key a cache on it.
bool ROM_findScreenshot(const char* rom_path, char* out, size_t out_size);
// Existence-checked lookup for a specific .media/<variant>/ picture (e.g. "square", "landscape",
// "portrait", "hero", "boxart2d"), including a folder game's disc beside its folder.
bool ROM_findArtVariant(const char* rom_path, const char* variant, char* out, size_t out_size);
// A small thumbnail's picture (the tools' game rows): .media/square/ -> .media/boxart2d/ -> ROM_findScreenshot().
bool ROM_findThumbArt(const char* rom_path, char* out, size_t out_size);
// Full-screen background picture: .media/hero/ -> .media/landscape/ -> ROM_findScreenshot().
bool ROM_findBackgroundArt(const char* rom_path, char* out, size_t out_size);
// Game info JSON path (.media/info/<base>.json), including a folder game's disc beside its folder.
// Returns true if the JSON file exists on disk.
bool ROM_findInfoJson(const char* rom_path, char* out, size_t out_size);
// Whether the game has art of its own (scraped, fetched or hand-made): screenshot, root picture,
// 3D/2D box art, or SteamGridDB variants. A .p8.png cart's own picture or label never counts.
bool ROM_hasRealArt(const char* rom_path);
// The List's game picture for `art`, a GAME_LIST_ART_* value (config.h: 0 Screenshot, 1 Mix, 2 2D box art, 3 Wheel,
// 4 3D box art; an int so utils.c stays free of config.h). A fitted picture found (true): Mix = .media/mix/<name>.png,
// else the legacy root .media/<name>.png (older libraries, Ports); 2D box art = .media/boxart2d/; Wheel =
// .media/wheel/; 3D box art = .media/boxart/; each also beside the folder for a folder game's disc. Otherwise ROM_findScreenshot's pick (false), as for Screenshot
// (a .p8.png cart's label included).
bool ROM_findListArt(const char* rom_path, int art, char* out, size_t out_size);
// A PICO-8 .p8.png cart's label, the 128x128 picture printed on the cart, as a screenshot slot shows it: the ROM path
// with CART_LABEL_MARK appended. Never a file on the card (nothing checks it with exists()): it keys the caches apart
// from the whole cart, and CartLabel_load (cart_label.h) reads it. false (out untouched) when rom_path is not a .p8.png
// name or the label path does not fit out_size; the cart is not checked for on disk.
#define CART_LABEL_MARK "#label"
bool ROM_cartLabelPath(const char* rom_path, char* out, size_t out_size);
// true when `path` is a label path (ROM_cartLabelPath); `cart` then names the cart it is cut from.
bool ROM_cartLabelCart(const char* path, char* cart, size_t cart_size);

// Native PICO-8: true when Bios/P8 (checked first) or Bios/PICO under the runtime root holds both pico8_64 and
// pico8.dat; dir_out gets that folder (no trailing slash). The answer is cached for the process.
bool PICO8_findRuntime(char* dir_out, size_t size);
// Forgets the cached PICO8_findRuntime answer (tests).
void PICO8_resetRuntimeCache(void);
// Points PICO8_findRuntime at another card root (default SDCARD_PATH) and resets the cache (tests).
void PICO8_setRuntimeRoot(const char* sdcard_root);
// The tag a resume marker is stored under: "P8" becomes "P8-native" while the native runtime is present, so its
// markers stay apart from fake-08's; every other tag is copied unchanged.
void ROM_resumeTag(const char* emu_name, char* out, size_t size);

// Folder-named .m3u: /Roms/PSX/Game/disc1.bin -> /Roms/PSX/Game/Game.m3u.
// Writes the candidate path to m3u_path; returns whether it exists.
bool M3U_findForRom(const char* rom_path, char* m3u_path, size_t m3u_size);
// Calls fn once per existing disc (paths resolved relative to the m3u's dir),
// index counts existing discs from 0. fn returns false to stop early.
// Returns the number of discs passed to fn.
typedef bool (*M3U_DiscFn)(const char* disc_path, int index, void* ctx);
int M3U_forEachDisc(const char* m3u_path, M3U_DiscFn fn, void* ctx);

#endif
