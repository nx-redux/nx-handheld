#include "gameactions.h"

#include "api.h"
#include "defines.h"
#include "utils.h"
#include "ui_confirmdialog.h"
#include "ui_keyboard.h"
#include "collections.h"
#include "content.h"
#include "gameentry.h"
#include "gamelist.h"
#include "homeart.h"
#include "imgloader.h"
#include "launcher.h"
#include "mapfile.h"
#include "menutabs.h"
#include "recents.h"
#include "romkey.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Returns true when the display name was renamed, so the caller knows to
// refresh other views (eg. a pinned copy at root).
//
// A rename NEVER touches the ROM file: it edits the map.txt display alias
// (created on first rename; keyed by filename, not path — see content.c
// Directory_index). Filenames stay stable, so nothing keyed by them — saves,
// states, art, cheat lookups (ma_cheats.c), play-time records, collection
// paths, netplay peer matching — can be broken or orphaned by a rename.
// Arcade cores REQUIRE this (the zip filename is the romset id the core
// loads by); every other core just shares the same behavior.
//
// The alias goes where the game's console list reads it (RomKey_aliasSource): <rom dir>/map.txt keyed by the file
// name, or for a folder game (its row, or its cue/m3u from a collection, Search or Recents) the console folder's
// map.txt keyed by the folder name. Collections name their games from that same map.txt, so nothing else is written.
static bool renameGame(Entry* entry, int sel) {
	char prompt[MAX_PATH];
	snprintf(prompt, sizeof(prompt), "Rename: %s", entry->name);
	// start from the name the row shows (e.g. "Alien vs. Predator (Japan)"
	// for an arcade clone), so a small edit doesn't mean retyping it all
	const char* current = entry->unique ? entry->unique : entry->name;
	char* newname = UIKeyboard_openWith(prompt, current);
	requestBackgroundReupload(); // keyboard cleared the layers, same row stays
	// confirming the untouched name is a cancel: writing it as an alias would
	// pin today's label into map.txt for nothing
	if (!newname || strlen(newname) == 0 || exactMatch(newname, current)) {
		free(newname);
		return false;
	}
	// aliases feed cheat-file paths ('/' would escape the Cheats dir) and a
	// leading '.' would hide() the entry from every list
	if (strchr(newname, '/') || newname[0] == '.') {
		free(newname);
		return false;
	}

	char game_file[MAX_PATH];
	bool folder_game = GameEntry_folderGame(entry, game_file);
	char alias_dir[MAX_PATH], alias_key[MAX_PATH], home_map[MAX_PATH];
	RomKey_aliasSource(entry->path, ROMS_PATH, alias_dir, sizeof(alias_dir), alias_key, sizeof(alias_key));
	snprintf(home_map, sizeof(home_map), "%s/map.txt", alias_dir);
	if (!MapFile_setAlias(home_map, alias_key, newname)) {
		// full or read-only card: map.txt is untouched, so the old name stays
		free(newname);
		return false;
	}

	// Older builds also wrote the name to Collections/map.txt, keyed by the bare file name (the folder game's cue/m3u):
	// collections still honour such an entry when the console map.txt has none, so it goes, or it could outlive
	// a later rename. Its other keys (a collection's own "<name>.txt") are untouched.
	char coll_map[MAX_PATH];
	snprintf(coll_map, sizeof(coll_map), "%s/map.txt", COLLECTIONS_PATH);
	const char* legacy_file = folder_game ? game_file : entry->path;
	const char* lslash = strrchr(legacy_file, '/');
	MapFile_dropKey(coll_map, lslash ? lslash + 1 : legacy_file);
	Content_sourcesChanged(); // map.txt is a fingerprint source: Search's index must be checked again

	// Recently Played and the game switcher render an alias snapshot taken at
	// launch (recent.txt: path<TAB>alias); re-point it so the new name shows
	// there before the game's next launch. The stored path is the launched
	// file — the resolved cue/m3u for a folder game, redirected to a sibling
	// .m3u when one exists (see openRom's recent_path).
	char launched[MAX_PATH];
	strncpy(launched, folder_game ? game_file : entry->path, sizeof(launched) - 1);
	launched[sizeof(launched) - 1] = '\0';
	char m3u_path[MAX_PATH];
	if (hasM3u(launched, m3u_path)) {
		strncpy(launched, m3u_path, sizeof(launched) - 1);
		launched[sizeof(launched) - 1] = '\0';
	}
	if (prefixMatch(SDCARD_PATH, launched))
		Recents_updateAlias(launched + strlen(SDCARD_PATH), newname);

	// the root (Home's pins) is the caller's MenuTabs_reload: rebuilding it here too would list it twice
	if (stack->count > 1)
		reloadDirectoryAt(stack->count - 1, sel);
	GameList_forgetListArt();
	free(newname);
	return true;
}

