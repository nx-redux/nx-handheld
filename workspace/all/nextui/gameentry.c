#include "gameentry.h"

#include "defines.h"
#include "utils.h"
#include "content.h"
#include "gamelist_text.h"

#include <string.h>

// A folder under Roms that may be a folder game (told from its path alone). A console dir is a library, never a game —
// even if it happens to contain a playlist named after itself.
bool GameEntry_isRomsFolder(const Entry* entry) {
	return entry && entry->type == ENTRY_DIR && prefixMatch(ROMS_PATH, entry->path) && !isConsoleDir(entry->path);
}

// A "folder game" is an ENTRY_DIR under Roms containing a folder-named .cue
// or .m3u (multi-disc game); opening it auto-launches disc 1, so the context
// menu treats it like a ROM. Fills game_file_out (>= MAX_PATH) with the
// resolved cue/m3u — the entry's effective ROM file for all actions.
bool GameEntry_folderGame(const Entry* entry, char* game_file_out) {
	return GameEntry_isRomsFolder(entry) && dirGameFile(entry->path, game_file_out) != 0;
}

bool GameEntry_isFolderGame(Entry* entry) {
	char game_file[MAX_PATH];
	return GameEntry_folderGame(entry, game_file);
}

// True when `path` is the folder-named .cue/.m3u of its parent dir (GameListText_folderGameParent) — the file
// that makes the parent a folder game. Fills parent_out (>= MAX_PATH) with the parent dir path.
bool GameEntry_isFolderGameFile(const char* path, char* parent_out) {
	return GameListText_folderGameParent(path, ROMS_PATH, parent_out, MAX_PATH);
}

// Resolve <emu-pak-dir>/<file> for `entry` — a file an emu pak ships
// beside its launch.sh to opt into a feature. Returns false if no pak path can
// be formed.
bool GameEntry_emuFilePath(Entry* entry, const char* file, char* out_path) {
	char emu_name[MAX_PATH];
	getEmuName(entry->path, emu_name);
	getEmuPath(emu_name, out_path);
	char* slash = strrchr(out_path, '/');
	if (!slash)
		return false;
	strcpy(slash + 1, file); // replaces "launch.sh"; same dir
	return true;
}

// Single-slot, per-entry-path cache of a marker probe: does `entry`'s owning emu
// pak ship `marker` beside its launch.sh? The result (including false for
// ineligible paths) is cached — these are called from the input poll and the
// hint bar every frame — so the same entry is never re-stat'd.
static bool entryEmuMarker(Entry* entry, const char* marker, char* cache_path, bool* cache_val) {
	if (!entry)
		return false;
	if (exactMatch(cache_path, entry->path))
		return *cache_val;
	strncpy(cache_path, entry->path, MAX_PATH - 1);
	cache_path[MAX_PATH - 1] = '\0';
	*cache_val = false;
	// eligibility lands in the cache too (false for ineligible paths) so the
	// per-frame hint bar never re-stats folder-game probes for the same entry
	char game_file[MAX_PATH];
	if (entry->type != ENTRY_ROM && !GameEntry_folderGame(entry, game_file))
		return false;
	if (!prefixMatch(ROMS_PATH, entry->path))
		return false;
	char pak_path[MAX_PATH];
	if (GameEntry_emuFilePath(entry, marker, pak_path))
		*cache_val = exists(pak_path);
	return *cache_val;
}

// Netplay-capable = the entry's owning emu pak ships a "netplay" marker file
// beside its launch.sh.
static char netplay_cap_path[MAX_PATH] = {0};
static bool netplay_cap = false;
bool GameEntry_netplayCapable(Entry* entry) {
	return entryEmuMarker(entry, "netplay", netplay_cap_path, &netplay_cap);
}

// Mirrors GameEntry_netplayCapable: an emu pak opts into the pre-launch options
// editor by shipping options.sh beside its launch.sh. Not for the user's own
// PICO-8, which has no core options.
static char emuopts_cap_path[MAX_PATH] = {0};
static bool emuopts_cap = false;
bool GameEntry_emuOptionsCapable(Entry* entry) {
	if (!entryEmuMarker(entry, "options.sh", emuopts_cap_path, &emuopts_cap))
		return false;
	char emu_name[MAX_PATH];
	getEmuName(entry->path, emu_name);
	return !(exactMatch(emu_name, "P8") && PICO8_findRuntime(NULL, 0));
}

// A pak opts into Launch options (per-game cores / CPU / GPU, then launch) by
// shipping launch_options.sh beside its launch.sh.
static char launchopts_cap_path[MAX_PATH] = {0};
static bool launchopts_cap = false;
bool GameEntry_launchOptionsCapable(Entry* entry) {
	return entryEmuMarker(entry, "launch_options.sh", launchopts_cap_path, &launchopts_cap);
}

void GameEntry_forgetProbes(void) {
	netplay_cap_path[0] = '\0';
	emuopts_cap_path[0] = '\0';
	launchopts_cap_path[0] = '\0';
}
