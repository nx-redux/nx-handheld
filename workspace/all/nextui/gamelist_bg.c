// The game list screen's background (the global bg.png, a tool's or a tab row's own) and its List art lookups, each
// answer remembered while what it depends on stays.

#include "gamelist_internal.h"

#include "gamelist.h"

#include "config.h"
#include "defines.h"
#include "shortcuts.h"
#include "utils.h"

#include "imgloader.h"
#include "gameentry.h"
#include "minview.h"
#include "rowview.h"
#include "launcher.h"
#include "menutabs.h"
#include "tabbg_model.h"
#include "types.h"

#include <stdio.h>
#include <string.h>

// Set once a main-menu tab without game art has cleared the thumbnail
bool list_art_cleared = false;

static char folderBgPath[1024] = {0};
// last background type loaded (an entry type, -1: the default or a tab's)
static int bgLastType = -1;
// Per-frame short-circuit for resolveAndLoadBackground: the same entry is
// re-rendered every frame during animation, and the full resolve does
// filesystem stats (Shortcuts_exists / exists) on the SD card each call.
static char bgResolvePath[1024] = {0};
static bool bgResolveValid = false;

// The List's art for its selected game (ROM_findListArt's 2-6 stats), kept while the row, the list and the List art
// setting stay; bumped where a game's art changes on the card (a fetch, a delete, a rename, Refresh games).
static unsigned list_art_epoch = 0;

void GameList_forgetListArt(void) {
	list_art_epoch++;
}

unsigned GameList_listArtEpoch(void) {
	return list_art_epoch;
}

// Forget the resolve, so the next resolveAndLoadBackground loads its background again.
void GameList_forgetBackground(void) {
	folderBgPath[0] = '\0';
	bgLastType = -1;
	bgResolveValid = false;
}

// tab_bg: the user's background for the selected main-menu row (tabBackground), shown instead of the global
// bg.png; NULL for none.
void resolveAndLoadBackground(Entry* entry, const char* tab_bg) {
	// Same entry as the last call (every frame of a glide/marquee redraw):
	// skip the resolve — and with it the per-frame SD-card stats below.
	// No entry (an empty list, or a main-menu tab without game art) is keyed
	// as "", which no entry path can be.
	const char* key = entry ? entry->path : "";
	if (tab_bg)
		key = tab_bg;
	if (bgResolveValid && exactMatch(key, bgResolvePath))
		return;
	strncpy(bgResolvePath, key, sizeof(bgResolvePath) - 1);
	bgResolvePath[sizeof(bgResolvePath) - 1] = '\0';
	bgResolveValid = true;

	char defaultBgPath[512];
	snprintf(defaultBgPath, sizeof(defaultBgPath), "%s/bg.png", SDCARD_PATH);

	// Resolve: what path to compare for changes, and what bg image to load
	const char* cmpPath;
	char bgPath[512] = {0};

	if (tab_bg) {
		cmpPath = tab_bg;
		strncpy(bgPath, tab_bg, sizeof(bgPath) - 1);
	} else if (entry && entry->type == ENTRY_PAK && suffixMatch(".pak", entry->path)) {
		cmpPath = entry->path;
		snprintf(bgPath, sizeof(bgPath), "%s/.media/%s/bg.png", TOOLS_PATH,
				 Shortcuts_getPakBasename(entry->path));
	} else if (exists(defaultBgPath)) {
		// default background is entry-independent: the change-skip below must
		// compare paths only, or every entry would load it again
		cmpPath = defaultBgPath;
		strncpy(bgPath, defaultBgPath, sizeof(bgPath) - 1);
	} else {
		// genuinely no background to show. Drop a background an earlier entry loaded (a game list's .media art, a
		// tool's), or it would stay behind a main-menu tab that shows none.
		if (folderBgPath[0]) {
			folderBgPath[0] = '\0';
			bgLastType = -1;
			clearFolderBackground();
		}
		return;
	}

	// Skip if background hasn't changed
	int curType = (cmpPath == defaultBgPath) ? -1 : (entry ? entry->type : -1);
	if (strcmp(cmpPath, folderBgPath) == 0 && bgLastType == curType)
		return;

	bgLastType = curType;
	strncpy(folderBgPath, cmpPath, sizeof(folderBgPath) - 1);

	if (bgPath[0] && exists(bgPath))
		startLoadFolderBackground(bgPath);
	else
		clearFolderBackground();
}

static bool tabBgExists(const char* path) {
	return exists((char*)path);
}