// Depth-first recursive delete. Symlink-safe: lstat, so symlinks are
// unlinked without ever being followed; files unlink, dirs rmdir last.
static void removeRecursive(const char* path) {
	struct stat st;
	if (lstat(path, &st) != 0)
		return;
	if (!S_ISDIR(st.st_mode)) {
		unlink(path);
		return;
	}
	DIR* dh = opendir(path);
	if (dh) {
		struct dirent* dp;
		while ((dp = readdir(dh)) != NULL) {
			if (dp->d_name[0] == '.' && (dp->d_name[1] == '\0' ||
										 (dp->d_name[1] == '.' && dp->d_name[2] == '\0')))
				continue; // "." / ".."
			char child[MAX_PATH];
			snprintf(child, sizeof(child), "%s/%s", path, dp->d_name);
			removeRecursive(child);
		}
		closedir(dh);
	}
	rmdir(path);
}

// Delete: remove the deleted game's art, every picture the scraper writes and the lists read
// (<dir>/.media/<variant>/<stem>.png and the root <dir>/.media/<stem>.png, and a .jpg/.jpeg of each). art_rom is the ROM file, or a folder game's
// folder (`folder`; its art is named after the folder, beside it), already gone from disk. Exact paths only: another game whose name starts the same keeps
// its art, and the console's own background and logo (.media/bg.png, logo.png) are never a game's. Saves and states
// are the player's: kept.
static void deleteGameArt(const char* art_rom, bool folder) {
	static const char* variants[] = {
		NULL,
		"screenshot",
		"boxart",
		"boxart2d",
		"mix",
		"wheel",
		"square",
		"landscape",
		"portrait",
		"hero",
	};
	char info[MAX_PATH];
	ROM_mediaArtVariantPathAs(art_rom, folder, "info", info, sizeof(info));
	char* info_ext = strrchr(info, '.');
	if (info_ext && strcmp(info_ext, ".png") == 0) {
		char info_json[MAX_PATH + 8];
		snprintf(info_json, sizeof(info_json), "%.*s.json", (int)(info_ext - info), info);
		unlink(info_json);
	}
	for (int i = 0; i < (int)(sizeof(variants) / sizeof(variants[0])); i++) {
		char png[MAX_PATH];
		ROM_mediaArtVariantPathAs(art_rom, folder, variants[i], png, sizeof(png));
		if (RomKey_artReserved(png))
			continue;
		unlink(png);
		thumbCacheInvalidate(png); // a game later added under the name must not show the cached picture
		// the same picture as a .jpg/.jpeg (the companion app's art): ROM_artExists finds each in turn once the
		// .png is gone
		char alt[MAX_PATH];
		for (;;) {
			snprintf(alt, sizeof(alt), "%s", png);
			if (!ROM_artExists(alt, sizeof(alt)) || unlink(alt) != 0)
				break;
			thumbCacheInvalidate(alt);
		}
	}
	char label[MAX_PATH]; // a .p8.png cart's label, cut from the deleted cart
	if (ROM_cartLabelPath(art_rom, label, sizeof(label)))
		thumbCacheInvalidate(label);
}

// Delete: confirm, remove the file/folder, prune collections, aliases and the rom index
void GameActions_delete(Entry* entry, int root_sel, int sel) {
	if (entry) {
		char game_file[MAX_PATH];
		char parent_dir[MAX_PATH];
		bool folder_game = GameEntry_folderGame(entry, game_file);
		if (entry->type != ENTRY_ROM && !folder_game)
			return;
		if (UI_confirmModal(screen, "Delete ROM?", entry->name, NULL, true, false)) {
			Content_sourcesChanged(); // a card edit made over SFTP since the start must not be stamped fresh
			bool caches_fresh = Content_romCachesFresh();
			const char* removed = entry->path;
			if (folder_game)
				removeRecursive(entry->path);
			else if (GameEntry_isFolderGameFile(entry->path, parent_dir)) {
				// the folder-named cue/m3u IS the game (eg. selected from a
				// collection): take the whole folder, don't orphan the discs
				removeRecursive(parent_dir);
				removed = parent_dir;
			} else
				unlink(entry->path);
			// the index, collection and alias drops only follow a delete that happened (a read-only
			// card or a busy file leaves the game listed, so it must stay counted and named)
			if (!exists((char*)removed)) {
				// prune the deleted game from any collection that lists it
				// (folder games are stored as their resolved cue/m3u path)
				const char* del_line = folder_game ? game_file : entry->path;
				if (prefixMatch(SDCARD_PATH, del_line))
					Collections_removeGame(del_line + strlen(SDCARD_PATH));
				// drop its display alias too, so a future file that reuses the
				// name doesn't inherit the dead entry's alias (mirrors rename).
				// Keyed by what went: a folder game's folder (also when it went
				// through its cue/m3u) in the console's map.txt
				{
					char adir[MAX_PATH];
					strncpy(adir, removed, sizeof(adir) - 1);
					adir[sizeof(adir) - 1] = '\0';
					char* aslash = strrchr(adir, '/');
					const char* home_key = aslash ? aslash + 1 : adir;
					const char* gslash = strrchr(del_line, '/');
					const char* coll_key = gslash ? gslash + 1 : del_line;
					char amap[MAX_PATH];
					if (aslash) {
						*aslash = '\0'; // adir -> parent dir; home_key still valid
						snprintf(amap, sizeof(amap), "%s/map.txt", adir);
						MapFile_dropKey(amap, home_key);
					}
					snprintf(amap, sizeof(amap), "%s/map.txt", COLLECTIONS_PATH);
					MapFile_dropKey(amap, coll_key);
				}
				// its art (kept by the folder game's name for a folder game) and its cached and generated pictures
				deleteGameArt(removed, folder_game || removed == parent_dir);
				HomeArt_forget(entry->path);
				HomeArt_forget(del_line);
				HomeArt_dropPlaceholders(del_line);
				HomeArt_dropPlaceholders(removed);
				// drop it from the rom index so console counts and Search follow (after the
				// map.txt clean-up: both feed the index fingerprint)
				Content_forgetRom(removed, caches_fresh);
			}
			// root too: a pinned copy of the deleted rom must not linger
			// as a dead shortcut (mirrors pin/unpin)
			MenuTabs_reload(root_sel, MENU_RELOAD_ALL);
			GameList_forgetListArt();
			// every list pushed over the root (e.g. Home > Consoles > GBA: the
			// Consoles list counts GBA's games), not only the top one
			for (int i = 1; i < stack->count; i++)
				reloadDirectoryAt(i, i == stack->count - 1 ? sel : ((Directory*)stack->items[i])->selected);
		}
	}
}

// Rename: rename a rom or folder game, then refresh pins and recents
void GameActions_rename(Entry* entry, int root_sel, int sel) {
	if (entry) {
		char game_file[MAX_PATH];
		if (entry->type == ENTRY_ROM || GameEntry_folderGame(entry, game_file))
			if (renameGame(entry, sel))
				// root too: refresh any pinned copy (mirrors pin/unpin); the recents carry the new alias; the Games tab
				// lists the ROM index, which names the game too (ROMS)
				MenuTabs_reload(root_sel, MENU_RELOAD_PINS | MENU_RELOAD_RECENTS | MENU_RELOAD_ROMS);
	}
}

// Launch with Netplay: arm the netplay flag and launch, disarming it if nothing was queued
void GameActions_netplay(Entry* entry, bool from_home) {
	if (entry && GameEntry_netplayCapable(entry)) {
		putFile(NETPLAY_LAUNCH_PATH, "1\n");
		if (from_home)
			MenuTabs_markHomeLaunch(); // Entry_open clears it
		Entry_open(entry);
		// if no launch was queued (folder auto-launch fell through, or any
		// early-out in the rom path) the flag would stay armed and turn the
		// next unrelated launch into a netplay launch — disarm it
		if (!quit)
			unlink(NETPLAY_LAUNCH_PATH);
	}
}

// Run the owning emu pak's script (options.sh, launch_options.sh) for this rom
static void runPakScript(Entry* entry, const char* script, bool from_home) {
	// folder games: hand the script the resolved cue/m3u, not the
	// folder (a dotted folder name would derive a different rom key),
	// but keep last_path on the folder so loadLast reselects it
	char game_file[MAX_PATH];
	char* rom_arg = entry->path;
	if (entry->type == ENTRY_DIR && GameEntry_folderGame(entry, game_file))
		rom_arg = game_file;
	char pak_path[MAX_PATH];
	if (GameEntry_emuFilePath(entry, script, pak_path)) {
		// the script cd's to its own dir, so it must be invoked by the
		// absolute path getEmuPath already produced.
		// From Home (Continue or a pin) the return (B, or the game its Launch row starts) must open Home, as for its
		// own launches; saveLast consumes the mark, and a script that never launched must not leave it set.
		if (from_home)
			MenuTabs_markHomeLaunch();
		openScript(pak_path, rom_arg, entry->path);
		MenuTabs_clearHomeLaunch();
	}
}

// Emulator options: the pak's pre-launch options.sh
void GameActions_emuOptions(Entry* entry, bool from_home) {
	if (entry && GameEntry_emuOptionsCapable(entry))
		runPakScript(entry, "options.sh", from_home);
}

// Launch options: the pak's launch_options.sh. Its Launch row leaves
// PENDING_LAUNCH_PATH, and the restarted nextui launches the rom (pendingLaunch).
void GameActions_launchOptions(Entry* entry, bool from_home) {
	if (entry && GameEntry_launchOptionsCapable(entry))
		runPakScript(entry, "launch_options.sh", from_home);
}