// The user's background for the selected row of the Consoles or Collections List tab (tabbg_model.h), or NULL.
// The answer is kept per row, tab and controller setting: the List redraws every frame of a glide or marquee and
// this would otherwise stat the SD card each time.
const char* tabBackground(MenuTabId tab, const Entry* entry) {
	static char last_entry[1024], last_bg[1024];
	static int last_tab = -1, last_art = -1;
	static bool last_found = false;
	if (!entry || (tab != MENU_TAB_CONSOLES && tab != MENU_TAB_COLLECTIONS))
		return NULL;
	int art = CFG_getMenuControllerArt() ? 1 : 0;
	if (last_tab != (int)tab || last_art != art || !exactMatch(last_entry, entry->path)) {
		last_tab = tab;
		last_art = art;
		snprintf(last_entry, sizeof(last_entry), "%s", entry->path);
		last_found = TabBg_path(tab == MENU_TAB_CONSOLES ? TABBG_CONSOLES : TABBG_COLLECTIONS, entry->path, art,
								tabBgExists, last_bg, sizeof(last_bg));
	}
	return last_found ? last_bg : NULL;
}

// No background at all (no bg.png or folder background): drops whatever is loaded, and forgets the resolve so a
// screen with a background reloads it when it comes back.
void clearBackground(void) {
	GameList_forgetBackground();
	clearFolderBackground();
}

// A Grid, Carousel or Backdrop screen draws on plain black (or the Backdrop picture, on `screen`): no bg.png,
// folder background or game art. The Consoles tab's Carousel with Layouts > Consoles background: Background keeps
// the List's background instead (the selected console's .media/bg.png, else the global bg.png), seen through the
// row's body.
void clearArtForGrid(SDL_Surface* screen, int lastScreen) {
	if (RowView_consoleBackground()) {
		int n = top->entries->count;
		Entry* entry = top->selected >= 0 && top->selected < n ? top->entries->items[top->selected] : NULL;
		resolveAndLoadBackground(NULL, tabBackground(MENU_TAB_CONSOLES, entry));
	} else {
		clearBackground();
	}
	if (!list_art_cleared || lastScreen != SCREEN_GAMELIST) {
		startLoadThumb("", THUMB_COMPOSE_BG);
		list_art_cleared = true;
	}
	// no marquee on a Grid screen: a List's leftover state would keep ticking on the scroll-text layer (a Minimal
	// page drives its own, GameList_minimalMarquee)
	if (GameList_scrollBusy() && !MinView_active())
		ScrollText_clear(&list_scroll);
}

// A List art that shows a picture in a box on the right (Mix, 3D box art, 2D box art, Wheel), not behind the rows
bool listArtBoxed(int art) {
	return art != GAME_LIST_ART_SCREENSHOT && art != GAME_LIST_ART_NONE;
}

// The list holds games (a ROM, or a folder game), so a boxed List art can show: not a folder of plain subfolders or
// an .m3u's discs. Kept per list (its serial): a folder game's check stats the disk, and the List redraws every frame.
bool listHoldsGames(const Directory* list) {
	static unsigned last_serial;
	static bool last_games;
	if (list->serial == last_serial)
		return last_games;
	bool games = false;
	if (!(list->path && suffixMatch(".m3u", list->path))) {
		for (int i = 0; i < list->entries->count && !games; i++) {
			Entry* e = list->entries->items[i];
			games = e->type == ENTRY_ROM || (e->type == ENTRY_DIR && GameEntry_isFolderGame(e));
		}
	}
	last_serial = list->serial;
	last_games = games;
	return games;
}

// ROM_findListArt for the selected game of `list` (2-6 stats), remembered while the row, the list (its serial and the
// tab generation), the List art setting and list_art_epoch stay: the List redraws every frame of a glide or marquee.
bool listArtFor(Directory* list, Entry* entry, char* out, size_t size) {
	static char last_path[MAX_PATH], last_art_path[MAX_PATH];
	static unsigned last_list, last_gen, last_epoch;
	static int last_art = -1;
	static bool last_fit;
	int art = CFG_getGameListArt();
	if (last_art != art || last_list != list->serial || last_gen != MenuTabs_generation() ||
		last_epoch != list_art_epoch || strcmp(last_path, entry->path) != 0) {
		last_fit = ROM_findListArt(entry->path, art, last_art_path, sizeof(last_art_path));
		last_art = art;
		last_list = list->serial;
		last_gen = MenuTabs_generation();
		last_epoch = list_art_epoch;
		snprintf(last_path, sizeof(last_path), "%s", entry->path);
	}
	snprintf(out, size, "%s", last_art_path);
	return last_fit;
}
