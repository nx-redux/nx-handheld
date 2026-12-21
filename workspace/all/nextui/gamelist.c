// Game list screen: the ROM/console browser that nextui.c boots into.
// Input handling, background/thumbnail resolution and rendering for this
// screen live here; nextui.c only dispatches to it. (split from nextui.c)

#include "gamelist.h"
#include "homeart.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "display_helper.h"
#include "shortcuts.h"
#include "ui_buttonhintbar.h"
#include "ui_draw.h"
#include "ui_fade.h"
#include "ui_font.h"
#include "ui_confirmdialog.h"
#include "ui_loadingoverlay.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_contextmenu.h"
#include "ui_contextmenu_add.h"
#include "ui_keyboard.h"
#include "ui_accent.h"
#include "ui_list.h"
#include "ui_listdialog.h"
#include "ui_pindialog.h"
#include "ui_text_sizes.h"
#include "utils.h"
#include "wifi.h"

#include "collcount.h"
#include "collname.h"
#include "romkey.h"
#include "line_rewrite.h"
#include "content.h"
#include "games_sort.h"
#include "gameswitcher.h"
#include "imgloader.h"
#include "artbg.h"
#include "autoart.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "gamelist_text.h"
#include "gridview.h"
#include "minview.h"
#include "carousel_picture.h"
#include "rowview.h"
#include "stackview.h"
#include "home.h"
#include "infoband.h"
#include "launcher.h"
#include "list_body.h"
#include "list_window.h"
#include "menu_items_model.h"
#include "layoutpanel.h"
#include "trigger_jump.h"
#include "scroll_fade.h"
#include "menuart.h"
#include "controller_art.h"
#include "controller_art_model.h"
#include "menulogo.h"
#include "menutabs.h"
#include "tabbg_model.h"
#include "recents.h"
#include "search.h"
#include "types.h"

#include <dirent.h>
#include <msettings.h>
#include <libgen.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static bool gl_simple_mode = false;

static ScrollTextState list_scroll = {0};
// Selection-pill slide animation: the highlight glides to the selected row
// instead of snapping. list_pill_target tracks the last target y so we only
// (re)start the glide when the selection actually moves (-1 = first render,
// which snaps).
static PillAnimState list_pill_anim = {0};
static int list_pill_target = -1;
// Previous selected index, to detect a wrap (last<->first) so the pill enters
// from the near edge in the travel direction instead of sliding the whole list.
static int list_pill_prev_sel = -1;
// Previous directory, to detect a page/list change (folder enter/exit) so the
// pill snaps to the new list's selection instead of gliding from the stale row.
static unsigned list_pill_prev_top = 0; // the Directory serial (0 = none)
static unsigned list_pill_prev_gen = 0;

// Set once a main-menu tab without game art has cleared the thumbnail
static bool list_art_cleared = false;
// the List's Consoles controller art (or logo) was still on the art loader's thread in the last render
static bool list_art_waiting = false;
// the last render was a List whose rows all went to the GPU: nothing drawn into the screen between the header's fade
// and the hint bar but, at most, the selected row's marquee in list_body_row (h 0: none) (GameList_listBodyClear)
static bool list_body_clear = false;
static SDL_Rect list_body_row;
// the selected row's held marquee title as a sprite over the sprite pill (UI_listItemMarqueeHoldSprite), from the last
// List render: dropped when its GPU scroll starts between full frames, or the static and the scrolling title would both
// show (NULL: none)
static SDL_Texture* list_hold_tex = NULL;
#define LIST_ART_AHEAD 2	 // neighbours each way whose controller art is decoded ahead
#define LIST_ART_UPLOAD_MS 6 // the slot a pad's texture upload needs, at least
#define LIST_INFO_AHEAD 2	 // neighbours each way whose play time and achievements are looked up ahead
#define LIST_PIC_AHEAD 1	 // neighbours each way whose List picture is decoded ahead (the thumbnail cache keeps 8)
static char folderBgPath[1024] = {0};
// last background type loaded; file-scope so it can be reset alongside
// folderBgPath when another screen clears the shared background surface
static int bgLastType = -1;
// Per-frame short-circuit for resolveAndLoadBackground: the same entry is
// re-rendered every frame during animation, and the full resolve does
// filesystem stats (Shortcuts_exists / exists) on the SD card each call.
// bgResolveForcedNames replays the only caller-visible side effect
// (*list_show_entry_names forced true when there is genuinely no background).
static char bgResolvePath[1024] = {0};
static bool bgResolveValid = false;
static bool bgResolveForcedNames = false;

// The List's art for its selected game (ROM_findListArt's 2-6 stats), kept while the row, the list and the List art
// setting stay; bumped where a game's art changes on the card (a fetch, a delete, a rename, Refresh games).
static unsigned list_art_epoch = 0;

static void listArtForget(void) {
	list_art_epoch++;
}

unsigned GameList_listArtEpoch(void) {
	return list_art_epoch;
}

void GameList_invalidateBackground(void) {
	// force resolveAndLoadBackground to reload next render — call this whenever
	// something else (eg. Search) clears the shared folder background, otherwise
	// the change-detection cache thinks it's still loaded and skips the reload
	folderBgPath[0] = '\0';
	bgLastType = -1;
	bgResolveValid = false;
}

void GameList_init(bool simple_mode) {
	gl_simple_mode = simple_mode;
}

bool GameList_scrollBusy(void) {
	return ScrollText_isScrolling(&list_scroll) || ScrollText_needsRender(&list_scroll);
}

// True while the selection pill is mid-glide — nextui.c forces a redraw each
// frame until it settles (like GameList_scrollBusy for the marquee).
bool GameList_pillAnimating(void) {
	return UI_pillAnimIsActive(&list_pill_anim);
}

bool GameList_artWaiting(void) {
	return list_art_waiting && !GridView_active() && !RowView_active() && !MinView_active() &&
		   (!Home_active() || Home_isList());
}

bool GameList_scrollIsScrolling(void) {
	return ScrollText_isScrolling(&list_scroll);
}

// The List on the Consoles tab: its neighbours' controller art decoded ahead (nearest first) and given a texture while
// the frame has room, so a held D-pad lands on art that is ready. True while some is still decoding.
static bool prefetchListArt(Uint32 deadline) {
	int look = GameList_lookTab();
	if (look != MENU_TAB_CONSOLES || !CFG_getMenuControllerArt() || !top || top->entries->count == 0 ||
		GameSwitcher_isList()) // the Game Switcher's List over the tab: not the tab's art
		return false;
	int n = top->entries->count, sel = top->selected;
	bool busy = false;
	for (int d = 1; d <= LIST_ART_AHEAD; d++) {
		for (int sign = 1; sign >= -1; sign -= 2) {
			int i = MenuTabs_wrap(n, sel, sign * d); // the List wraps
			Entry* e = top->entries->items[i];
			const char* slash = strrchr(e->path, '/');
			const char* pad_id = Pad_idForFolder(slash ? slash + 1 : e->path);
			if (!pad_id)
				continue;
			bool pending = false;
			SDL_Surface* pad = ControllerArt_listPrefetch(pad_id, screen->w, screen->h, d, &pending);
			busy = busy || pending;
			// a texture is a whole upload (a few ms): only with that much of the slot left
			if (pad && !pad->userdata && SDL_GetTicks() + LIST_ART_UPLOAD_MS <= deadline)
				PLAT_textureForSurface(pad);
		}
	}
	return busy;
}

static Directory* shownList(void);
static bool listInfoShown(void);
static bool atRoot(void);

// The shown List has a bottom row: the hint bar (Layouts > Button hints), or on Home's List its pinned tools with the
// hints hidden (Home_bottomRow). The Game Switcher's info line moves into the row only while it is empty.
static bool bottomRowShown(void) {
	return MenuTabs_bottomBar() || Home_bottomRow();
}

// The Game Switcher's List showing a game's info line (Layouts > Button hints: Hide, with its INFO shown): its
// neighbours' play time and achievements looked up ahead, nearest first, one at a time (GameInfo keeps one prefetch
// slot). Without it a step onto a game seen for the first time drew the band without the line, and the line's arrival
// rebuilt the band mid-glide: a frame over its vsync. True while one is still on its way.
static bool prefetchListInfo(void) {
	if (bottomRowShown() || !listInfoShown() || GameList_pillAnimating()) // not under a glide, as the pictures'
		return false;
	Directory* list = shownList();
	if (!list || list->entries->count < 2)
		return false;
	int n = list->entries->count, sel = list->selected;
	GameInfo info;
	for (int d = 1; d <= LIST_INFO_AHEAD; d++) {
		for (int sign = 1; sign >= -1; sign -= 2) {
			Entry* e = list->entries->items[MenuTabs_wrap(n, sel, sign * d)]; // the List wraps
			if (e->type == ENTRY_ROM && !GameInfo_prefetch(e->path, &info))
				return true; // asked (or on its way): the next idle slot asks for the one after
		}
	}
	return false;
}

// A game list's List with game art, or the Game Switcher's List: the neighbours' pictures decoded into the thumbnail
// cache ahead (thumbPrefetch), nearest first, one at a time, so a step lands on a decoded picture. A decode on the
// loader's thread while the pill glides slows the glide's GPU flips (a frame over its vsync on most steps onto a new
// game, Brick Pro): this runs only while nothing glides, and gives way to the selection's own picture. Once a
// selection's neighbours are in, it rests until the selection moves (the paths cost file checks).
static bool prefetchListPictures(void) {
	static unsigned done_serial, done_gen;
	static int done_sel = -1, done_art = -1;
	if (GameList_pillAnimating())
		return false;
	bool sw = GameSwitcher_isList();
	Directory* list = shownList();
	if (!list || list->entries->count < 2 ||
		(!sw && (Home_isList() || (atRoot() && !GameList_gamesRoot()) || GameList_currentStyle() != MENU_STYLE_LIST)))
		return false;
	int art = CFG_getGameListArt();
	if (art == GAME_LIST_ART_NONE)
		return false;
	if (done_sel == list->selected && done_serial == list->serial && done_art == art &&
		done_gen == MenuTabs_generation())
		return false;
	int n = list->entries->count, sel = list->selected;
	for (int d = 1; d <= LIST_PIC_AHEAD; d++) {
		for (int sign = 1; sign >= -1; sign -= 2) {
			int i = MenuTabs_wrap(n, sel, sign * d); // the List wraps
			Entry* e = list->entries->items[i];
			if (e->type != ENTRY_ROM)
				continue;
			char path[MAX_PATH];
			bool fit = false;
			if (sw) {
				if (!GameSwitcher_listArtPathAt(i, path, sizeof(path)))
					continue;
			} else {
				fit = ROM_findListArt(e->path, art, path, sizeof(path));
			}
			if (path[0] && thumbPrefetch(path, fit ? THUMB_COMPOSE_FIT : THUMB_COMPOSE_BG))
				return true; // queued, or the loader busy: the next idle slot looks again
		}
	}
	done_sel = sel;
	done_serial = list->serial;
	done_art = art;
	done_gen = MenuTabs_generation();
	return false;
}

bool GameList_prefetchIdle(Uint32 deadline) {
	// Home's Carousel, the Grid, Carousel and Backdrop (either orientation) compose the items their next move draws
	// first; the List looks up its neighbours' info and decodes their pictures (the Consoles tab: their controller art)
	if (Home_active())
		return Home_prefetchStep(deadline);
	if (GridView_active())
		return GridView_prefetchStep(deadline);
	if (RowView_active())
		return RowView_prefetchStep(deadline);
	if (MinView_active()) // its names are composed as they come on screen
		return false;
	bool info = prefetchListInfo();
	bool pics = prefetchListPictures();
	return prefetchListArt(deadline) || info || pics;
}

void GameList_scrollTickIdle(void) {
	ScrollText_activateAfterDelay(&list_scroll);
	if (ScrollText_isScrolling(&list_scroll)) {
		// the scroll layer draws the title from here: the held one's sprite leaves before this first present
		if (list_hold_tex) {
			PLAT_spriteRemove(list_hold_tex);
			list_hold_tex = NULL;
		}
		ScrollText_animateOnly(&list_scroll);
	}
}

void GameList_clearScroll(void) {
	ScrollText_clear(&list_scroll);
}

bool GameList_minimalMarquee(const char* text, TTF_Font* f, int x, int y, int w, SDL_Color c, SDL_Texture* hold) {
	if (!text || !text[0] || !f) {
		if (list_scroll.text[0]) {
			ScrollText_clear(&list_scroll);
			GFX_clearLayers(LAYER_SCROLLTEXT);
		}
		list_hold_tex = NULL;
		return false;
	}
	// f is the page's grown font, fetched from the font cache each frame, so the same pointer comes back while it stays
	// cached: a different one (another size, a font the cache closed and opened again, or the List's own font left in
	// the marquee) means another name's look, and the scroll starts over
	if (!list_scroll.clear_ground || list_scroll.last_font != f || list_scroll.max_width != w ||
		strcmp(list_scroll.text, text) != 0) {
		ScrollText_reset(&list_scroll, text, f, w, true);
		list_scroll.clear_ground = true;
		list_scroll.clip = (SDL_Rect){0, 0, 0, 0};
	}
	// the idle tick draws from these between full frames: this frame's, whether or not the scroll has started
	list_scroll.last_font = f;
	list_scroll.last_x = x;
	list_scroll.last_y = y;
	list_scroll.last_color = c;
	ScrollText_activateAfterDelay(&list_scroll);
	if (!ScrollText_isScrolling(&list_scroll)) {
		list_hold_tex = hold;
		return false;
	}
	PLAT_spriteRemove(hold);
	list_hold_tex = NULL;
	ScrollText_render(&list_scroll, f, c, NULL, x, y); // scrolling: its GPU strip, nothing drawn into a screen
	return true;
}

// tab_bg: the user's background for the selected main-menu row (tabBackground), shown instead of the global
// bg.png; NULL for none.
static void resolveAndLoadBackground(Entry* entry, const char* rompath, const char* tab_bg,
									 bool* list_show_entry_names) {
	// Persists across calls to avoid redundant background reloads
	// (file-scope bgLastType so GameList_invalidateBackground can reset it)
	int* lastType = &bgLastType;

	// Same entry as the last call (every frame of a glide/marquee redraw):
	// skip the resolve — and with it the per-frame SD-card stats below.
	// No entry (an empty list, or a main-menu tab without game art) is keyed
	// as "", which no entry path can be.
	const char* key = entry ? entry->path : "";
	if (tab_bg)
		key = tab_bg;
	if (bgResolveValid && exactMatch(key, bgResolvePath)) {
		if (bgResolveForcedNames)
			*list_show_entry_names = true;
		return;
	}
	strncpy(bgResolvePath, key, sizeof(bgResolvePath) - 1);
	bgResolvePath[sizeof(bgResolvePath) - 1] = '\0';
	bgResolveValid = true;
	bgResolveForcedNames = false;

	char defaultBgPath[512];
	snprintf(defaultBgPath, sizeof(defaultBgPath), "%s/bg.png", SDCARD_PATH);

	// Resolve: what path to compare for changes, and what bg image to load
	const char* cmpPath = NULL;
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
		// compare paths only, or the "already loaded" case would fall through
		// and clobber the caller's configured list_show_entry_names
		cmpPath = defaultBgPath;
		strncpy(bgPath, defaultBgPath, sizeof(bgPath) - 1);
	} else {
		// genuinely no background to show — the list needs its names. Drop a
		// background an earlier entry loaded (a game list's .media art, a
		// tool's), or it would stay behind a main-menu tab that shows none.
		if (folderBgPath[0]) {
			folderBgPath[0] = '\0';
			*lastType = -1;
			onBackgroundLoaded(NULL);
		}
		*list_show_entry_names = true;
		bgResolveForcedNames = true; // replay this on per-entry skips above
		return;
	}

	if (!cmpPath)
		return;

	// Skip if background hasn't changed
	int curType = (cmpPath == defaultBgPath) ? -1 : (entry ? entry->type : -1);
	if (strcmp(cmpPath, folderBgPath) == 0 && *lastType == curType)
		return;

	*lastType = curType;
	strncpy(folderBgPath, cmpPath, sizeof(folderBgPath) - 1);

	// Load background, or clear if image doesn't exist
	if (bgPath[0] && exists(bgPath))
		startLoadFolderBackground(bgPath, onBackgroundLoaded);
	else {
		onBackgroundLoaded(NULL);
		*list_show_entry_names = true;
	}
}

static bool tabBgExists(const char* path) {
	return exists((char*)path);
}

// The user's background for the selected row of the Consoles or Collections List tab (tabbg_model.h), or NULL.
// The answer is kept per row, tab and controller setting: the List redraws every frame of a glide or marquee and
// this would otherwise stat the SD card each time.
static const char* tabBackground(MenuTabId tab, const Entry* entry) {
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

///////////////////////////////////////
// Context-menu actions (dispatched from nextui.c by the item id built above)

// Rebuild the directory at stack index `idx` from its path, clamping selection
// and the visible window. Used to refresh the list after a mutating action.
static void reloadDirectoryAt(int idx, int keep_selected) {
	if (idx < 0 || idx >= stack->count)
		return;
	Directory* old = stack->items[idx];
	char path[MAX_PATH];
	strncpy(path, old->path, sizeof(path) - 1);
	path[sizeof(path) - 1] = '\0';

	Directory* fresh = Directory_new(path, 0);
	int n = fresh->entries->count, rows = GameList_bodyRows();
	fresh->selected = ListWindow_reload(n, rows, keep_selected, &fresh->start, &fresh->end);
	// the old window, and with it its px scroll, while it still fits the list and holds the selection: the List stays
	// where it was instead of jumping to the reload's window
	int win = MIN(n, rows);
	if (old->start + win <= n && fresh->selected >= old->start && fresh->selected < old->start + win) {
		fresh->start = old->start;
		fresh->end = old->start + win;
		fresh->scroll = old->scroll;
	}
	// the same path keeps its name: a hidden tab's list pushed over a tab is named for the tab (pushTabOverTab)
	char* name = fresh->name;
	fresh->name = old->name;
	old->name = name;

	Directory_free(old);
	stack->items[idx] = fresh;
	if (idx == stack->count - 1)
		top = fresh;
}

// A "folder game" is an ENTRY_DIR under Roms containing a folder-named .cue
// or .m3u (multi-disc game); opening it auto-launches disc 1, so the context
// menu treats it like a ROM. Fills game_file_out (>= MAX_PATH) with the
// resolved cue/m3u — the entry's effective ROM file for all actions.
static bool entryFolderGame(const Entry* entry, char* game_file_out) {
	if (!entry || entry->type != ENTRY_DIR)
		return false;
	if (!prefixMatch(ROMS_PATH, entry->path))
		return false;
	// a console dir is a library, never a game — even if it happens to
	// contain a playlist named after itself
	if (isConsoleDir(entry->path))
		return false;
	return dirGameFile(entry->path, game_file_out) != 0;
}

bool GameList_entryIsFolderGame(Entry* entry) {
	char game_file[MAX_PATH];
	return entryFolderGame(entry, game_file);
}

static const char* ART_FETCH_EXCLUDED_TAGS[] = {"PORTS", "CUSTOM", NULL};

static bool artFetchTagExcluded(const char* tag) {
	for (int i = 0; ART_FETCH_EXCLUDED_TAGS[i]; i++)
		if (strcasecmp(tag, ART_FETCH_EXCLUDED_TAGS[i]) == 0)
			return true;
	return false;
}

// Resolve art-fetch details for `entry`. rom_to_hash/out_png/tag are MAX_PATH
// buffers. Returns true iff eligible: a ROM or folder-game whose console tag is
// not excluded. out_png follows nxredux art conventions:
//   flat rom:    <console>/.media/<rom-basename>.png
//   folder game: <console>/.media/<game-folder-name>.png
static bool entryArtInfo(Entry* entry, char* rom_to_hash, char* out_png, char* tag) {
	if (!entry)
		return false;

	char game_file[MAX_PATH];
	bool folder = false;
	if (entry->type == ENTRY_ROM) {
		snprintf(rom_to_hash, MAX_PATH, "%s", entry->path);
	} else if (entryFolderGame(entry, game_file)) {
		folder = true;
		snprintf(rom_to_hash, MAX_PATH, "%s", game_file);
	} else {
		return false;
	}

	getEmuName(entry->path, tag); // Roms/<Console (TAG)>/... -> "TAG" (or folder name)
	if (tag[0] == '\0' || artFetchTagExcluded(tag))
		return false;

	// out_png follows GameList_render's thumbnail-path derivation exactly (see
	// ROM_mediaArtPath) for BOTH flat and folder entries, so the fetched art lands
	// where the list looks for it.
	ROM_mediaArtPath(entry->path, out_png, MAX_PATH);
	return true;
}

// A game has art: its screenshot (scraped, or the root .media picture a Port ships) or its box art; a .p8.png cart's
// own picture does not count.
static bool entryHasArt(const char* path) {
	return ROM_hasRealArt(path);
}

// True when `path` is the folder-named .cue/.m3u of its parent dir (GameListText_folderGameParent) — the file
// that makes the parent a folder game. Fills parent_out (>= MAX_PATH) with the parent dir path.
static bool isFolderGameFile(const char* path, char* parent_out) {
	return GameListText_folderGameParent(path, ROMS_PATH, parent_out, MAX_PATH);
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

// Line rewrite shared by the collection and map.txt edits below. The whole
// file is read (no line-length limit), filtered in memory (LineRewrite_filter)
// and replaced with writeFileAtomic (tmp + fsync + rename), so a full card or a
// power cut never leaves it empty or cut short, and the original stays on any
// failure. A missing file reads as empty. Returns 1 if the file was rewritten,
// 0 if nothing changed, -1 on a read or write error.
static int rewriteMatchingLines(const char* path, const char* key, bool map_key, const char* replacement, bool append_if_absent) {
	char* data = NULL;
	size_t data_len = 0;
	FILE* in = fopen(path, "rb");
	if (in) {
		size_t cap = 0;
		char chunk[4096];
		size_t n;
		while ((n = fread(chunk, 1, sizeof(chunk), in)) > 0) {
			if (data_len + n > cap) {
				size_t ncap = cap ? cap * 2 : 8192;
				char* grown = realloc(data, ncap);
				if (!grown) {
					free(data);
					fclose(in);
					return -1;
				}
				data = grown;
				cap = ncap;
			}
			memcpy(data + data_len, chunk, n);
			data_len += n;
		}
		bool read_failed = ferror(in) != 0;
		fclose(in);
		if (read_failed) {
			free(data);
			return -1;
		}
	} else if (!append_if_absent)
		return 0; // nothing to prune

	size_t out_len = 0;
	bool changed = false;
	char* out = LineRewrite_filter(data ? data : "", data_len, key, map_key, replacement, append_if_absent, &out_len, &changed);
	free(data);
	if (!out)
		return -1;
	int r = 0;
	if (changed) {
		r = writeFileAtomic(path, out, out_len) ? 1 : -1;
		if (r < 0)
			LOG_error("rewrite %s failed, original kept\n", path);
	}
	free(out);
	return r;
}

// Prune one line across every Collections/*.txt. Lines that exactly match
// old_rel (an SD-relative path in the on-disk format addRomToCollectionFile
// writes: leading '/', no SDCARD_PATH prefix) are dropped. Only files that
// actually change are rewritten, atomically (rewriteMatchingLines). Used on
// delete — a missing path would make the game silently drop out
// (getCollection filters missing paths).
static void removeCollectionLines(const char* old_rel) {
	DIR* d = opendir(COLLECTIONS_PATH);
	if (!d)
		return;
	struct dirent* dp;
	while ((dp = readdir(d)) != NULL) {
		if (!suffixMatch(".txt", dp->d_name))
			continue;
		char coll_path[MAX_PATH];
		snprintf(coll_path, sizeof(coll_path), "%s/%s", COLLECTIONS_PATH, dp->d_name);
		if (rewriteMatchingLines(coll_path, old_rel, false, NULL, false) == 1)
			CollCount_invalidate(coll_path); // its count and cached stamps are stale
	}
	closedir(d);
}

// Upsert a display alias into a map.txt: rewrite `key`'s value to `value`, or
// append the pair if absent. Atomic (rewriteMatchingLines). Used when renaming
// an aliased entry — the alias IS the shown name, so we edit it instead of the
// file. Returns false when the map could not be written (unwritable dir, full
// card); the old map.txt is then left as it was.
static bool setMapAlias(const char* map_path, const char* key, const char* value) {
	size_t len = strlen(key) + strlen(value) + 3;
	char* pair = malloc(len);
	if (!pair)
		return false;
	snprintf(pair, len, "%s\t%s\n", key, value);
	int r = rewriteMatchingLines(map_path, key, true, pair, true);
	free(pair);
	return r == 1;
}

// Remove a basename-keyed alias line from a map.txt (key<TAB>alias). Used on
// delete so a later file that reuses the name doesn't inherit the dead entry's
// alias. No-op if the file or the key is absent.
static void dropMapKey(const char* map_path, const char* key) {
	rewriteMatchingLines(map_path, key, true, NULL, false);
}

// Full-screen blocking confirm dialog. Returns true on A, false on B.
static bool confirmModal(const char* title, const char* subtitle) {
	return UI_confirmModal(screen, title, subtitle, NULL, true, false);
}

// Simple mode: launching Settings requires the parent PIN (when one is set).
// Re-prompts on a wrong PIN, B cancels. Returns true when launch may proceed.
static bool settingsPinAllows(Entry* entry) {
	if (!gl_simple_mode || !entry || entry->type != ENTRY_PAK)
		return true;

	char settings_path[MAX_PATH];
	snprintf(settings_path, sizeof(settings_path), "%s/Tools/Settings.pak", PAKS_PATH); // as getSimpleTools lists it
	if (!exists(settings_path))
		snprintf(settings_path, sizeof(settings_path), "%s/Settings.pak", TOOLS_PATH);
	if (!exactMatch(entry->path, settings_path))
		return true;

	char pin[PINDIALOG_PIN_LEN + 1];
	if (!SimpleMode_readPin(pin))
		return true; // legacy flag file without a PIN: ungated

	bool allowed = false;
	const char* error = NULL;
	GFX_clearLayers(LAYER_ALL);
	while (!allowed) {
		char entered[PINDIALOG_PIN_LEN + 1];
		bool confirmed = UI_pinModal(screen, "Enter Settings PIN", error, entered, NULL, false, false);
		if (!confirmed)
			break;
		if (strcmp(entered, pin) == 0)
			allowed = true;
		else
			error = "Wrong PIN. Try again."; // re-init also resets digits to 0
	}
	GFX_clearLayers(LAYER_ALL);
	return allowed;
}

bool GameList_settingsPinAllows(Entry* entry) {
	return settingsPinAllows(entry);
}

typedef struct {
	int chosen;
} PickCollectionCtx;

static void pickCollectionModal_render(SDL_Surface* screen, void* vctx) {
	(void)vctx;
	ListDialog_render(screen);
}

static int pickCollectionModal_handle(void* vctx) {
	PickCollectionCtx* ctx = vctx;
	ListDialogResult r = ListDialog_handleInput();
	if (r.action == LISTDIALOG_SELECTED) {
		ctx->chosen = r.index;
		return 1;
	}
	if (r.action == LISTDIALOG_CANCEL)
		return 0;
	// a fresh press, or a held UP/DOWN's repeat, may have moved the selection
	return PAD_anyJustPressed() || PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN) ? UI_MODAL_DIRTY
																						  : UI_MODAL_CONTINUE;
}

// Copy a name into a dialog row, cut short on a UTF-8 character boundary (never half a character), terminated.
static void copyRowText(char* dst, size_t size, const char* src) {
	GameListText_copyRow(dst, size, src);
}

// Full-screen blocking collection picker. Returns the chosen collection index
// (0..count-1), COLLECTION_PICK_NEW for "New collection…", or -1 on cancel.
#define COLLECTION_PICK_NEW (-2)
static int pickCollectionModal(Array* collections) {
	// every collection, then "New collection..." (on the heap: the dialog takes any number of rows)
	int n = collections->count;
	ListDialogItem* items = calloc((size_t)n + 1, sizeof(ListDialogItem));
	if (!items)
		return -1;
	for (int i = 0; i < n; i++) {
		Entry* c = collections->items[i];
		copyRowText(items[i].text, LISTDIALOG_MAX_TEXT, c->name);
		items[i].prepend_icons[0] = -1;
		items[i].append_icons[0] = -1;
	}
	copyRowText(items[n].text, LISTDIALOG_MAX_TEXT, "New collection...");
	items[n].prepend_icons[0] = -1;
	items[n].append_icons[0] = -1;
	int count = n + 1;

	ListDialog_init("Add to collection");
	ListDialog_setItems(items, count);
	free(items); // the dialog keeps its own copy

	PickCollectionCtx ctx = {.chosen = -1};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = pickCollectionModal_render,
		.handle = pickCollectionModal_handle,
		.ctx = &ctx,
		.quit_flag = NULL,
		.timeout_ms = 0,
		.clear_layers = true,
		.reset_pad = false,
	};
	UI_modalLoop(&opts);
	ListDialog_quit();

	if (ctx.chosen < 0)
		return -1;
	if (ctx.chosen == n)
		return COLLECTION_PICK_NEW;
	return ctx.chosen;
}

// Append the ROM's SD-relative path to a collection .txt (deduped).
// rom_path is a file path: for folder games the caller passes the resolved
// folder-named cue/m3u (getCollection types every non-.pak line ENTRY_ROM,
// so a bare folder line would produce a broken entry).
static void addRomToCollectionFile(const char* collection_path, const char* rom_path) {
	if (!prefixMatch(SDCARD_PATH, rom_path))
		return;
	const char* rel = rom_path + strlen(SDCARD_PATH);

	FILE* f = fopen(collection_path, "r");
	if (f) {
		char line[MAX_PATH];
		while (fgets(line, sizeof(line), f) != NULL) {
			normalizeNewline(line);
			trimTrailingNewlines(line);
			if (exactMatch(line, rel)) {
				fclose(f);
				return; // already present
			}
		}
		fclose(f);
	}

	FILE* out = fopen(collection_path, "a");
	if (out) {
		fprintf(out, "%s\n", rel);
		fclose(out);
	}
}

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
static bool doRename(Entry* entry, int sel) {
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
	bool folder_game = entryFolderGame(entry, game_file);
	char alias_dir[MAX_PATH], alias_key[MAX_PATH], home_map[MAX_PATH];
	RomKey_aliasSource(entry->path, ROMS_PATH, alias_dir, sizeof(alias_dir), alias_key, sizeof(alias_key));
	snprintf(home_map, sizeof(home_map), "%s/map.txt", alias_dir);
	if (!setMapAlias(home_map, alias_key, newname)) {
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
	dropMapKey(coll_map, lslash ? lslash + 1 : legacy_file);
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
	listArtForget();
	free(newname);
	return true;
}

///////////////////////////////////////
// Collections: Rename and Delete

// A row of the Collections list: a Collections/<name>.txt on the Collections tab, or in its list pushed over a tab
// while the tab is hidden. Simple mode never renames or deletes one (kids can't remove the curated collections), so
// its menu items, hint and actions all key off this.
static bool isCollectionRow(Entry* entry) {
	size_t n = strlen(COLLECTIONS_PATH);
	return !gl_simple_mode && entry && GameList_lookTab() == MENU_TAB_COLLECTIONS && exactMatch(top->path, COLLECTIONS_PATH) && entry->type == ENTRY_DIR &&
		   suffixMatch(".txt", entry->path) && strncmp(entry->path, COLLECTIONS_PATH, n) == 0 &&
		   entry->path[n] == '/' && !strchr(entry->path + n + 1, '/');
}

// A collection's name: its file name without ".txt".
static void collectionStem(const char* path, char* out /* MAX_PATH */) {
	GameListText_collectionStem(path, out, MAX_PATH);
}

// A one-button notice (A or B closes it).
static void collectionNotice(const char* title, const char* subtitle) {
	UI_confirmModalHints(screen, title, subtitle, (char*[]){"A", "OK", NULL}, NULL, true, false);
}

// Move the file. A case-only change goes old -> <new>.txt.part -> <new>.txt: on case-insensitive storage (the FAT
// card) a direct rename to the same name may do nothing. getCollections finishes a .part left by a cut-short rename.
static bool moveCollectionFile(const char* old_path, const char* new_path, bool case_only) {
	if (!case_only) {
		if (exists((char*)new_path))
			return false; // a file the list doesn't show (the validator saw only the listed names)
		return rename(old_path, new_path) == 0;
	}
	char part_path[MAX_PATH];
	snprintf(part_path, sizeof(part_path), "%s.part", new_path);
	if (exists(part_path) || rename(old_path, part_path) != 0)
		return false;
	if (rename(part_path, new_path) != 0) {
		rename(part_path, old_path); // put it back; else the next listing finishes it
		return false;
	}
	return true;
}

// The row of `list` showing `path` (after a reload), or -1.
static int rowFor(Directory* list, const char* path) {
	for (int i = 0; i < list->entries->count; i++)
		if (exactMatch(((Entry*)list->entries->items[i])->path, path))
			return i;
	return -1;
}

// After a collection changed: the tabs (MenuTabs_reload), and the Collections list when it is pushed over a tab
// (the hidden tab's), keeping its row `sel`. Returns the Collections list.
static Directory* reloadCollections(int root_sel, int sel) {
	MenuTabs_reload(root_sel, MENU_RELOAD_PINS | MENU_RELOAD_COLLECTIONS);
	if (stack->count > 1)
		reloadDirectoryAt(stack->count - 1, sel);
	return stack->items[stack->count - 1];
}

// Every collection's name, for CollName_validate: names[i] points into stems. Returns the count (0 when memory ran
// out); the caller frees stems and names.
static int collectionNames(char (**stems_out)[MAX_PATH], const char*** names_out) {
	Array* colls = getCollections();
	int n = colls->count;
	char (*stems)[MAX_PATH] = n ? malloc((size_t)n * MAX_PATH) : NULL;
	const char** names = n ? malloc((size_t)n * sizeof(char*)) : NULL;
	if (n && (!stems || !names))
		n = 0;
	for (int i = 0; i < n; i++) {
		collectionStem(((Entry*)colls->items[i])->path, stems[i]);
		names[i] = stems[i];
	}
	EntryArray_free(colls);
	*stems_out = stems;
	*names_out = names;
	return n;
}

// Rename: the keyboard prefilled with the name; a rejected name says why and reopens the keyboard with it. The
// games and their order stay (the file is moved, not rewritten). Returns true when the collection was renamed.
static bool doRenameCollection(Entry* entry, int root_sel) {
	int sel = top->selected;
	char old_path[MAX_PATH], old_stem[MAX_PATH];
	snprintf(old_path, sizeof(old_path), "%s", entry->path);
	collectionStem(old_path, old_stem);

	char (*stems)[MAX_PATH];
	const char** names;
	int n = collectionNames(&stems, &names);

	char* attempt = strdup(old_stem);
	char* newname = NULL;
	CollNameResult r = COLLNAME_SAME;
	while (attempt) {
		newname = UIKeyboard_openWith("Rename collection", attempt);
		requestBackgroundReupload(); // the keyboard cleared the layers
		free(attempt);
		attempt = NULL;
		if (!newname) // B, or an emptied line
			break;
		r = CollName_validate(old_stem, newname, names, n);
		if (r == COLLNAME_OK || r == COLLNAME_SAME)
			break;
		collectionNotice("Can't use that name", CollName_reason(r));
		attempt = newname; // back to the keyboard with what was typed
		newname = NULL;
	}
	free(stems);
	free(names);
	if (!newname || r != COLLNAME_OK) {
		free(newname);
		return false;
	}

	char new_path[MAX_PATH];
	snprintf(new_path, sizeof(new_path), "%s/%s.txt", COLLECTIONS_PATH, newname);
	if (!moveCollectionFile(old_path, new_path, CollName_isCaseOnly(old_stem, newname))) {
		LOG_warn("Collections: rename %s -> %s failed\n", old_path, new_path);
		collectionNotice("Couldn't rename the collection", newname);
		free(newname);
		return false;
	}

	// The old name's alias in Collections/map.txt would hide the new name (an alias is the shown name): drop it.
	char coll_map[MAX_PATH];
	snprintf(coll_map, sizeof(coll_map), "%s/map.txt", COLLECTIONS_PATH);
	dropMapKey(coll_map, strrchr(old_path, '/') + 1);
	// a pin of the collection follows it, in its place
	char new_name[MAX_PATH];
	getDisplayName(new_path, new_name);
	Shortcuts_replacePath(old_path + strlen(SDCARD_PATH), new_path + strlen(SDCARD_PATH), new_name);
	CollCount_invalidate(old_path);
	CollCount_invalidate(new_path);

	// the highlight follows the renamed row (the list is sorted by name, so it can move)
	Directory* list = reloadCollections(root_sel, sel);
	int row = rowFor(list, new_path);
	if (row >= 0 && row != list->selected) { // windowed as reloadDirectoryAt
		list->selected = row;
		ListWindow_reveal(list->entries->count, GameList_bodyRows(), row, &list->start,
						  &list->end);
	}
	free(newname);
	return true;
}

// Delete: only Collections/<name>.txt goes (the games stay), with its alias, pins and count. The highlight lands on
// the next row (the same index), else the previous one; deleting the last collection drops the tab.
static void doDeleteCollection(Entry* entry, int root_sel) {
	int sel = top->selected;
	char title[MAX_PATH + 16];
	snprintf(title, sizeof(title), "Delete '%s'?", entry->name);
	if (!UI_confirmModalHints(screen, title, "The games stay in your library.",
							  (char*[]){"B", "CANCEL", "A", "DELETE", NULL}, NULL, true, false))
		return;
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s", entry->path);
	if (unlink(path) != 0) {
		LOG_warn("Collections: delete %s failed\n", path);
		collectionNotice("Couldn't delete the collection", entry->name);
		return;
	}
	char coll_map[MAX_PATH];
	snprintf(coll_map, sizeof(coll_map), "%s/map.txt", COLLECTIONS_PATH);
	dropMapKey(coll_map, strrchr(path, '/') + 1);
	Shortcuts_remove(entry);
	CollCount_invalidate(path);
	reloadCollections(root_sel, sel); // entry is freed from here on
}

// Add to collection: the picker, or "New collection..." and its name on the keyboard (a rejected name says why and
// reopens the keyboard with it, as Rename does). A new collection rebuilds the tabs: the Collections tab (or the
// root menu's Collections item) may appear with it.
static void doAddToCollection(const char* rom_path, int root_sel, int sel) {
	Array* collections = getCollections();
	int pick = pickCollectionModal(collections);

	if (pick == COLLECTION_PICK_NEW) {
		char (*stems)[MAX_PATH];
		const char** names;
		int n = collectionNames(&stems, &names);
		char* attempt = NULL; // the keyboard opens empty
		char* name = NULL;
		for (;;) {
			name = UIKeyboard_openWith("New collection name", attempt);
			requestBackgroundReupload(); // keyboard cleared the layers, same row stays
			free(attempt);
			attempt = NULL;
			if (!name) // B, or an emptied line
				break;
			CollNameResult r = CollName_validate(NULL, name, names, n);
			if (r == COLLNAME_OK)
				break;
			collectionNotice("Can't use that name", CollName_reason(r));
			attempt = name; // back to the keyboard with what was typed
			name = NULL;
		}
		free(stems);
		free(names);
		if (name) {
			mkdir_p(COLLECTIONS_PATH);
			char coll_path[MAX_PATH];
			snprintf(coll_path, sizeof(coll_path), "%s/%s.txt", COLLECTIONS_PATH, name);
			addRomToCollectionFile(coll_path, rom_path);
			CollCount_invalidate(coll_path);
			// the first collection shows the Collections tab (or its root menu item); a list pushed over the root may
			// be the Collections one
			MenuTabs_reload(root_sel, MENU_RELOAD_COLLECTIONS);
			if (stack->count > 1)
				reloadDirectoryAt(stack->count - 1, sel);
			free(name);
		}
	} else if (pick >= 0 && pick < collections->count) {
		Entry* coll = collections->items[pick];
		addRomToCollectionFile(coll->path, rom_path);
		CollCount_invalidate(coll->path); // the stamps would catch it too; FAT mtime is 2 s coarse
	}

	EntryArray_free(collections);
}

// Resolve <emu-pak-dir>/<marker> for `entry` — the marker file an emu pak ships
// beside its launch.sh to opt into a feature. Returns false if no pak path can
// be formed. Shared by entryEmuMarker (capability probes), ctxEmuOptions and
// ctxLaunchOptions.
static bool entryEmuMarkerPath(Entry* entry, const char* marker, char* out_path) {
	char emu_name[MAX_PATH];
	getEmuName(entry->path, emu_name);
	getEmuPath(emu_name, out_path);
	char* slash = strrchr(out_path, '/');
	if (!slash)
		return false;
	strcpy(slash + 1, marker); // replaces "launch.sh"; same dir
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
	if (entry->type != ENTRY_ROM && !entryFolderGame(entry, game_file))
		return false;
	if (!prefixMatch(ROMS_PATH, entry->path))
		return false;
	char pak_path[MAX_PATH];
	if (entryEmuMarkerPath(entry, marker, pak_path))
		*cache_val = exists(pak_path);
	return *cache_val;
}

// Netplay-capable = the entry's owning emu pak ships a "netplay" marker file
// beside its launch.sh.
static char netplay_cap_path[MAX_PATH] = {0};
static bool netplay_cap = false;
static bool entryNetplayCapable(Entry* entry) {
	return entryEmuMarker(entry, "netplay", netplay_cap_path, &netplay_cap);
}

// Exported for search.c: same one-entry cache, same marker probe.
bool GameList_entryNetplayCapable(Entry* entry) {
	return entryNetplayCapable(entry);
}

// Mirrors entryNetplayCapable: an emu pak opts into the pre-launch options
// editor by shipping options.sh beside its launch.sh.
static char emuopts_cap_path[MAX_PATH] = {0};
static bool emuopts_cap = false;
static bool entryEmuOptionsCapable(Entry* entry) {
	return entryEmuMarker(entry, "options.sh", emuopts_cap_path, &emuopts_cap);
}

// A pak opts into Launch options (per-game cores / CPU / GPU, then launch) by
// shipping launch_options.sh beside its launch.sh.
static char launchopts_cap_path[MAX_PATH] = {0};
static bool launchopts_cap = false;
static bool entryLaunchOptionsCapable(Entry* entry) {
	return entryEmuMarker(entry, "launch_options.sh", launchopts_cap_path, &launchopts_cap);
}

#define ARTFETCH_STATUS_PATH "/tmp/nextui_artfetch.status"
#define ARTFETCH_TIMEOUT_MS 120000 // up to 4 downloads plus composing the mix
#define ARTFETCH_RESULT_MS 1500
#define ARTFETCH_PENDING 4					 // cancelled fetches still watched for their art
#define ARTFETCH_PENDING_MS (10 * 60 * 1000) // how long one is watched before it is given up
#define ARTFETCH_POLL_MS 1000

// Each fetch's own status file (this nextui's pid and a count): a cancelled or timed-out scraper is left running and
// still writes its file, which must not be read as a later fetch's.
static void artFetchStatusPath(char* out, size_t size) {
	static unsigned run = 0;
	// an earlier nextui's parked fetches are watched by no one (it quit on a launch): their files go
	char mine[32];
	snprintf(mine, sizeof(mine), "nextui_artfetch.status.%d.", (int)getpid());
	DIR* dh = opendir("/tmp");
	if (dh) {
		struct dirent* dp;
		while ((dp = readdir(dh))) {
			if (prefixMatch("nextui_artfetch.status.", dp->d_name) && !prefixMatch(mine, dp->d_name)) {
				char stale[MAX_PATH];
				snprintf(stale, sizeof(stale), "/tmp/%s", dp->d_name);
				unlink(stale);
			}
		}
		closedir(dh);
	}
	snprintf(out, size, "%s.%d.%u", ARTFETCH_STATUS_PATH, (int)getpid(), ++run);
}

// A fetch's art landed: drop every cached copy of the game's pictures.
static void artFetchLanded(const char* rom, const char* out_png) {
	// the List's thumbnails, each in both compose modes (the root .media picture, the screenshot, box art, and List
	// art's mix, 2D box art, wheel and 3D box art) and the Carousel, Grid and Backdrop pictures (HomeArt, which may
	// hold a placeholder or a miss for it)
	char variant[MAX_PATH];
	thumbCacheInvalidate(out_png);
	if (ROM_cartLabelPath(rom, variant, sizeof(variant)))
		thumbCacheInvalidate(variant); // a .p8.png cart's label, shown until now
	ROM_displayArtPath(rom, ART_TYPE_SCREENSHOT, false, variant, sizeof(variant));
	thumbCacheInvalidate(variant);
	ROM_displayArtPath(rom, ART_TYPE_BOXART, false, variant, sizeof(variant));
	thumbCacheInvalidate(variant);
	const int fitted[] = {GAME_LIST_ART_MIX, GAME_LIST_ART_BOXART2D, GAME_LIST_ART_WHEEL, GAME_LIST_ART_BOXART3D};
	for (int i = 0; i < (int)(sizeof(fitted) / sizeof(fitted[0])); i++) {
		ROM_findListArt(rom, fitted[i], variant, sizeof(variant)); // a miss names the screenshot
		thumbCacheInvalidate(variant);
	}
	static const char* extra_variants[] = {"hero", "landscape"};
	for (size_t i = 0; i < sizeof(extra_variants) / sizeof(extra_variants[0]); i++) {
		if (ROM_findArtVariant(rom, extra_variants[i], variant, sizeof(variant)))
			thumbCacheInvalidate(variant);
	}
	HomeArt_forget(rom);
	GameInfo_forget(rom);
	listArtForget();
}

// Delete: remove the deleted game's art, every picture the scraper writes and the lists read
// (<dir>/.media/<variant>/<stem>.png and the root <dir>/.media/<stem>.png, and a .jpg/.jpeg of each). art_rom is the ROM file, or a folder game's
// folder (its art is named after the folder, beside it). Exact paths only: another game whose name starts the same keeps
// its art, and the console's own background and logo (.media/bg.png, logo.png) are never a game's. Saves and states
// are the player's: kept.
static void deleteGameArt(const char* art_rom) {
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
	char info_json[MAX_PATH];
	if (ROM_findInfoJson(art_rom, info_json, sizeof(info_json)))
		unlink(info_json);
	for (int i = 0; i < (int)(sizeof(variants) / sizeof(variants[0])); i++) {
		char png[MAX_PATH];
		ROM_mediaArtVariantPath(art_rom, variants[i], png, sizeof(png));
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

// Fetches cancelled (B) or timed out while their scraper runs on: watched from the game list (artFetchPoll) so their
// art shows once it lands. The oldest gives way to a new one.
static struct {
	bool on;
	unsigned long since;
	char status[MAX_PATH], rom[MAX_PATH], out_png[MAX_PATH];
} artfetch_pending[ARTFETCH_PENDING];

static void artFetchPark(const char* status, const char* rom, const char* out_png, unsigned long now) {
	int slot = 0;
	for (int i = 0; i < ARTFETCH_PENDING; i++) {
		if (!artfetch_pending[i].on) {
			slot = i;
			break;
		}
		if (artfetch_pending[i].since < artfetch_pending[slot].since)
			slot = i;
	}
	if (artfetch_pending[slot].on)
		unlink(artfetch_pending[slot].status);
	artfetch_pending[slot].on = true;
	artfetch_pending[slot].since = now;
	snprintf(artfetch_pending[slot].status, MAX_PATH, "%s", status);
	snprintf(artfetch_pending[slot].rom, MAX_PATH, "%s", rom);
	snprintf(artfetch_pending[slot].out_png, MAX_PATH, "%s", out_png);
}

// Once a second: a parked fetch that finished drops its game's cached art (and redraws), one that failed or ran too
// long is let go; either way its status file goes.
static void artFetchPoll(unsigned long now, bool* dirty) {
	static unsigned long last = 0;
	if (now - last < ARTFETCH_POLL_MS)
		return;
	last = now;
	for (int i = 0; i < ARTFETCH_PENDING; i++) {
		if (!artfetch_pending[i].on)
			continue;
		char status[32] = "";
		getFile(artfetch_pending[i].status, status, sizeof(status));
		char* nl = strchr(status, '\n');
		if (nl)
			*nl = '\0';
		bool done = strcmp(status, "done") == 0;
		if (done) {
			artFetchLanded(artfetch_pending[i].rom, artfetch_pending[i].out_png);
			*dirty = true;
		}
		if (done || strcmp(status, "notfound") == 0 || strcmp(status, "error") == 0 ||
			now - artfetch_pending[i].since > ARTFETCH_PENDING_MS) {
			unlink(artfetch_pending[i].status);
			artfetch_pending[i].on = false;
		}
	}
}

// Fit a game name onto one line of the modal title (font.large), ellipsizing
// when it's wider than the modal (the loading overlay assumes a single-line
// title, so an unbounded name would wrap into the subtitle). UTF-8 aware.
static int artFetchMeasure(void* ctx, const char* utf8) {
	(void)ctx;
	int w = 0;
	GFX_measureText(font.large, utf8, &w, NULL);
	return w;
}

static void artFetchTitle(const char* name, char* out, size_t out_size) {
	GameListText_fitTitle(name, out, out_size, screen->w - 2 * UI_listTextX(), artFetchMeasure, NULL); // margin to margin
}

typedef struct {
	const char* title;
	const char* subtitle;
} ArtFetchNoticeCtx;

static void artFetchNotice_render(SDL_Surface* screen, void* vctx) {
	ArtFetchNoticeCtx* ctx = vctx;
	GFX_clear(screen);
	UI_renderLoadingOverlay(screen, ctx->title, ctx->subtitle);
}

static int artFetchNotice_handle(void* vctx) {
	(void)vctx;
	return PAD_justPressed(BTN_B) ? 0 : UI_MODAL_CONTINUE;
}

// Blocking notice shown on the same modal for up to ARTFETCH_RESULT_MS (B
// dismisses early). Used for the pre-flight "no WiFi" message.
static void artFetchNotice(const char* game_name, const char* subtitle) {
	char title[256];
	artFetchTitle(game_name, title, sizeof(title));
	ArtFetchNoticeCtx ctx = {title, subtitle};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = artFetchNotice_render,
		.handle = artFetchNotice_handle,
		.ctx = &ctx,
		.quit_flag = NULL,
		.timeout_ms = ARTFETCH_RESULT_MS,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);
	GFX_clearLayers(LAYER_ALL);
}

typedef struct {
	unsigned long start;
	char stage[16];
	const char* result; // terminal/cancel message once set
	unsigned long result_until;
	const char* title;
	const char* out_png;
	const char* rom;	// the entry's path: HomeArt's key for its pictures
	const char* status; // this fetch's status file (artFetchStatusPath)
	bool landed;		// "done" was read: the art is in
} ArtFetchModalCtx;

static void artFetchModal_render(SDL_Surface* screen, void* vctx) {
	ArtFetchModalCtx* ctx = vctx;
	const char* sub = ctx->result;
	if (!sub) {
		if (strcmp(ctx->stage, "searching") == 0)
			sub = "Searching...";
		else if (strcmp(ctx->stage, "downloading") == 0)
			sub = "Downloading...";
		else if (strcmp(ctx->stage, "saving") == 0)
			sub = "Adding art...";
		else if (strcmp(ctx->stage, "compositing") == 0)
			sub = "Building mix...";
		else
			sub = "Starting...";
	}
	GFX_clear(screen);
	UI_renderLoadingOverlay(screen, ctx->title, sub);
}

static int artFetchModal_handle(void* vctx) {
	ArtFetchModalCtx* ctx = vctx;
	unsigned long now = SDL_GetTicks();

	if (!ctx->result) {
		if (PAD_justPressed(BTN_B)) {
			ctx->result = "Cancelled";
		} else {
			char status[32] = "";
			getFile((char*)ctx->status, status, sizeof(status));
			char* nl = strchr(status, '\n');
			if (nl)
				*nl = '\0';

			if (strcmp(status, "done") == 0) {
				artFetchLanded(ctx->rom, ctx->out_png);
				ctx->landed = true;
				ctx->result = "Artwork added";
			} else if (strcmp(status, "notfound") == 0) {
				ctx->result = "No art found";
			} else if (strcmp(status, "error") == 0) {
				ctx->result = "Art fetch failed";
			} else if (now - ctx->start > ARTFETCH_TIMEOUT_MS) {
				ctx->result = "Art fetch timed out";
			} else if (status[0] && strcmp(status, ctx->stage) != 0) {
				snprintf(ctx->stage, sizeof(ctx->stage), "%s", status);
				return UI_MODAL_DIRTY;
			}
		}
		if (ctx->result) {
			ctx->result_until = now + ARTFETCH_RESULT_MS;
			return UI_MODAL_DIRTY;
		}
	} else if (now >= ctx->result_until) {
		return 0;
	}
	return UI_MODAL_CONTINUE;
}

// Blocking box-art fetch modal. Shows staged progress while the spawned scraper
// runs, polling the status file each frame; B cancels (the background scraper is
// left to finish on its own, watched by artFetchPoll so its art shows if it lands).
// On "done" the thumbnail cache is invalidated so the game list reloads the new
// art when the modal closes (nextui.c marks the list dirty after runContextAction).
// Mirrors the blocking-modal idiom used by Delete/Rename in this same dispatcher.
static void artFetchModal(const char* game_name, const char* rom, const char* out_png, const char* status) {
	char title[256];
	artFetchTitle(game_name, title, sizeof(title));
	ArtFetchModalCtx ctx = {
		.start = SDL_GetTicks(),
		.stage = "starting",
		.title = title,
		.out_png = out_png,
		.rom = rom,
		.status = status,
	};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = artFetchModal_render,
		.handle = artFetchModal_handle,
		.ctx = &ctx,
		.quit_flag = NULL,
		.timeout_ms = 0,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);

	// a fetch that ended on its own result is over; a cancelled or timed-out one may still land its art
	char last[32] = "";
	getFile((char*)status, last, sizeof(last));
	if (ctx.landed || strncmp(last, "notfound", 8) == 0 || strncmp(last, "error", 5) == 0)
		unlink(status);
	else
		artFetchPark(status, rom, out_png, SDL_GetTicks());
	GFX_clearLayers(LAYER_ALL);
}

static Entry* ctx_target = NULL; // Home's entry while its menu is open (an owned copy)

void GameList_contextMenuClosed(void) {
	if (ctx_target)
		Entry_free(ctx_target);
	ctx_target = NULL;
}

// Refresh games: rescan the emulator list and rebuild every tab
static void ctxRefresh(int root_sel) {
	Content_invalidateEmulist();
	// the marker probes and the List's art are per path: a pak or art added on the card since must show
	netplay_cap_path[0] = '\0';
	emuopts_cap_path[0] = '\0';
	launchopts_cap_path[0] = '\0';
	listArtForget();
	thumbCacheForgetMisses();
	HomeArt_forgetAll();
	MenuTabs_reload(root_sel, MENU_RELOAD_ALL);
	// a hidden tab's list pushed over the root (its menu offers Refresh games too)
	for (int i = 1; i < stack->count; i++)
		reloadDirectoryAt(i, ((Directory*)stack->items[i])->selected);
}

// Pin to Home (a game or a tool): add a shortcut and refresh the pins
static void ctxPin(Entry* entry, int root_sel, int sel) {
	if (entry) {
		Shortcuts_add(entry);
		GameList_invalidateBackground();
		MenuTabs_reload(root_sel, MENU_RELOAD_PINS);
		if (stack->count > 1)
			reloadDirectoryAt(stack->count - 1, sel);
	}
}

// Unpin from Home (a game, a tool or another pinned row): drop the shortcut and refresh the pins
static void ctxUnpin(Entry* entry, int root_sel, int sel) {
	if (entry) {
		Shortcuts_remove(entry);
		GameList_invalidateBackground();
		MenuTabs_reload(root_sel, MENU_RELOAD_PINS);
		if (stack->count > 1)
			reloadDirectoryAt(stack->count - 1, sel);
	}
}

// Delete: confirm, remove the file/folder, prune collections, aliases and the rom index
static void ctxDeleteRom(Entry* entry, int root_sel, int sel) {
	if (entry) {
		char game_file[MAX_PATH];
		char parent_dir[MAX_PATH];
		bool folder_game = entryFolderGame(entry, game_file);
		if (entry->type != ENTRY_ROM && !folder_game)
			return;
		if (confirmModal("Delete ROM?", entry->name)) {
			Content_sourcesChanged(); // a card edit made over SFTP since the start must not be stamped fresh
			bool caches_fresh = Content_romCachesFresh();
			const char* removed = entry->path;
			if (folder_game)
				removeRecursive(entry->path);
			else if (isFolderGameFile(entry->path, parent_dir)) {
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
					removeCollectionLines(del_line + strlen(SDCARD_PATH));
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
						dropMapKey(amap, home_key);
					}
					snprintf(amap, sizeof(amap), "%s/map.txt", COLLECTIONS_PATH);
					dropMapKey(amap, coll_key);
				}
				// its art (kept by the folder game's name for a folder game) and its cached and generated pictures
				deleteGameArt(removed);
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
			listArtForget();
			// every list pushed over the root (e.g. Home > Consoles > GBA: the
			// Consoles list counts GBA's games), not only the top one
			for (int i = 1; i < stack->count; i++)
				reloadDirectoryAt(i, i == stack->count - 1 ? sel : ((Directory*)stack->items[i])->selected);
		}
	}
}

// Rename: rename a rom or folder game, then refresh pins and recents
static void ctxRenameRom(Entry* entry, int root_sel, int sel) {
	if (entry) {
		char game_file[MAX_PATH];
		if (entry->type == ENTRY_ROM || entryFolderGame(entry, game_file))
			if (doRename(entry, sel))
				// root too: refresh any pinned copy (mirrors pin/unpin); the recents carry the new alias; the Games tab
				// lists the ROM index, which names the game too (ROMS)
				MenuTabs_reload(root_sel, MENU_RELOAD_PINS | MENU_RELOAD_RECENTS | MENU_RELOAD_ROMS);
	}
}

// Add to collection: add the rom (or a folder game's resolved cue/m3u)
static void ctxAddToCollection(Entry* entry, int root_sel, int sel) {
	if (entry) {
		char game_file[MAX_PATH];
		if (entry->type == ENTRY_ROM)
			doAddToCollection(entry->path, root_sel, sel);
		else if (entryFolderGame(entry, game_file))
			// collections hold file paths: write the resolved cue/m3u
			doAddToCollection(game_file, root_sel, sel);
	}
}

// Launch with Netplay: arm the netplay flag and launch, disarming it if nothing was queued
static void ctxNetplay(Entry* entry, bool from_home) {
	if (entry && entryNetplayCapable(entry)) {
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

// Emulator options: run the pak's pre-launch options.sh for this rom
static void ctxEmuOptions(Entry* entry, bool from_home) {
	if (entry && entryEmuOptionsCapable(entry)) {
		// folder games: hand options.sh the resolved cue/m3u, not the
		// folder (a dotted folder name would derive a different rom key),
		// but keep last_path on the folder so loadLast reselects it
		char game_file[MAX_PATH];
		char* rom_arg = entry->path;
		if (entry->type == ENTRY_DIR && entryFolderGame(entry, game_file))
			rom_arg = game_file;
		char pak_path[MAX_PATH];
		if (entryEmuMarkerPath(entry, "options.sh", pak_path)) {
			// options.sh cd's to its own dir, so it must be invoked by the
			// absolute path getEmuPath already produced.
			// From Home (Continue or a pin) the return must open Home, as for its own launches;
			// saveLast consumes the mark, and a script that never launched must not leave it set.
			if (from_home)
				MenuTabs_markHomeLaunch();
			openScript(pak_path, rom_arg, entry->path);
			MenuTabs_clearHomeLaunch();
		}
	}
}

// Launch options: run the pak's launch_options.sh for this rom. Its Launch row leaves
// PENDING_LAUNCH_PATH, and the restarted nextui launches the rom (pendingLaunch).
static void ctxLaunchOptions(Entry* entry, bool from_home) {
	if (entry && entryLaunchOptionsCapable(entry)) {
		// folder games: the resolved cue/m3u, as for Emulator options
		char game_file[MAX_PATH];
		char* rom_arg = entry->path;
		if (entry->type == ENTRY_DIR && entryFolderGame(entry, game_file))
			rom_arg = game_file;
		char pak_path[MAX_PATH];
		if (entryEmuMarkerPath(entry, "launch_options.sh", pak_path)) {
			// from Home the return (B, or the game Launch starts) must open Home; see ctxEmuOptions
			if (from_home)
				MenuTabs_markHomeLaunch();
			openScript(pak_path, rom_arg, entry->path);
			MenuTabs_clearHomeLaunch();
		}
	}
}

// Fetch art: spawn the scraper for this rom behind a blocking progress modal
static void ctxFetchArt(Entry* entry) {
	if (entry) {
		char af_rom[MAX_PATH], af_out[MAX_PATH], af_tag[MAX_PATH];
		if (!entryArtInfo(entry, af_rom, af_out, af_tag))
			return;
		if (!Wifi_isConnected()) {
			artFetchNotice(entry->name, "Connect to WiFi to fetch art");
			return;
		}
		char status[MAX_PATH];
		artFetchStatusPath(status, sizeof(status));
		AutoArt_stop();
		putFile(status, "starting");
		openArtFetch(af_rom, af_out, af_tag, status);
		artFetchModal(entry->name, entry->path, af_out, status); // blocking modal until done/cancel/timeout
	}
}

static int lookCategory(void);

// The Layout panel's page for the screen shown: Home, a main-menu tab's root (or that tab's list pushed over another),
// else a game list (the Games tab, a console's or a collection's games and its plain folders, Search, Recents).
static LPPage layoutPanelPage(void) {
	switch (lookCategory()) {
	case MENU_TAB_CAT_HOME:
		return LP_PAGE_HOME;
	case MENU_CAT_CONSOLES:
		return LP_PAGE_CONSOLES;
	case MENU_CAT_COLLECTIONS:
		return LP_PAGE_COLLECTIONS;
	case MENU_CAT_TOOLS:
		return LP_PAGE_TOOLS;
	default:
		return LP_PAGE_GAMELISTS;
	}
}

void GameList_layoutChanged(void) {
	// what a fresh start in the new layout has (nextui reads the settings anew after Settings): every view's state
	// starts over (the tab generation), no marquee or list art of the old one, each list's window rebuilt around its
	// selection (MenuTabs_clampWindow keeps the row); Home rebuilds itself on its style's change (home.c ensureBuilt)
	MenuTabs_layoutChanged();
	GFX_clearLayers(LAYER_SCROLLTEXT);
	ScrollText_clear(&list_scroll);
	for (int i = 0; stack && i < stack->count; i++) {
		Directory* d = stack->items[i];
		MenuTabs_clampWindow(d->entries->count, GameList_bodyRows(), &d->selected, &d->start, &d->end);
	}
	requestBackgroundReupload();
	bool has_row = top && top->entries->count > 0 && top->selected >= 0 && top->selected < top->entries->count;
	readyResume(has_row ? top->entries->items[top->selected] : NULL);
}

// Dispatch a selected context-menu item (ids: menu_items_model.h; the rows: optionsMenuItems).
// Runs in nextui.c's main loop; blocking modals here are safe (the flip is
// synchronous, and UIKeyboard_open already blocks mid-loop from Search).
void GameList_runContextAction(int id) {
	int sel = top->selected;
	// a menu opened from Home acts on Home's entry (an owned copy), not the pins list's row
	bool from_home = ctx_target != NULL;
	Entry* entry = from_home															? ctx_target
				   : (top->entries->count > 0 && sel >= 0 && sel < top->entries->count) ? top->entries->items[sel]
																						: NULL;
	int root_sel = ((Directory*)stack->items[0])->selected;

	switch (id) {
	case MENU_ID_REFRESH: // THIS PAGE (a root)
		ctxRefresh(root_sel);
		break;
	case MENU_ID_TOOLS:		  // THIS PAGE (a root), offered while the Tools tab is hidden
	case MENU_ID_CONSOLES:	  // same, Consoles tab
	case MENU_ID_COLLECTIONS: // same, Collections tab
	case MENU_ID_GAMES:		  // same, Games tab
		// Push the tab's list over the current tab so B comes back to it.
		// It is a direct child of the Home tab only; from any other tab
		// openDirectory would rebuild the stack on Home.
		{
			MenuTabId pushed = MENU_TAB_TOOLS;
			if (id == MENU_ID_CONSOLES)
				pushed = MENU_TAB_CONSOLES;
			else if (id == MENU_ID_COLLECTIONS)
				pushed = MENU_TAB_COLLECTIONS;
			else if (id == MENU_ID_GAMES)
				pushed = MENU_TAB_GAMES;
			pushTabOverTab(pushed, NULL);
		}
		break;
	case MENU_ID_LAYOUT: // THIS PAGE > Layout: the Layout panel for the page shown
		LayoutPanel_open(layoutPanelPage());
		break;
	case MENU_ID_PIN_TOOL:
	case MENU_ID_PIN:
		ctxPin(entry, root_sel, sel);
		break;
	case MENU_ID_UNPIN_ROW: // a pinned row that is neither a game nor a tool
	case MENU_ID_UNPIN_TOOL:
	case MENU_ID_UNPIN:
		ctxUnpin(entry, root_sel, sel);
		break;
	case MENU_ID_DELETE:
		ctxDeleteRom(entry, root_sel, sel);
		break;
	case MENU_ID_RENAME:
		ctxRenameRom(entry, root_sel, sel);
		break;
	case MENU_ID_RENAME_COLLECTION: // a Collections-tab row
		if (isCollectionRow(entry))
			doRenameCollection(entry, root_sel);
		break;
	case MENU_ID_DELETE_COLLECTION: // a Collections-tab row
		if (isCollectionRow(entry))
			doDeleteCollection(entry, root_sel);
		break;
	case MENU_ID_ADD_TO_COLLECTION:
		ctxAddToCollection(entry, root_sel, sel);
		break;
	case MENU_ID_RESUME: // offered while A starts fresh: the save state, as X
		readyResume(entry);
		if (entry && resume.can_resume) {
			resume.should_resume = true;
			if (from_home)
				MenuTabs_markHomeLaunch(); // Entry_open clears it
			Entry_open(entry);
			resume.should_resume = false; // as the list's A: never left set when nothing launched
		}
		break;
	case MENU_ID_PLAY_FROM_START: // offered while A resumes: a fresh start, the save state left as it is
		if (entry) {
			resume.should_resume = false; // openRom then hands minarch the default slot, never the auto-resume one
			if (from_home)
				MenuTabs_markHomeLaunch();
			Entry_open(entry);
		}
		break;
	case MENU_ID_NETPLAY:
		ctxNetplay(entry, from_home);
		break;
	case MENU_ID_EMU_OPTIONS: // the pre-launch editor
		ctxEmuOptions(entry, from_home);
		break;
	case MENU_ID_LAUNCH_OPTIONS: // per-game cores / CPU / GPU, then launch
		ctxLaunchOptions(entry, from_home);
		break;
	case MENU_ID_FETCH_ART:
		ctxFetchArt(entry);
		break;
	default:
		break;
	}

	// Home rebuilds its Continue card and pins (pin, unpin, delete and rename all change them)
	if (from_home) {
		GameList_contextMenuClosed();
		if (id != MENU_ID_LAYOUT) // the Layout panel changes no pin: Home keeps its focus
			Home_reset();
	}

	// Actions can swap `top` or its selection (a reload clamps the row, an
	// unpin changes the Home list, Tools pushes a folder): recompute the
	// resume state for whatever is selected now, so the X hint and handler
	// don't act on the previous row. readyResume(NULL) clears it.
	bool has_row = top->entries->count > 0 && top->selected >= 0 && top->selected < top->entries->count;
	readyResume(has_row ? top->entries->items[top->selected] : NULL);
}

// readyResume for the list's selected row, skipped when nothing changed since this list's last probe: the
// render pass asks on every dirty frame, and each async completion (thumbnail, GameInfo, CollCount, HomeArt,
// HomeStats, status bar) dirties one, while the probe stats the card several times (save slot, .m3u,
// preview/box art). Keyed on (Directory serial, selected row, tab generation, entry path) plus
// readyResumeCount(), so a probe by anything else (Search, the switcher, Home, a context action) since
// makes the next call probe again. Home keeps its own per-focus probe (home.c readyFocus).
static void readySelectedResume(Entry* entry) {
	static unsigned last_list, last_gen, last_count;
	static int last_selected = -1;
	static char last_path[MAX_PATH];
	if (!entry)
		return;
	if (last_selected == top->selected && last_list == top->serial && last_gen == MenuTabs_generation() &&
		last_count == readyResumeCount() && strcmp(last_path, entry->path) == 0)
		return;
	readyResume(entry);
	last_list = top->serial;
	last_gen = MenuTabs_generation();
	last_selected = top->selected;
	last_count = readyResumeCount();
	snprintf(last_path, sizeof(last_path), "%s", entry->path);
}

// After the root tab changed: reset what belonged to the old one.
static void tabChanged(GameListResult* result, bool* dirty) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	ScrollText_clear(&list_scroll);
	result->folderbgchanged = true;
	*dirty = true;
	// an empty tab clears the previous tab's resume state
	readyResume(top->entries->count > 0 ? top->entries->items[top->selected] : NULL);
}

// L1/R1 (and LEFT/RIGHT) at the root: step the tab and reset what belonged to the old one.
static void switchTab(int delta, GameListResult* result, bool* dirty) {
	if (MenuTabs_step(delta))
		tabChanged(result, dirty);
}

// Home's edge moves and "Pick a game". The caller (GameList_handleInput) sees the tab generation
// change and requests the background refresh itself.
void GameList_switchTab(int delta, bool* dirty) {
	GameListResult ignored = {0};
	switchTab(delta, &ignored, dirty);
}

void GameList_openTab(MenuTabId id, bool* dirty) {
	if (!MenuTabs_isVisible(id) || stack->count != 1)
		return;
	GameListResult ignored = {0};
	MenuTabs_openRoot(id);
	tabChanged(&ignored, dirty);
}

void GameList_openOrPushTab(MenuTabId id, bool* dirty) {
	if (MenuTabs_isVisible(id)) {
		GameList_openTab(id, dirty);
		return;
	}
	if (stack->count != 1 || !MenuTabs_pushable(id))
		return;
	pushTabOverTab(id, NULL); // as THIS PAGE's item for the hidden tab: B comes back to the tab under it
	bool has_row = top->entries->count > 0 && top->selected >= 0 && top->selected < top->entries->count;
	readyResume(has_row ? top->entries->items[top->selected] : NULL);
	*dirty = true;
}

///////////////////////////////////////
// Context-menu items (the options menu: menu_items_model.c lays out the groups)

// What the options menu needs to know about `entry` (NULL: an empty page) on the current page: its save state, pins,
// the emu pak's markers and the hidden tabs. The capability probes read the entry's own path (a ROM under Roms/), so a
// game in Search, the Games tab, a collection, Recents or on Home answers as in its console's list.
static void optionsMenuInput(Entry* entry, MenuItemsInput* in) {
	memset(in, 0, sizeof(*in));
	in->a_resumes = CFG_getAResumes();
	in->simple = gl_simple_mode;
	in->home_visible = MenuTabs_isVisible(MENU_TAB_HOME);
	// a tab's own page (Home too): THIS PAGE holds Layout, Refresh games and the hidden tabs; a pushed list (a console's
	// games, Search, a collection, a hidden tab's list) has a layout only. A hidden tab's list is pushed only over a
	// tab, never over a list already pushed.
	in->at_root = stack && stack->count == 1;
	in->in_list = !in->at_root;
	if (in->at_root) {
		in->hidden_games = MenuTabs_pushable(MENU_TAB_GAMES);
		in->hidden_consoles = MenuTabs_pushable(MENU_TAB_CONSOLES);
		in->hidden_collections = MenuTabs_pushable(MENU_TAB_COLLECTIONS);
		// Tools must stay reachable: Settings.pak lives inside it, so hiding Tools would otherwise lock the user out
		in->hidden_tools = MenuTabs_pushable(MENU_TAB_TOOLS);
	}
	if (!entry)
		return;
	char game_file[MAX_PATH];
	in->is_game = entry->type == ENTRY_ROM || entryFolderGame(entry, game_file);
	in->is_tool = entry->type == ENTRY_PAK;
	in->is_collection = isCollectionRow(entry);
	in->pinned = strlen(entry->path) >= strlen(SDCARD_PATH) && Shortcuts_exists(entry->path + strlen(SDCARD_PATH));
	// full (MAX_SHORTCUTS, or the tool cap): unpin something first
	in->can_pin = (in->is_game || in->is_tool) && canPinEntry(entry) && Shortcuts_canAdd(entry);
	if (!in->is_game)
		return;
	ResumeState r; // this entry's own probe: the shared `resume` belongs to the list's selected row
	readyResumeInto(entry, &r);
	in->can_resume = r.can_resume;
	in->netplay = entryNetplayCapable(entry);
	in->emu_options = entryEmuOptionsCapable(entry);
	in->launch_options = entryLaunchOptionsCapable(entry);
	// offered (in any style, never on Home) while the game has neither a screenshot nor a box art: the scraper saves the
	// screenshot and box art, plus the 2D box art, wheel and mix when Artwork Manager's settings ask for them
	char af_rom[MAX_PATH], af_out[MAX_PATH], af_tag[MAX_PATH];
	in->fetch_art = !Home_active() && entryArtInfo(entry, af_rom, af_out, af_tag) && !entryHasArt(entry->path);
}

// The options menu's rows for `entry` on the current page into items; returns the count (0: no menu).
static int optionsMenuItems(Entry* entry, ContextMenuItem (*items)[CONTEXTMENU_MAX_ITEMS]) {
	MenuItemsInput in;
	optionsMenuInput(entry, &in);
	MenuItemSpec spec[CONTEXTMENU_MAX_ITEMS];
	int n = MenuItems_build(&in, spec, CONTEXTMENU_MAX_ITEMS);
	int idx = 0;
	for (int i = 0; i < n; i++) {
		if (spec[i].header)
			ContextMenu_addHeaderTo(*items, &idx, spec[i].label);
		else
			ContextMenu_addItem(*items, &idx, spec[i].label, spec[i].id);
	}
	return idx;
}

void GameList_openContextMenuFor(Entry* entry) {
	ContextMenuItem items[CONTEXTMENU_MAX_ITEMS];
	int idx = optionsMenuItems(entry, &items);
	if (idx == 0)
		return;
	GameList_contextMenuClosed();
	if (!entry) { // nothing focused ("Pick a game"): THIS PAGE only, as an empty list's menu
		ContextMenu_open(items, idx);
		return;
	}
	ctx_target = Entry_newNamed(entry->path, entry->type, entry->name);
	if (!ctx_target)
		return; // out of memory: no menu
	if (entry->unique)
		ctx_target->unique = strdup(entry->unique);
	ContextMenu_open(items, idx);
}

// A on the selection: opens it (a folder slides in, a game starts). A game with a save state resumes it while
// Settings > System > A resumes is on (as Home's A), else starts fresh (the save left as it is; X still resumes).
static void openSelected(GameListResult* result, bool* dirty) {
	Entry* entry = top->entries->items[top->selected];
	if (settingsPinAllows(entry)) {
		// snapshot before Entry_open: its directory fall-through can rebuild
		// the stack and free entry (same defect the Y / case-35 sites guard)
		bool was_dir = entry->type == ENTRY_DIR;
		readyResume(entry); // this row's own probe (a plain folder or a tool never can_resume)
		resume.should_resume = CFG_getAResumes() && resume.can_resume;
		Entry_open(entry);
		resume.should_resume = false; // openRom consumed it; nothing launched (a folder opened) must not leave it set
		if (was_dir && !startgame) {
			result->animdir = SLIDE_LEFT;
		}
	}
	*dirty = true;

	if (top->entries->count > 0)
		readyResume(top->entries->items[top->selected]);
}

// L1/R1 at the root, a fresh press: -1 / +1 to step the tab, else 0. Not while the other shoulder is held (both together
// are a combo) or while the press belongs to a setting indicator (PWR_ignoreSettingInput).
static int shoulderTabDelta(IndicatorType show_setting) {
	if (!PAD_justPressed(BTN_L1) && !PAD_justPressed(BTN_R1))
		return 0;
	bool l1 = PAD_justPressed(BTN_L1);
	if (PAD_isPressed(l1 ? BTN_R1 : BTN_L1) || PWR_ignoreSettingInput(l1 ? BTN_L1 : BTN_R1, show_setting))
		return 0;
	return l1 ? -1 : 1;
}

// L1/R1's letter jump in a pushed list, pressed or repeating: -1 / +1, else 0. Not while the other shoulder is held
// (both together are a combo) or while the press belongs to a setting indicator (PWR_ignoreSettingInput).
static int shoulderLetterDelta(IndicatorType show_setting) {
	if (PAD_justRepeated(BTN_L1) && !PAD_isPressed(BTN_R1) && !PWR_ignoreSettingInput(BTN_L1, show_setting))
		return -1;
	if (PAD_justRepeated(BTN_R1) && !PAD_isPressed(BTN_L1) && !PWR_ignoreSettingInput(BTN_R1, show_setting))
		return 1;
	return 0;
}

// L2/R2's letter jump, stepped once a frame at the top of GameList_handleInput (whatever returns early below, as the
// tap trackers): a tap jumps on its release, a hold on the pad's repeat timing, and never once the other trigger
// joins in (L2 + R2 is the screenshot combo; trigger_jump.h).
static TriggerJump trigger_jump;
static int trigger_letter; // this frame's L2/R2 jump: -1 / +1, else 0

// This frame's MENU, SELECT and START taps, read once at the top of GameList_handleInput: a tap tracker sees the press
// only on its justPressed frame, so one skipped by a view that returns early (Home, Grid, a row) would lose the tap.
static bool tap_menu, tap_select, tap_start;

// B: close the list (back to its parent, or the root tab in its layout). The page slides right unless a Backdrop
// game list is involved (nextui.c drops the slide: its picture fades from and to black instead).
static void leaveList(GameListResult* result, bool* dirty) {
	closeDirectory();
	result->animdir = SLIDE_RIGHT;
	*dirty = true;
	if (top->entries->count > 0)
		readyResume(top->entries->items[top->selected]);
}

// SELECT + LEFT / RIGHT: the page's layout one step back or
// on, wrapping, with its name in a short notice (LayoutPanel_stepLayout: Home's layouts on Home, the game lists' on
// the Games tab and every game list, Consoles / Collections / Tools their own). While SELECT is held LEFT / RIGHT are
// the combo's alone: a key pressed into it stays the combo's, its repeats swallowed, until it is let go, so it moves no
// selection and switches no tab. The SELECT is then no tap (PAD_tappedSelect), so it opens no Game Switcher. Not in
// Simple mode, whose options menu offers no Layout either. True when it took this frame.
static int combo_keys; // BTN_LEFT / BTN_RIGHT pressed into a SELECT hold and not let go since

static bool selectLayoutCombo(bool* dirty) {
	combo_keys &= PAD_isPressed(BTN_LEFT | BTN_RIGHT); // a key let go is the page's again
	if (gl_simple_mode)
		return false;
	int dir = PAD_justPressed(BTN_LEFT) ? -1 : PAD_justPressed(BTN_RIGHT) ? 1
																		  : 0;
	if (dir && PAD_isPressed(BTN_SELECT)) {
		combo_keys |= dir < 0 ? BTN_LEFT : BTN_RIGHT;
		LayoutPanel_stepLayout(layoutPanelPage(), dir);
		*dirty = true;
		return true;
	}
	return ((combo_keys & BTN_LEFT) && PAD_justRepeated(BTN_LEFT)) ||
		   ((combo_keys & BTN_RIGHT) && PAD_justRepeated(BTN_RIGHT));
}

GameListResult GameList_handleInput(unsigned long now, int currentScreen,
									IndicatorType show_setting, bool* dirty) {
	GameListResult result = {
		.screen = currentScreen,
		.animdir = ANIM_NONE,
		.folderbgchanged = false,
	};

	// every frame, whatever returns early below (each tracker ticked once: a tap is spent here, not misread later)
	tap_menu = PAD_tappedMenu(now);
	tap_select = PAD_tappedSelect(now);
	tap_start = PAD_tappedStart(now);
	// pressed, or pressed since the last poll: a press and release inside one (idle, 100 ms) frame still counts as a
	// hold this step, its tap jumping on the next
	trigger_letter =
		TriggerJump_step(&trigger_jump, PAD_isPressed(BTN_L2) || PAD_justPressed(BTN_L2),
						 PAD_isPressed(BTN_R2) || PAD_justPressed(BTN_R2), now, PAD_REPEAT_DELAY, PAD_REPEAT_INTERVAL);
	artFetchPoll(now, dirty); // a cancelled fetch's art may have landed since

	// the Layout panel takes every key while it is open (the tap trackers ticked above, so a tap it took is spent)
	if (LayoutPanel_isOpen()) {
		PAD_longPressedMenu(now);
		LayoutPanel_handleInput(dirty);
		return result;
	}

	// B's fade out of a Backdrop game list (RowView_beginExit) takes no input while it runs. When its time is up the
	// list closes; a key pressed during it closes the list at once and is then handled below, on the screen B
	// returned to (the tab in its layout, or the parent list): pressed once, handled once.
	if (RowView_exiting()) {
		if (!RowView_exitStep(PAD_anyJustPressed())) {
			// the tap trackers ticked above; the long-press one keeps seeing the edges too (as nextui.c does under the
			// context menu): a MENU held into the fade and released during it is spent here, not misread later
			PAD_longPressedMenu(now);
			return result;
		}
		leaveList(&result, dirty);
	}

	// SELECT + LEFT / RIGHT before any view takes the D-pad (Home, Grid, Carousel / Backdrop, Minimal, the List)
	if (selectLayoutCombo(dirty))
		return result;

	// Home owns the D-pad, A, X and MENU (Y is its netplay launch, below); SELECT, START, the F keys and L1/R1 fall
	// through to the root's handlers below, and the list's own row actions (X, Y, A, the row moves) stay off.
	bool home = Home_active();
	if (home) {
		unsigned gen = MenuTabs_generation();
		if (Home_handleInput(now, dirty)) {
			if (MenuTabs_generation() != gen)
				result.folderbgchanged = true; // an edge move or "Pick a game" opened another tab
			else if (stack->count > 1 && !startgame)
				result.animdir = SLIDE_LEFT; // a pinned plain folder opened (as the list's A does)
			return result;
		}
		// Y on a pinned game or the Continue card launches it with netplay, as the list's Y does
		if (PAD_justReleased(BTN_Y) && !PAD_isPressed(BTN_L2) && !PAD_isPressed(BTN_R2)) {
			ctxNetplay(Home_focusedEntry(), true);
			*dirty = true;
			return result;
		}
	}

	// Grid owns the D-pad only; every other button falls through to the list's own handlers below
	if (!home && GridView_active()) {
		bool switched = false;
		int was = top->selected;
		if (GridView_handleInput(now, dirty, &switched)) {
			if (switched)
				result.folderbgchanged = true; // switchTab already reset the resume state for the new tab
			else if (top->selected != was && top->entries->count > 0)
				readySelectedResume(top->entries->items[top->selected]);
			return result;
		}
	}

	// Carousel and Backdrop own the D-pad the same way (UP/DOWN swallowed: the row has no rows)
	if (!home && RowView_active()) {
		unsigned gen = MenuTabs_generation();
		int was = top->selected;
		if (RowView_handleInput(now, dirty)) {
			if (MenuTabs_generation() != gen)
				result.folderbgchanged = true; // switchTab already reset the resume state for the new tab
			else if (top->selected != was && top->entries->count > 0)
				readySelectedResume(top->entries->items[top->selected]);
			return result;
		}
	}

	// Minimal owns UP/DOWN and A (its open band first); LEFT/RIGHT and the shoulders fall through, as the List's
	if (!home && MinView_active()) {
		int was = top->selected;
		MinViewInput r = MinView_handleInput(now, dirty);
		if (r == MINVIEW_OPEN && top->entries->count > 0) {
			int depth = stack->count;
			openSelected(&result, dirty);
			// a folder opened into another Minimal list: its name flies into the title instead of the slide
			if (MinView_afterOpen(!startgame && stack->count > depth))
				result.animdir = ANIM_NONE;
			return result;
		}
		if (r == MINVIEW_HANDLED) {
			if (top->selected != was && top->entries->count > 0)
				readySelectedResume(top->entries->items[top->selected]);
			return result;
		}
	}

	int selected = top->selected;
	int total = home ? 0 : top->entries->count;
	int row_count = GameList_rowCount();

	if (!home && tap_menu && !ContextMenu_isOpen()) {
		// the options menu for the selected row (none on an empty page: the page's own rows)
		Entry* entry = (total > 0) ? top->entries->items[selected] : NULL;
		ContextMenuItem items[CONTEXTMENU_MAX_ITEMS];
		int idx = optionsMenuItems(entry, &items);

		if (idx > 0) {
			GameList_contextMenuClosed(); // a list menu never acts on a stale Home target
			ContextMenu_open(items, idx);
			*dirty = true;
		}

		return result;
	} else if (tap_select) {
		result.screen = SCREEN_GAMESWITCHER;
		GameSwitcher_resetSelection();
		result.animdir = SLIDE_UP;
		*dirty = true;
		GFX_clearLayers(LAYER_SCROLLTEXT);
		ScrollText_clear(&list_scroll);
		return result;
	} else if (HAS_FN_KEYS && !gl_simple_mode &&
			   (PAD_justPressed(BTN_FN1) || PAD_justPressed(BTN_FN2))) {
		// F1/F2 tool shortcuts (Brick family): launch the assigned tool pak
		// from anywhere in normal browsing. Unassigned key or a tool that got
		// uninstalled since it was assigned = no-op.
		const char* rel = PAD_justPressed(BTN_FN1) ? CFG_getFn1Tool() : CFG_getFn2Tool();
		if (rel[0]) {
			char pak_path[MAX_PATH];
			char launch_path[MAX_PATH];
			snprintf(pak_path, sizeof(pak_path), "%s%s", SDCARD_PATH, rel);
			snprintf(launch_path, sizeof(launch_path), "%s/launch.sh", pak_path);
			if (exists(launch_path)) {
				startgame = true;
				openPakInPlace(pak_path);
			}
		}
		return result;
	} else if (stack->count == 1 && (PAD_justPressed(BTN_LEFT) || PAD_justPressed(BTN_RIGHT))) {
		// Root, List style: LEFT/RIGHT switch tabs like L1/R1 (fresh press only, so holding doesn't cycle)
		switchTab(PAD_justPressed(BTN_LEFT) ? -1 : 1, &result, dirty);
		return result;
	} else if (total > 0) {
		// one row; a held key stops at the edge, a fresh press wraps
		if (PAD_justRepeated(BTN_UP))
			ListWindow_step(total, row_count, -1, PAD_justPressed(BTN_UP), &selected, &top->start, &top->end);
		else if (PAD_justRepeated(BTN_DOWN))
			ListWindow_step(total, row_count, 1, PAD_justPressed(BTN_DOWN), &selected, &top->start, &top->end);
		// page jump in game lists only (the root's LEFT/RIGHT switch tabs above; a held one does nothing)
		if (stack->count > 1 && PAD_justRepeated(BTN_LEFT))
			ListWindow_page(total, row_count, -1, &selected, &top->start, &top->end);
		else if (stack->count > 1 && PAD_justRepeated(BTN_RIGHT))
			ListWindow_page(total, row_count, 1, &selected, &top->start, &top->end);
	}

	// L1/R1 at the root switch tabs (no repeat); in lists they jump by letter
	int shoulder = stack->count == 1 ? shoulderTabDelta(show_setting) : 0;
	if (shoulder) {
		switchTab(shoulder, &result, dirty);
		return result;
	}

	// L2/R2 jump by letter in every list, the main menu's roots too; L1/R1 as well in a pushed list
	int letter = trigger_letter;
	if (!letter && stack->count > 1)
		letter = shoulderLetterDelta(show_setting);
	if (letter && total > 0) {
		// the previous or next letter's first row (a list built without groups, a collection's games in file order or
		// Recents, has none: no jump)
		int i = ((Entry*)top->entries->items[selected])->alpha + letter;
		if (i >= 0 && i < top->alphas.count) {
			selected = top->alphas.items[i];
			if (total > row_count)
				ListWindow_selectAtTop(total, row_count, selected, &top->start, &top->end);
		}
	}

	if (selected != top->selected) {
		top->selected = selected;
		*dirty = true;
	}

	Entry* entry = total > 0 ? top->entries->items[top->selected] : NULL;

	if (*dirty && total > 0)
		readySelectedResume(entry); // once per selection change, not once per dirty frame

	if (total > 0 && resume.can_resume && PAD_justReleased(BTN_RESUME) &&
		!PAD_isPressed(BTN_L2) && !PAD_isPressed(BTN_R2)) {
		resume.should_resume = true;
		Entry_open(entry);
		*dirty = true;
	}
	// Y launches netplay-capable ROMs with netplay (works at root for
	// pinned games too: START opens search at root)
	else if (total > 0 && PAD_justReleased(BTN_Y) && !PAD_isPressed(BTN_L2) &&
			 !PAD_isPressed(BTN_R2) && entryNetplayCapable(entry)) {
		putFile(NETPLAY_LAUNCH_PATH, "1\n");
		Entry_open(entry);
		// disarm if no launch was queued, whatever the entry type (see ctxNetplay)
		if (!quit)
			unlink(NETPLAY_LAUNCH_PATH);
		*dirty = true;
	}
	// START to search at root (pin/unpin lives in the context menu): the results slide in as a game list.
	// Use a tap, not a raw release: holding START + volume is the color-temp
	// combo (BTN_MOD_COLORTEMP), and that release must not open search.
	else if (stack->count == 1 && tap_start) {
		if (Search_open()) {
			result.animdir = SLIDE_LEFT;
			result.folderbgchanged = true;
			GFX_clearLayers(LAYER_SCROLLTEXT);
			ScrollText_clear(&list_scroll);
			if (top->entries->count > 0)
				readyResume(top->entries->items[top->selected]);
		}
		*dirty = true;
		return result;
	}
	// START in the results closes them again, as B (#112)
	else if (tap_start && GameList_isSearch()) {
		leaveList(&result, dirty);
		return result;
	} else if (total > 0 && PAD_justPressed(BTN_A)) {
		openSelected(&result, dirty);
	} else if (PAD_justPressed(BTN_B) && stack->count > 1) {
		*dirty = true;
		if (MinView_active() && !GameList_isSearch()) { // back into a Minimal list: the title drops into its row
			// instead of the slide (Search's title has no row to drop into)
			MinView_beforeBack();
			leaveList(&result, dirty);
			if (MinView_afterBack())
				result.animdir = ANIM_NONE;
		} else if (!RowView_beginExit()) // a Backdrop list with a picture closes when its fade-out ends
			leaveList(&result, dirty);
	}

	return result;
}

bool GameList_selectedIsGame(const Entry* entry) {
	static char last_path[MAX_PATH];
	static unsigned last_list; // the Directory serial
	static unsigned last_gen;
	static bool last_is_game;
	if (!entry)
		return false;
	if (entry->type == ENTRY_ROM)
		return true;
	// keyed on the Directory serial (a new Directory can land at a freed one's address)
	if (top->serial != last_list || MenuTabs_generation() != last_gen ||
		strcmp(last_path, entry->path) != 0) {
		char game_file[MAX_PATH];
		last_list = top->serial;
		last_gen = MenuTabs_generation();
		snprintf(last_path, sizeof(last_path), "%s", entry->path);
		last_is_game = entryFolderGame(entry, game_file);
	}
	return last_is_game;
}

// The main menu (the root: a tab's own list) or a game list (anything pushed over it). Before the stack exists
// (boot), the first list built is a root.
static bool atRoot(void) {
	return !stack || stack->count <= 1;
}

// The Game Switcher's List keeps its own rows' fade (scroll_fade.h) in place of scroll arrows: the rows fade out over
// half a row (a row's LIST_FADE_DIV-th) at an edge with more rows past it, eased in (strong). The selection stays
// LIST_FADE_MARGIN rows clear of such an edge (ListWindow_keepMargin), so it never fades, nor its marquee.
#define LIST_FADE_DIV 2
#define LIST_FADE_MARGIN 1

// The frame's List body (list_body.h) for every List but the Game Switcher's: rows at one pitch from the top row's
// foot down to the bottom row's top. The bottom row counts while it shows (Layouts > Button hints; home_row: Home's
// own, its pinned tools keeping it with the hints hidden); without it, the body ends 12 dp over the screen's bottom.
// These Lists carry no game info line: the pill names the selection.
static ListBody frameBody(bool home_row) {
	int screen_h = screen ? screen->h : FIXED_HEIGHT;
	bool top_row = MenuTabs_topRowKept();
	bool bottom_row = home_row ? bottomRowShown() : MenuTabs_bottomBar();
	ListBody b;
	ListBody_compute(screen_h, FIXED_SCALE * 30.0f / 42.0f, top_row ? BAR_HEIGHT : 0, bottom_row ? BAR_HEIGHT : 0, &b);
	return b;
}

// The Game Switcher's List rows and band (infoband_layout.c, host-tested): a fixed 26 dp band (18 dp line, 4 dp each
// side) with its bottom min(12 dp, the bar's ink top) inside the hint bar, and whole px rows (InfoBand_listFit at the
// PILL_SIZE pitch) filling the slot from under its header down to the band's top. The band paints no fade of its own,
// only its text: the bar's scrim is under it.
static InfoBandLayout switcherLayout(void) {
	int screen_h = screen ? screen->h : FIXED_HEIGHT;
	// no bottom bar and the page's INFO all hidden: nothing ever sits in its row, so the List runs to the bottom edge
	bool no_bar = !MenuTabs_bottomBar() && !listInfoShown();
	int bar_h = no_bar ? 0 : BAR_HEIGHT;
	// the bar's ink top: the padding over its BUTTON_SIZE slot, and the hint discs centred in it (host-tested)
	int overlap =
		no_bar ? 0 : InfoBand_overlap(NX_DP(12), InfoBand_hintInkTop(bar_h, SCALE1(BUTTON_SIZE), NX_DP(HINT_DISC_DP)));
	InfoBandLayout l =
		InfoBand_fixedLayout(screen_h, bar_h, BAR_HEIGHT, SCALE1(PILL_SIZE), NX_DP(18), NX_DP(4), overlap);
	l.fill_bottom = l.band_top;
	return l;
}

// The Game Switcher's List as a body: its rows down to the band's top, the pill at its PILL_SIZE (the pill art's
// height: its end caps can't stretch) unless the row is shorter, its fade half a row.
static ListBody switcherBody(void) {
	InfoBandLayout l = switcherLayout();
	ListBody b;
	b.top = l.list_top;
	b.bottom = l.band_top;
	b.view = b.bottom - b.top;
	b.pitch = l.row_h;
	b.pill_h = l.row_h < SCALE1(PILL_SIZE) * 19 / 20 ? l.row_h : SCALE1(PILL_SIZE);
	b.rows = l.rows;
	b.fade = l.row_h / LIST_FADE_DIV;
	return b;
}

static ListBody shownBody(void) {
	return GameSwitcher_isList() ? switcherBody() : frameBody(Home_isList());
}

// The rows' text: the frame's List names at their per-device size, the Game Switcher's at the UI scale's.
static TTF_Font* listFont(void) {
	if (GameSwitcher_isList())
		return font.large;
	TTF_Font* f = UIFont_getPx((int)TextPx_for(TEXT_LIST_NAME, UIScale_deviceIndex(UI_DEVICE_NAME)), false);
	return f ? f : font.large;
}

// The List shown: the Game Switcher's (Layouts > Game Switcher layout: List, as a game list's), Home's (Layouts > Home
// layout: List) or the top Directory's.
static Directory* shownList(void) {
	Directory* sw = GameSwitcher_listDir();
	if (sw)
		return sw;
	Directory* home = Home_listDir();
	return home ? home : top;
}

// Only the Game Switcher's List shows a game's info line (its own INFO toggles); every other List names the
// selection with its pill alone.
static bool listInfoShown(void) {
	return GameSwitcher_isList() && GameInfo_pageShows(INFO_PAGE_SWITCHER);
}

int GameList_bodyRows(void) {
	return frameBody(false).rows;
}

int GameList_homeRows(void) {
	return frameBody(true).rows;
}

int GameList_switcherRows(void) {
	return switcherBody().rows;
}

// The launcher's List rows (the main menu's, the game lists' and the Game Switcher's): the shared list's text start
// (UI_listTextX: the side margin, the pill's edge its padding outside it).
int GameList_textX(void) {
	return UI_listTextX();
}

TTF_Font* GameList_titleFont(void) {
	return font.hint;
}

void GameList_titleText(const char* in, char* out, size_t size) {
	if (!size)
		return;
	size_t o = 0;
	for (size_t i = 0; in && in[i];) {
		unsigned char b = (unsigned char)in[i];
		if (b < 0x80) {
			if (o + 1 >= size)
				break;
			out[o++] = (b >= 'a' && b <= 'z') ? (char)(b - 32) : (char)b;
			i++;
			continue;
		}
		size_t len = (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3
										  : (b & 0xF8) == 0xF0	 ? 4
																 : 1;
		for (size_t k = 1; k < len; k++) {
			if (((unsigned char)in[i + k] & 0xC0) != 0x80) {
				len = k;
				break;
			}
		}
		if (o + len >= size)
			break; // stop on a whole UTF-8 code-point boundary
		if (len == 2 && b == 0xC3) {
			unsigned char b2 = (unsigned char)in[i + 1];
			if ((b2 >= 0xA0 && b2 <= 0xB6) || (b2 >= 0xB8 && b2 <= 0xBE))
				b2 -= 0x20; // Latin-1 lowercase (U+00E0..U+00F6, U+00F8..U+00FE)
			out[o++] = (char)b;
			out[o++] = (char)b2;
		} else {
			for (size_t k = 0; k < len; k++)
				out[o++] = in[i + k];
		}
		i += len;
	}
	out[o] = '\0';
}

bool GameList_listShown(void) {
	return !(Home_active() && !Home_isList()) && !GridView_active() && !RowView_active() &&
		   !MinView_active() && !GameSwitcher_isList();
}

int GameList_rowCount(void) {
	return shownBody().rows;
}

bool GameList_isSearch(void) {
	return top && exactMatch(top->path, FAUX_SEARCH_PATH);
}

const char* GameList_emptyText(void) {
	return GameList_isSearch() ? "No results" : "Empty folder";
}

int GameList_lookTab(void) {
	if (!stack || !top)
		return -1;
	int tab = -1;
	if (stack->count == 1)
		tab = MenuTabs_current();
	else if (stack->count == 2) // a hidden tab's list pushed over a tab
		for (int id = MENU_TAB_HOME + 1; id < MENU_TAB_COUNT && tab < 0; id++)
			if (exactMatch(top->path, (char*)MenuTabs_path((MenuTabId)id)))
				tab = id;
	return tab >= 0 && MenuTabs_listsGames((MenuTabId)tab) ? -1 : tab; // the Games tab looks as a game list
}

bool GameList_gamesRoot(void) {
	return stack && stack->count == 1 && MenuTabs_listsGames(MenuTabs_current());
}

bool GameList_allGamesList(void) {
	if (GameList_gamesRoot())
		return true;
	return stack && top && stack->count == 2 && exactMatch(top->path, (char*)MenuTabs_path(MENU_TAB_GAMES));
}

const char* GameList_entryName(Entry* e, char* buf, size_t size) {
	char* name = e->name;
	char* unique = e->unique;
	trimSortingMeta(&name);
	if (unique)
		trimSortingMeta(&unique);
	GameRowsKind kind = GameList_allGamesList() ? GAME_ROWS_GAMES : GAME_ROWS_OTHER;
	return Content_listRowName(kind, name, unique, NULL, buf, size, NULL, 0);
}

// The style category the current screen takes (MENU_CAT_*, MENU_TAB_CAT_HOME or MENU_TAB_CAT_GAME_LISTS).
static int lookCategory(void) {
	int tab = GameList_lookTab();
	return tab >= 0 ? MenuTabs_styleCategory((MenuTabId)tab) : MENU_TAB_CAT_GAME_LISTS;
}

int GameList_currentOrientation(void) {
	int cat = lookCategory();
	if (cat == MENU_TAB_CAT_HOME)
		return MENU_ORIENT_HORIZONTAL; // Home draws itself
	if (cat == MENU_TAB_CAT_GAME_LISTS)
		return CFG_getGameListOrientEffective();
	return CFG_getMenuOrientEffective(cat);
}

int GameList_currentStyle(void) {
	if (GameSwitcher_isList())
		return MENU_STYLE_LIST; // the Game Switcher's List over whatever the tab or game list draws
	int cat = lookCategory();
	if (cat == MENU_TAB_CAT_HOME)
		return MENU_STYLE_LIST; // Home draws itself
	// a main-menu tab's List, Grid or Carousel (a stored Backdrop reads as Carousel), or the game lists' layout as it
	// draws: their Carousel with a cut-out art is the box row (Backdrop)
	int style = cat == MENU_TAB_CAT_GAME_LISTS ? MenuStyle_drawnGameList(CFG_getGameListStyle(), CFG_getCarouselArt())
											   : CFG_getMenuStyle(cat);
	switch (style) {
	case MENU_STYLE_GRID:
	case MENU_STYLE_CAROUSEL:
	case MENU_STYLE_BACKDROP:
	case MENU_STYLE_MINIMAL:
		return style;
	default:
		return MENU_STYLE_LIST;
	}
}

// What the info band last put on LAYER_OVERLAY (the band's block), and the layer's serial right after: while neither
// changed, the layer still holds it and nothing is redrawn (a redraw is a texture made and uploaded, a few ms a
// frame). nextui.c leaves the layer to this while a List frame keeps it (GameList_keepsOverlay); anyone else's draw or
// clear changes the serial, and the next frame redraws.
static struct {
	bool valid;
	unsigned serial, band_gen;
	int band_top;
} overlay;

// The Game Switcher's selected game's play time and achievements show in the hint bar's row: Layouts > Button hints
// hidden, its INFO shown, a game with a shown part to show (renderInfoBand draws the line). The bar's scrim goes under
// it only then.
static bool infoLineInBar(void) {
	if (bottomRowShown() || !listInfoShown())
		return false;
	Directory* list = shownList();
	if (!list || list->entries->count <= 0 || list->selected < 0 || list->selected >= list->entries->count)
		return false;
	Entry* entry = list->entries->items[list->selected];
	if (!GameList_selectedIsGame(entry))
		return false;
	GameInfo info;
	return GameInfo_get(entry->path, &info) && GameInfo_forPage(INFO_PAGE_SWITCHER, &info);
}

static void renderInfoBand(void) {
	// Only the Game Switcher's List uses the info band overlay; framed Lists have no info line.
	if (ContextMenu_isOpen() || !GameSwitcher_isList()) {
		overlay.valid = false;
		return;
	}
	Directory* list = shownList();
	int total = list->entries->count;
	InfoBandLayout layout = switcherLayout();
	layout.text_x = GameList_textX(); // the info line's left limit: in line with the rows' text
	// On LAYER_OVERLAY, above the thumbnail layer (which would otherwise cover it on 4:3 screens), kept there while
	// unchanged (overlay above). The band stays reserved even with no text so rows never shift.
	Entry* entry = total > 0 ? list->entries->items[list->selected] : NULL;
	unsigned gen;
	// Play time and achievements show only while button hints are hidden, each part following its INFO toggle.
	if (entry && GameList_selectedIsGame(entry)) {
		GameInfo info;
		InfoSeg segs[GAMEINFO_MAX_SEGS];
		int n = 0;
		InfoPage page = INFO_PAGE_SWITCHER;
		if (!bottomRowShown() && GameInfo_pageShows(page) && GameInfo_get(entry->path, &info) &&
			GameInfo_forPage(page, &info))
			n = GameInfo_segmentsOf(&info, segs);
		// the hint bar's row is empty (only its scrim): the info line moves down into it, centred
		if (n > 0) {
			int bar_top = UI_buttonHintBarTop(screen->h);
			layout.info_top = bar_top + (screen->h - bar_top - layout.text_h) / 2;
		}
		gen = InfoBand_prepare(&layout, segs, n);
	} else {
		gen = InfoBand_prepare(&layout, NULL, 0);
	}

	if (overlay.valid && overlay.serial == PLAT_layerSerial(LAYER_OVERLAY) && overlay.band_gen == gen &&
		overlay.band_top == layout.band_top)
		return; // still on the layer as drawn
	GFX_clearLayers(LAYER_OVERLAY);
	InfoBand_draw(LAYER_OVERLAY);
	overlay.valid = true;
	overlay.serial = PLAT_layerSerial(LAYER_OVERLAY);
	overlay.band_gen = gen;
	overlay.band_top = layout.band_top;
}

bool GameList_listBodyClear(SDL_Rect* row) {
	if (row)
		*row = list_body_row;
	return list_body_clear;
}

bool GameList_keepsOverlay(void) {
	return !ContextMenu_isOpen() && !LayoutPanel_isOpen() && GameSwitcher_isList();
}

// nextui.c's re-add after a slide, outside GameList_render.
void GameList_renderInfoLayer(void) {
	renderInfoBand();
}

// Button hints hidden, on the Game Switcher's List: the hint bar's 90% scrim alone, no hints (a game's info line sits
// in it)
static void renderHintScrim(SDL_Surface* screen) {
	static SDL_Surface* scrim = NULL;
	SDL_Surface* s = UI_getScrimAlpha(&scrim, screen->w, BAR_HEIGHT, UI_MENU_BAR_ALPHA);
	if (s) // black at one alpha: the row darkening, not SDL's per-pixel blend (~2 ms a frame on the Brick)
		UI_blitFade(s, NULL, screen, 0, UI_buttonHintBarTop(screen->h));
}

// The hint bar of a List or Grid screen (main-menu tabs and game lists): one copy of the pairs, the four-pair cap
// and the START drop rule.
static void renderHints(SDL_Surface* screen, IndicatorType show_setting) {
	// Button hints hidden (Layouts > Button hints): no bar at all, a volume or brightness change included
	if (!CFG_getButtonHints())
		return;
	int total = top->entries->count;
	Entry* entry = total > 0 ? top->entries->items[top->selected] : NULL;
	char* right_pairs[16] = {NULL};
	int p = 0;

	// main menu tabs: the Game Switcher first
	if (stack->count == 1 && CFG_getShowRecentHint()) {
		right_pairs[p++] = "SELECT";
		right_pairs[p++] = "RECENT";
	}

	// search hint at root (hint only — START still opens search when the
	// "Show search hint" Appearance setting hides it)
	if (CFG_getShowSearchHint() && !(show_setting && !GetHDMI()) && !GetHDMI() &&
		stack->count == 1 && total > 0) {
		right_pairs[p++] = "START";
		right_pairs[p++] = "SEARCH";
	}

	// navigation actions
	if (total == 0) {
		if (stack->count > 1) {
			right_pairs[p++] = "B";
			right_pairs[p++] = "BACK";
		}
	} else {
		bool netplay_hint = CFG_getShowNetplayHint() && entryNetplayCapable(entry); // Y still starts netplay when hidden
		if (stack->count > 1) {
			right_pairs[p++] = "B";
			right_pairs[p++] = "BACK";
		}
		if (netplay_hint) {
			right_pairs[p++] = "Y";
			right_pairs[p++] = "NETPLAY";
		}
		if (resume.can_resume) {
			right_pairs[p++] = "X";
			right_pairs[p++] = "RESUME";
		}
		if (isCollectionRow(entry)) { // Rename and Delete
			right_pairs[p++] = "MENU";
			right_pairs[p++] = "OPTIONS";
		}
		right_pairs[p++] = "A";
		right_pairs[p++] = "OPEN";
	}

	// past four (or the screen's width) the bar drops the least needed itself, B BACK first (UI_hintDropRank); over a
	// List its first hint starts in line with the rows' text, over the Grid, Carousel and Minimal on the side margin
	// (a Carousel's ground over its Backdrop picture lighter, so the picture shows through)
	if (right_pairs[0])
		UI_renderButtonHintBarAt(screen, right_pairs, RowView_active() ? CarPicture_rowAlpha() : UI_MENU_BAR_ALPHA,
								 GameList_listShown() ? GameList_textX() : NX_DP(NX_MENU_GUTTER_DP));
}

// No background at all (no bg.png or folder background): drops whatever is loaded, and forgets the resolve so a
// screen with a background reloads it when it comes back.
static void clearBackground(void) {
	folderBgPath[0] = '\0';
	bgLastType = -1;
	bgResolveValid = false;
	onBackgroundLoaded(NULL); // a no-op while nothing is loaded
}

// A Grid, Carousel or Backdrop screen draws on plain black (or the Backdrop picture, on `screen`): no bg.png,
// folder background or game art. The Consoles tab's Carousel with Layouts > Consoles background: Background keeps
// the List's background instead (the selected console's .media/bg.png, else the global bg.png), seen through the
// row's body.
static void clearArtForGrid(SDL_Surface* screen, int lastScreen) {
	if (RowView_consoleBackground()) {
		int n = top->entries->count;
		Entry* entry = top->selected >= 0 && top->selected < n ? top->entries->items[top->selected] : NULL;
		bool names = true;
		resolveAndLoadBackground(NULL, NULL, tabBackground(MENU_TAB_CONSOLES, entry), &names);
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

// A console's logo dimmed on the right behind the rows, centred on them (band_y, band_h): a GPU sprite under the
// screen, decoded on the art loader's thread. True while it is still decoding.
static bool listLogoSprite(SDL_Surface* screen, const char* file, int band_y, int band_h) {
	bool pending = false;
	SDL_Surface* logo = MenuArt_peek(file, screen->w * 40 / 100, band_h * 60 / 100, &pending);
	SDL_Texture* lt = logo ? PLAT_textureForSurface(logo) : NULL;
	if (lt) // white at 16%: the PNG's off-white (0xE0) at 18.4%
		PLAT_spriteAddUnder(lt, NULL,
							&(SDL_Rect){screen->w - SCALE1(23) - logo->w, band_y + (band_h - logo->h) / 2, logo->w,
										logo->h},
							47, NULL);
	return pending;
}

// A List art that shows a picture in a box on the right (Mix, 3D box art, 2D box art, Wheel), not behind the rows
static bool listArtBoxed(int art) {
	return art != GAME_LIST_ART_SCREENSHOT && art != GAME_LIST_ART_NONE;
}

// The list holds games (a ROM, or a folder game), so a boxed List art can show: not a folder of plain subfolders or
// an .m3u's discs. Kept per list (its serial): a folder game's check stats the disk, and the List redraws every frame.
static bool listHoldsGames(const Directory* list) {
	static unsigned last_serial;
	static bool last_games;
	if (list->serial == last_serial)
		return last_games;
	bool games = false;
	if (!(list->path && suffixMatch(".m3u", list->path))) {
		for (int i = 0; i < list->entries->count && !games; i++) {
			Entry* e = list->entries->items[i];
			games = e->type == ENTRY_ROM || (e->type == ENTRY_DIR && GameList_entryIsFolderGame(e));
		}
	}
	last_serial = list->serial;
	last_games = games;
	return games;
}

// ROM_findListArt for the selected game of `list` (2-6 stats), remembered while the row, the list (its serial and the
// tab generation), the List art setting and list_art_epoch stay: the List redraws every frame of a glide or marquee.
static bool listArtFor(Directory* list, Entry* entry, char* out, size_t size) {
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

// The tag the ROM index gave the ROM's Roms folder (content.c indexRomDir): its emulator tag, else the folder's name.
static void indexFolderTag(const char* path, char* out, size_t size) {
	char emu[MAX_PATH];
	getEmuName(path, emu);
	char* tag = emu;
	trimSortingMeta(&tag);
	snprintf(out, size, "%s", tag);
}

// A List row's name and its console tag (Content_listRowName): the Games tab's and Search's rows are the ROM index's.
static const char* listRowName(const Directory* list, const Entry* entry, char* name, char* unique, char* buf,
							   size_t size, char* tag, size_t tag_size) {
	GameRowsKind kind = GAME_ROWS_OTHER;
	if (list && list->path && exactMatch(list->path, FAUX_GAMES_PATH))
		kind = GAME_ROWS_GAMES;
	else if (list && list->path && exactMatch(list->path, FAUX_SEARCH_PATH))
		kind = GAME_ROWS_SEARCH;
	char folder_tag[MAX_PATH] = "";
	if (kind == GAME_ROWS_SEARCH && !unique)
		indexFolderTag(entry->path, folder_tag, sizeof(folder_tag));
	return Content_listRowName(kind, name, unique, folder_tag, buf, size, tag, tag_size);
}

// Search's console tag: the name's secondary text, a step (0.8) smaller, two of the name's spaces after it; unlit in the
// hint grey, lit the on-accent ink at 55%.
static TTF_Font* searchTagFont(void) {
	float name_px = TextPx_for(TEXT_LIST_NAME, UIScale_deviceIndex(UI_DEVICE_NAME));
	return UIFont_getPx((int)(name_px * 0.8f + 0.5f), false);
}

static int searchTagGap(TTF_Font* name_font) {
	int w = 0;
	TTF_SizeUTF8(name_font, "  ", &w, NULL);
	return w;
}

// The room the tag takes after the name (its gap and its word), 0 with none.
static int searchTagWidth(TTF_Font* name_font, const char* tag) {
	TTF_Font* f = tag && tag[0] ? searchTagFont() : NULL;
	int w = 0;
	if (!f || TTF_SizeUTF8(f, tag, &w, NULL) != 0)
		return 0;
	return searchTagGap(name_font) + w;
}

// The tag after the name ending at x, on the name's baseline; a sprite when the rows are, else into dst (its clip the
// rows' body).
static void drawSearchTag(SDL_Surface* dst, const char* tag, TTF_Font* name_font, int x, int text_y, bool lit,
						  bool sprite, const SDL_Rect* clip) {
	TTF_Font* f = searchTagFont();
	SDL_Surface* s = f ? GFX_getCachedText(f, tag, lit ? UI_onAccent() : COLOR_GRAY) : NULL;
	if (!s)
		return;
	Uint8 alpha = lit ? 140 : 255;
	SDL_Rect r = {x + searchTagGap(name_font), text_y + TTF_FontAscent(name_font) - TTF_FontAscent(f), s->w, s->h};
	SDL_Texture* tex = sprite ? PLAT_textureForSurface(s) : NULL;
	if (tex) {
		PLAT_spriteAdd(tex, NULL, &r, alpha, clip);
		return;
	}
	SDL_SetSurfaceAlphaMod(s, alpha); // the cached surface is shared: put back
	SDL_BlitSurface(s, NULL, dst, &r);
	SDL_SetSurfaceAlphaMod(s, 255);
}

// Each fade is 90% black at the edge, over whatever the body drew (rows, names, the List's picture); with the bottom
// row dropped, the 90% ground lies under the body's end, in the hint bar's rows, and the body itself stays clear.
void GameList_bodyFades(SDL_Surface* screen, int top, int bottom, int fade, bool above, bool below, bool sprites) {
	for (int edge = 0; edge < 2; edge++) {
		bool top_edge = edge == 0;
		if (!(top_edge ? above : below))
			continue;
		// When the top row is dropped (top < BAR_HEIGHT), keep the top fade clear of the status icons on the right.
		int fade_w = (top_edge && top < BAR_HEIGHT) ? MenuTabs_topRowRight(screen->w) : screen->w;
		if (fade_w <= 0)
			continue;
		SDL_Surface* f = UI_smoothFadeSurface(fade_w, fade, 0.9f, top_edge);
		if (!f)
			continue;
		SDL_Rect rect = {0, top_edge ? top : bottom - fade, fade_w, fade};
		SDL_Texture* tex = sprites ? PLAT_textureForSurface(f) : NULL;
		if (tex) {
			PLAT_spriteAdd(tex, NULL, &rect, 255, NULL);
		} else {
			UI_blitFade(f, NULL, screen, rect.x, rect.y);
			list_body_clear = false; // the fade is in the screen's body: it has to go up with it
		}
	}
	if (below && bottom > screen->h - BAR_HEIGHT) // the body reaches into the bottom row's place: the row dropped
		UI_dimRect(screen, &(SDL_Rect){0, bottom, screen->w, screen->h - bottom}, UI_MENU_BAR_ALPHA);
}

static void renderFrame(SDL_Surface* screen, int lastScreen, IndicatorType show_setting, SDL_Surface* blackBG) {
	list_body_clear = false; // only a List render with all its rows on the GPU sets it
	list_body_row = (SDL_Rect){0, 0, 0, 0};
	list_hold_tex = NULL; // the frame's sprites start over (nextui.c's PLAT_spritesClear)
	if (Home_active() && !Home_isList()) {
		if (CFG_getHomeStyle() != HOME_STYLE_MINIMAL)
			ScrollText_clear(&list_scroll);
		// the global bg.png, as on every main-menu tab, and no thumbnail (Home draws its own pictures)
		bool names = true;
		resolveAndLoadBackground(NULL, NULL, NULL, &names);
		if (!list_art_cleared || lastScreen != SCREEN_GAMELIST) {
			startLoadThumb("", THUMB_COMPOSE_BG);
			list_art_cleared = true;
		}
		Home_render(screen, lastScreen);
		if (lastScreen == SCREEN_OFF)
			GFX_animateSurfaceOpacity(blackBG, 0, 0, screen->w, screen->h, 255, 0,
									  CFG_getMenuTransitions() ? 200 : 20, LAYER_THUMBNAIL);
		return;
	}

	bool grid = GridView_active(), minimal = MinView_active();
	if (grid || minimal || RowView_active()) {
		clearArtForGrid(screen, lastScreen);
		if (grid)
			GridView_render(screen, lastScreen);
		else if (minimal)
			MinView_render(screen, lastScreen);
		else
			RowView_render(screen, lastScreen);
		renderHints(screen, show_setting); // over the black body (or the picture), as on List
		if (lastScreen == SCREEN_OFF)
			GFX_animateSurfaceOpacity(blackBG, 0, 0, screen->w, screen->h, 255, 0,
									  CFG_getMenuTransitions() ? 200 : 20, LAYER_THUMBNAIL);
		return;
	}

	// Home's List (Layouts > Home layout: List) is this List over Home's own rows: Continue, the pinned games and the
	// shown shelves' games, each game but a pin tagged after its name; its art and hints (its pinned tools on the
	// bottom row) its own
	bool home_list = Home_isList();
	Directory* list = shownList();
	int total = list->entries->count;
	// a Minimal page's marquee left over (its name's place and font): the List's own starts over
	if (list_scroll.clear_ground)
		ScrollText_clear(&list_scroll);

	Entry* entry = total > 0 ? list->entries->items[list->selected] : NULL;
	char path_copy[1024];
	char* rompath = NULL;

	if (entry) {
		strncpy(path_copy, entry->path, sizeof(path_copy) - 1);
		path_copy[sizeof(path_copy) - 1] = '\0';

		rompath = dirname(path_copy);
	}

	// Always show names: the tabbed root is a plain list, so hiding them behind a global bg.png would
	// blank the whole main menu.
	bool list_show_entry_names = true;

	// the root tab, or a hidden tab's list pushed over it (its own tab's backgrounds and art); the Game Switcher's List
	// is a game list's
	bool sw_list = GameSwitcher_isList();
	int look = sw_list ? -1 : GameList_lookTab();
	bool at_root = look >= 0;
	MenuTabId tab = at_root ? (MenuTabId)look : MenuTabs_current();
	// None (a game list's Layouts > List art, Home's Layouts > Home > List art, or the Consoles tab's Layouts >
	// Consoles background): a plain list on black, no game art, controller or background picture
	bool plain = at_root ? (tab == MENU_TAB_CONSOLES && CFG_getConsoleArt() == CONSOLE_ART_NONE) ||
							   (tab == MENU_TAB_HOME && CFG_getHomeListArt() == GAME_LIST_ART_NONE)
						 : CFG_getGameListArt() == GAME_LIST_ART_NONE;
	// Home holds games; Consoles, Collections and Tools draw no game art (only a user's own
	// .media background, below; plain lists for Collections and Tools)
	bool game_art = (!at_root || tab == MENU_TAB_HOME) && !plain;
	// A boxed List art (Mix, box art, Wheel) sits on black, its picture at full strength: no bg.png around it, for
	// every game while the setting holds (one falling back to its screenshot too), so the page never flips between
	// black and a background from one game to the next; on Home's List and a list of games only (a folder of folders
	// or a game's discs never show a box). The Game Switcher's List shows the resume frame, never a box.
	bool boxed = game_art && !sw_list && listArtBoxed(home_list ? CFG_getHomeListArt() : CFG_getGameListArt()) &&
				 (home_list || listHoldsGames(list));

	// load folder background. Every main-menu tab shows the global bg.png (no
	// entry): pinned shortcuts and tools would otherwise clear it or show a
	// tool's own background. Game lists keep the per-entry background. The
	// Consoles and Collections tabs show the selected row's own .media
	// background instead when the card has one (tabBackground).
	if (plain || boxed)
		clearBackground();
	else
		resolveAndLoadBackground(at_root ? NULL : entry, rompath, at_root ? tabBackground(tab, entry) : NULL,
								 &list_show_entry_names);

	// load game thumbnails
	if (!game_art) {
		// Clear the art the way a game without any does: an empty path loads
		// nothing, so the loader drops thumbbmp and the thumbnail layer (or the
		// background style's art) empties once the miss comes back. Once per
		// switch to a tab without art (or return from another screen, which may
		// have loaded art), not every frame: each clear re-uploads the layer.
		if (!list_art_cleared || lastScreen != SCREEN_GAMELIST) {
			startLoadThumb("", THUMB_COMPOSE_BG);
			list_art_cleared = true;
		}
	} else if (total > 0) {
		list_art_cleared = false;
		// The game's screenshot as the background art behind the list (LIST-LAYOUT §6), or with Layouts > List art =
		// Mix, 3D box art, 2D box art or Wheel and that picture on the card, it fitted into a hard-edged box on the right; or
		// nothing. The screenshot paints behind the rows, so the title runs the full screen width (matching an
		// art-less row) and a long title may reach over the image's bright side; the box is solid, so the titles
		// stop short of it.
		// Home's List by its own List art: a box as above, else Continue's resume frame first, a game without a
		// screenshot its abstract picture, none while the bottom row's tools hold the focus
		char thumbpath[1024];
		bool fit = false;
		if (home_list)
			fit = Home_listArtPath(thumbpath, MAX_PATH); // a key too long for the loader's MAX_PATH falls back
		else if (sw_list)
			GameSwitcher_listArtPath(thumbpath, MAX_PATH); // the resume frame, as Home's List's Continue
		else											   // else the screenshot: scraped, else the root .media picture
			fit = listArtFor(list, entry, thumbpath, sizeof(thumbpath));
		startLoadThumb(thumbpath, fit ? THUMB_COMPOSE_FIT : THUMB_COMPOSE_BG);
	}

	// The rows' pills end a highlight's room past the side margin, their names on it; with a boxed List art 8 dp short
	// of the box instead, whether or not this game has the picture (a screenshot falling back), so the names never
	// jump between games.
	int rows_end = screen->w - UI_listEdgeInset();
	if (boxed)
		rows_end = thumbFitRect().x - NX_DP(8);

	// the rows' body: the frame's (list_body.h) on every List but the Game Switcher's, which keeps its own geometry
	bool framed = !sw_list;
	ListBody body = shownBody();
	SDL_Rect area = {0, body.top, screen->w, body.view};
	int row_h = body.pitch;
	// The scroll (px) and the rows it shows, whatever set the window: the frame's List follows the selection a row
	// clear of an edge with more past it, in px (a partly shown row at an end); the Game Switcher's in whole rows, a
	// row clear of its own fades. Row i's top: body.top + i * pitch - scroll.
	int scroll = 0, first = 0, shown_end = 0;
	if (total > 0 && framed) {
		ListBody_follow(&body, total, list->selected, &list->scroll, &list->start, &list->end);
		scroll = list->scroll;
		ListBody_shown(&body, total, scroll, &first, &shown_end);
	} else if (total > 0) {
		ListWindow_keepMargin(total, LIST_FADE_MARGIN, list->selected, &list->start, &list->end);
		scroll = list->start * row_h;
		first = list->start;
		shown_end = list->end;
	}
	TTF_Font* list_font = listFont();

	// Consoles tab: the selected console's controller (Layouts > Consoles background), else its logo, dimmed, on the
	// right behind the rows (the page background, cropped only by the screen edges). Background or None, the right side stays empty for every console.
	if (total > 0 && at_root && tab == MENU_TAB_CONSOLES && CFG_getMenuControllerArt()) {
		const char* slash = strrchr(entry->path, '/');
		const char* folder = slash ? slash + 1 : entry->path;
		const char* pad_id = Pad_idForFolder(folder);
		char logo[MAX_PATH];
		const char* logo_file = MenuLogo_fileFor(entry->path, logo, sizeof(logo));
		// Both are GPU sprites under the screen (PLAT_spriteAddUnder), seen through its clear body under the rows and
		// dimmed by the hint bar's scrim where they reach into it, and both decode on the art loader's thread: a step
		// never waits on a PNG, and a pad still decoding draws nothing (not the logo) until it lands
		// (GameList_artWaiting keeps the redraws coming; GameList_prefetchIdle asks for the neighbours' ahead).
		int pad_x, pad_y;
		SDL_Surface* pad = pad_id ? ControllerArt_list(pad_id, screen->w, screen->h, &pad_x, &pad_y) : NULL;
		bool pad_pending = pad_id && ControllerArt_listPending();
		list_art_waiting = pad_pending;
		SDL_Texture* tex = pad ? PLAT_textureForSurface(pad) : NULL;
		if (tex) // baked at its 35%, placed and rotated for this screen
			PLAT_spriteAddUnder(tex, NULL, &(SDL_Rect){pad_x, pad_y, pad->w, pad->h}, 255, NULL);
		else if (!pad_pending && logo_file)
			list_art_waiting = listLogoSprite(screen, logo_file, body.top, body.view);
	} else {
		list_art_waiting = false;
	}

	// after the controller art: its bottom reaches into the hint bar, so the bar's 90% scrim dims it there
	if (sw_list && CFG_getButtonHints())
		GameSwitcher_renderListHints(screen); // the switcher's own (B BACK, Y REMOVE, A RESUME), as on Full screen
	else if (sw_list && infoLineInBar())
		renderHintScrim(screen); // a game's info line sits in the bar's row
	else if (home_list && Home_bottomRow())
		Home_renderListHints(screen); // Home's own row (its tools, A RESUME / PLAY / the tool's name), as its Grid's
	else if (CFG_getButtonHints())
		renderHints(screen, show_setting);

	// The rows and the selection pill go to the GPU as sprites over the screen (their text from the text cache's
	// surfaces, the pill from a tinted atlas), so a glide that only moves the pill leaves the screen as it was and
	// little is uploaded. Not under a context menu (it draws over the screen, under the sprites); the selected row's
	// marquee stays in the screen (its own layer).
	bool row_sprites = !ContextMenu_isOpen();
	list_body_clear = row_sprites;

	// The info band (a GPU layer), drawn even for an empty list. Drawn before the rows: the marquee below
	// may present mid-render, and the band must already be back on its layer by then (no blink).
	renderInfoBand();
	if (total > 0) {
		// Home's bottom row holding the focus: no row is selected meanwhile (no pill, no lit text, no marquee)
		bool no_sel = home_list && Home_barFocused();
		int selected_row = no_sel ? -1 : list->selected;
		// Row text start (GameList_textX): the text on the side margin, the pill's edge its 14 dp
		// (SCALE1(BUTTON_PADDING)) outside it.
		int row_text_x = GameList_textX();
		int row_pill_x = UI_listPillXFor(row_text_x);

		// Glide the selection pill to the selected row. Drawn here, decoupled from
		// the per-row loop, so it can sit between rows mid-slide; the rows below
		// then draw text only (no per-row pill background).
		bool pill_animating = false;
		int pill_y = -1;		  // current pill top-y; used by the row loop to tint the
								  // row the pill is over (see color-tracking note below)
		bool pill_sprite = false; // the pill went to the GPU (over the screen: it hides what the screen has under it)
		// the pill centred on the row like the row's text: the frame's split down, the Game Switcher's rounded (its
		// pill may overhang its row by a px or two)
		int pill_h = body.pill_h;
		int pill_off = framed ? (row_h - pill_h) / 2 : (int)floorf((row_h - pill_h) / 2.0f + 0.5f);
		// the Game Switcher's pill and rows fade at an edge with more rows past it (ended before the marquee: its GPU
		// scroll presents a frame itself)
		if (!framed)
			ScrollFade_begin(screen, &(ScrollFade){body.top, body.fade, body.top + body.rows * body.pitch, body.fade,
												   true, row_sprites});
		if (no_sel) {
			list_pill_target = -1; // back on a row, the pill snaps there instead of gliding in from where it was
			ScrollText_clear(&list_scroll);
		}
		int status_limit = MenuTabs_topRowRight(screen->w);
		if (list_show_entry_names && !no_sel) {
			Entry* sel = list->entries->items[list->selected];
			char* sel_name = sel->name;
			char* sel_unique = sel->unique;
			trimSortingMeta(&sel_name);
			if (sel_unique)
				trimSortingMeta(&sel_unique);
			char sel_buf[sizeof(list_scroll.text)], sel_tag[64];
			const char* sel_text =
				listRowName(list, sel, sel_name, sel_unique, sel_buf, sizeof(sel_buf), sel_tag, sizeof(sel_tag));
			int target_y = body.top + selected_row * row_h - scroll;
			int sel_end = (framed && target_y + pill_off < BAR_HEIGHT && status_limit < rows_end) ? status_limit : rows_end;
			int sel_avail = MAX(0, sel_end - row_pill_x);
			char sel_trunc[256];
			int sel_pill_w =
				UI_calcListPillWidth(list_font, sel_text, sel_trunc, sel_avail,
									 home_list ? Home_listTagWidth(list->selected)
											   : searchTagWidth(list_font, sel_tag)); // the pill wraps name and tag
			// A page/list change (folder enter/exit, a tab switch: the `top` Directory's serial
			// changes) snaps the pill to the new selection instead of gliding in
			// from the previous list's row, which would briefly flash the old position.
			// Keyed on the serial, not the pointer: a freed Directory's address is often reused.
			bool list_changed = list->serial != list_pill_prev_top ||
								MenuTabs_generation() != list_pill_prev_gen;
			list_pill_prev_top = list->serial;
			list_pill_prev_gen = MenuTabs_generation();
			// On a wrap (last<->first), enter from the near edge in the direction of
			// travel instead of sliding the whole list: forward wrap (last->first)
			// drops in from just above the first row; backward wrap (first->last)
			// rises up from just below the last row. Done by seeding the glide's
			// start position (current_y) one row off the target edge.
			int cur_sel = list->selected;
			bool wrap_fwd = !list_changed && list_pill_prev_sel == total - 1 && cur_sel == 0 && total > 1;
			bool wrap_bwd = !list_changed && list_pill_prev_sel == 0 && cur_sel == total - 1 && total > 1;
			list_pill_prev_sel = cur_sel;
			if (target_y != list_pill_target || list_changed) {
				bool animate = list_pill_target >= 0 && !ContextMenu_isOpen() && !list_changed;
				if (wrap_fwd)
					list_pill_anim.current_y = target_y - row_h;
				else if (wrap_bwd)
					list_pill_anim.current_y = target_y + row_h;
				UI_pillAnimSetTarget(&list_pill_anim, target_y, sel_pill_w, animate);
				list_pill_target = target_y;
			}
			pill_y = UI_pillAnimTick(&list_pill_anim);
			pill_animating = UI_pillAnimIsActive(&list_pill_anim);
			if (!pill_animating) {
				// Width changes outside a glide (e.g. a thumbnail arriving
				// re-truncates the selected title) snap directly — only
				// selection moves are animated.
				list_pill_anim.current_w = sel_pill_w;
				list_pill_anim.target_w = sel_pill_w;
			}
			// Clipped to the rows: a wrap glide seeds the pill one row beyond the list's edge, and unclipped it would
			// slide over the top row, the bottom one or a short list's empty space under its last row; clipped, the
			// incoming pill shows only through the first or last row.
			int below = pill_h + pill_off - row_h; // the overhang under the last row, when the pill is taller
			// the last row shown: the frame's in px, the Game Switcher's last whole row
			int rows_h = framed ? total * row_h - scroll : (list->end - list->start) * row_h;
			int rows_bottom = body.top + rows_h + (below > 0 ? below : 0);
			SDL_Rect pill_clip = area;
			if (rows_bottom < body.bottom)
				pill_clip.h = rows_bottom - body.top;
			SDL_Rect prev_clip;
			SDL_GetClipRect(screen, &prev_clip);
			SDL_SetClipRect(screen, &pill_clip);
			int pill_w = list_pill_anim.current_w;
			if (framed && pill_y + pill_off < BAR_HEIGHT && row_pill_x + pill_w > status_limit)
				pill_w = MAX(0, status_limit - row_pill_x);
			SDL_Rect pill = {row_pill_x, pill_y + pill_off, pill_w, pill_h};
			pill_sprite = row_sprites && UI_listItemBgSprites(&pill, &pill_clip);
			if (!pill_sprite) {
				UI_drawListItemBg(screen, &pill, true);
				list_body_clear = false;
			}
			SDL_SetClipRect(screen, &prev_clip);
		}

		// the selected row's marquee, drawn after the loop when the rows are sprites: its GPU scroll presents a frame
		// itself (ScrollText -> PLAT_GPU_Flip), and by then every row's sprite must be in (no rows missing below it)
		struct {
			bool on;
			char text[sizeof(list_scroll.text)]; // a copy: the row's name may live in the loop's own buffer
			int x, y, w;
			bool over;
		} marquee = {false};
		// the frame's rows: clipped to the body (a row partly past it), the names not under the pill at 70%
		SDL_Rect prev_rows_clip = {0, 0, 0, 0};
		if (framed) {
			UI_listRowsBegin(&area, UI_LIST_NAME_ALPHA);
			if (!row_sprites) {
				SDL_GetClipRect(screen, &prev_rows_clip);
				SDL_SetClipRect(screen, &area);
			}
		}
		for (int i = first; i < shown_end; i++) {
			Entry* entry = list->entries->items[i];
			char* entry_name = entry->name;
			char* entry_unique = entry->unique;
			bool row_is_selected = (i == selected_row);

			int y = body.top + i * row_h - scroll;
			int row_end = (framed && y + pill_off < BAR_HEIGHT && status_limit < rows_end) ? status_limit : rows_end;
			int available_width = MAX(0, row_end - row_pill_x); // the pill's room, its text 14 dp in at each end

			// Prepare display text: prefer unique name, fall back to entry name
			trimSortingMeta(&entry_name);
			if (entry_unique)
				trimSortingMeta(&entry_unique);
			char name_buf[sizeof(list_scroll.text)], row_tag[64];
			const char* display_text =
				listRowName(list, entry, entry_name, entry_unique, name_buf, sizeof(name_buf), row_tag, sizeof(row_tag));

			if (list_show_entry_names) {
				char truncated[256];
				ListLayout item_layout = {
					.item_h = row_h,
					.max_width = available_width,
				};
				// selected=false: the selection background is the moving pill drawn
				// above, not a per-row static pill.
				// Home's List: a row's reason tag after its name, Search's the console's; the name's room short of it
				// (it ellipsizes first)
				int row_tag_w = home_list ? Home_listTagWidth(i) : searchTagWidth(list_font, row_tag);
				ListItemPos pos = UI_renderListItemPill(
					screen, &item_layout, list_font,
					display_text, truncated, y, false, row_tag_w);
				pos.text_x = row_text_x; // the frame's own text start (GameList_textX)
				int text_width = pos.pill_width - SCALE1(BUTTON_PADDING * 2) - row_tag_w;
				// This call site is the only place list_scroll resyncs (via
				// ScrollText_update's strcmp), so while it's gated off below a
				// context action that changes the selection (Delete / Rename,
				// Remove Game, Pin, Tools, Refresh) would leave the state
				// describing the *old* title at the *old* row — and the guard
				// frames after close would then animate that stale band over the
				// correct list. Drop the state instead: ScrollText_clear empties
				// text and needs_scroll, so GameList_scrollBusy() goes false and
				// ScrollText_animateOnly cannot fire until a real (ungated)
				// ScrollText_render has refreshed last_x/last_y/last_font. Note
				// ScrollText_reset would NOT be safe here — it leaves
				// needsRender() true with those last_* fields stale.
				if (row_is_selected && ContextMenu_isOpen() &&
					strcmp(list_scroll.text, display_text) != 0)
					ScrollText_clear(&list_scroll);
				// Freeze the marquee while the context menu is up: its GPU path
				// presents the screen itself (ScrollText_render ->
				// GFX_scrollTextTexture -> PLAT_GPU_Flip), so it would show one
				// full vsync frame *after* nextui.c cleared LAYER_OVERLAY but
				// *before* ContextMenu_render — the undimmed, menu-less list =
				// a full-screen flash on every keypress. Passing NULL takes the
				// static/truncated path (no present), which is also the correct
				// modal behaviour.
				// Tint the row the pill is physically over, so the selected colour
				// (picked to sit on the pill) swaps in lockstep with the glide: the
				// old row stays lit until the pill leaves it and the new row lights
				// the moment the pill arrives, rather than the colour flipping only
				// when the animation ends. "Over" = the pill covers a majority of
				// the row, which also guarantees the colour never shows on bare
				// background. The marquee still waits until the pill has fully
				// settled on the actual selection (and the context menu is closed).
				bool pill_over = pill_y >= 0 &&
								 abs(pill_y - y) * 2 < row_h;
				bool use_marquee = row_is_selected && !pill_animating &&
								   !ContextMenu_isOpen();
				// a selected title that fits has nothing to scroll: a sprite like the rest (its marquee state
				// dropped, so the idle tick has nothing stale to draw)
				if (use_marquee && row_sprites && !entry_unique &&
					UI_listItemTextFits(display_text, list_font, text_width, pill_over)) {
					use_marquee = false;
					if (list_scroll.text[0])
						ScrollText_clear(&list_scroll);
				}
				// A row that doesn't scroll shows its name ellipsized to its room (the tag's kept: the name gives way
				// first); the scrolling one its whole name, its strip kept inside the pill (shorter than the line).
				const char* shown_text = use_marquee ? display_text : truncated;
				if (use_marquee)
					list_scroll.clip = (SDL_Rect){0, y + pill_off, screen->w, pill_h};
				// the tag tints with the row (pill_over): drawn with it, a sprite when the rows are; after the name as
				// drawn, or the room's end while it scrolls
				if (row_tag_w > 0) {
					int name_w = 0;
					TTF_SizeUTF8(list_font, shown_text, &name_w, NULL);
					if (name_w > text_width)
						name_w = text_width;
					if (home_list)
						Home_listDrawTag(screen, i, pos.text_x + name_w, pos.text_y, TTF_FontHeight(list_font),
										 pill_over, row_sprites, &area);
					else
						drawSearchTag(screen, row_tag, list_font, pos.text_x + name_w, pos.text_y, pill_over,
									  row_sprites, &area);
				}
				if (entry_unique && !use_marquee &&
					strncmp(entry_unique, entry_name, strlen(entry_name)) == 0) {
					// Duplicate-name row: name in the list colour, disambiguating
					// suffix ("(EMU)" or the filename remainder) dimmed, as in
					// upstream NextUI. The marquee row stays single-colour: the
					// scroll texture is one surface. Ellipsized (the same text, its
					// end swapped for "..."): cut in the suffix, the dots end the dim
					// part; cut in the name, the name alone with its dots.
					size_t name_len = strlen(entry_name);
					bool name_whole = strncmp(truncated, entry_name, name_len) == 0;
					const char* dim_name = name_whole ? entry_name : truncated;
					const char* dim_suffix = name_whole ? truncated + name_len : "";
					if (!row_sprites ||
						!UI_listItemTextDimSuffixSprite(dim_name, dim_suffix, list_font, pos.text_x, pos.text_y,
														text_width, pill_over)) {
						list_body_clear = false; // this row is in the screen
						UI_renderListItemTextDimSuffix(screen, dim_name, dim_suffix, list_font, pos.text_x,
													   pos.text_y, text_width, pill_over);
					}
				} else if (use_marquee || !row_sprites ||
						   !UI_listItemTextSprite(shown_text, list_font, pos.text_x, pos.text_y, text_width,
												  pill_over)) {
					// this row is in the screen: the selected one's marquee is the one row the body may hold
					if (use_marquee && row_sprites) {
						list_body_row = (SDL_Rect){0, pos.text_y, screen->w, TTF_FontHeight(list_font)};
						marquee.on = true, marquee.x = pos.text_x;
						snprintf(marquee.text, sizeof(marquee.text), "%s", display_text);
						marquee.y = pos.text_y, marquee.w = text_width, marquee.over = pill_over;
					} else {
						list_body_clear = false;
						UI_renderListItemText(screen,
											  use_marquee ? &list_scroll : NULL,
											  shown_text, list_font,
											  pos.text_x, pos.text_y, text_width, pill_over);
					}
				}
			}
		}
		if (framed) {
			if (!row_sprites)
				SDL_SetClipRect(screen, &prev_rows_clip);
			GameList_bodyFades(screen, body.top, body.bottom, body.fade, scroll > 0, ListBody_moreBelow(&body, total, scroll),
							   row_sprites);
		} else {
			ScrollFade_end(screen, list->start > 0, list->end < total);
		}
		if (marquee.on) {
			UI_renderListItemText(screen, &list_scroll, marquee.text, list_font, marquee.x, marquee.y, marquee.w,
								  marquee.over);
			// held still (the pre-scroll delay, or nothing to scroll), the title it blitted into the screen sits under
			// the sprite pill: the same title as a sprite over it. Scrolling, the scroll layer (over the sprites) has it.
			// (A row clipped away entirely leaves the state as it was.)
			if (pill_sprite && strcmp(list_scroll.text, marquee.text) == 0)
				list_hold_tex =
					UI_listItemMarqueeHoldSprite(&list_scroll, list_font, marquee.x, marquee.y, marquee.over);
		}
		if (framed)
			UI_listRowsEnd();
	} else {
		ScrollText_clear(&list_scroll);
		UI_renderCenteredMessage(screen, GameList_emptyText());
		list_body_clear = false;
	}
	// waking from sleep fades in from black, an empty list ("Empty folder") too, as Home, the Grid and the rows do
	if (lastScreen == SCREEN_OFF)
		GFX_animateSurfaceOpacity(blackBG, 0, 0, screen->w, screen->h, 255, 0, CFG_getMenuTransitions() ? 200 : 20,
								  LAYER_THUMBNAIL);
}

// Home's List is read once at the frame's start and walked in its row loop: Home is held as built in between (the
// shelves' worker may publish at any moment, and a rebuild would free the rows' entries under the loop).
void GameList_render(SDL_Surface* screen, int lastScreen, IndicatorType show_setting, SDL_Surface* blackBG) {
	Home_frameHold(true);
	renderFrame(screen, lastScreen, show_setting, blackBG);
	Home_frameHold(false);
}

void GameList_autoArtInit(void) {
	AutoArt_init(artFetchLanded);
}

void GameList_autoArtTick(uint32_t now_ms, int currentScreen, bool* dirty) {
	if (currentScreen != SCREEN_GAMELIST || ContextMenu_isOpen() || LayoutPanel_isOpen()) {
		AutoArt_observe(now_ms, NULL, 0, 0);
	} else if (Home_active()) {
		AutoArtViewKind view = Home_isCarousel()						  ? AUTOART_VIEW_CAROUSEL
							   : Home_isList()							  ? AUTOART_VIEW_LIST
							   : CFG_getHomeStyle() == MENU_STYLE_MINIMAL ? AUTOART_VIEW_MINIMAL
																		  : AUTOART_VIEW_GRID;
		unsigned int mask = AutoArt_maskForLayout(view, CFG_getHomeListArt(), CFG_getHomeGridArt(),
												  CFG_getHomeCarouselArt(), CFG_getHomeCarouselBackdrop(),
												  CFG_getInfoDetails(INFO_PAGE_HOME));
		AutoArtTarget targets[5];
		int nt = 0;
		Entry* entries[5];
		int ne = (mask != 0) ? Home_focusWindow(entries, 5, 2) : 0;
		for (int k = 0; k < ne; k++) {
			char rom[MAX_PATH], out_png[MAX_PATH], tag[MAX_PATH];
			if (!entryArtInfo(entries[k], rom, out_png, tag)) {
				if (k == 0) {
					nt = 0;
					break;
				}
				continue;
			}
			snprintf(targets[nt].rom_path, sizeof(targets[nt].rom_path), "%s", rom);
			snprintf(targets[nt].entry_path, sizeof(targets[nt].entry_path), "%s", entries[k]->path);
			snprintf(targets[nt].out_png, sizeof(targets[nt].out_png), "%s", out_png);
			snprintf(targets[nt].tag, sizeof(targets[nt].tag), "%s", tag);
			nt++;
		}
		AutoArt_observe(now_ms, targets, nt, mask);
	} else if (!top || !top->entries || top->entries->count <= 0) {
		AutoArt_observe(now_ms, NULL, 0, 0);
	} else {
		AutoArtViewKind view = MinView_active()	   ? AUTOART_VIEW_MINIMAL
							   : GridView_active() ? AUTOART_VIEW_GRID
							   : RowView_active()  ? AUTOART_VIEW_CAROUSEL
												   : AUTOART_VIEW_LIST;
		unsigned int mask = AutoArt_maskForLayout(view, CFG_getGameListArt(), CFG_getGameListGridArt(),
												  CFG_getCarouselArt(), CFG_getGameListBackdrop(),
												  CFG_getInfoDetails(INFO_PAGE_GAMES));
		int n = top->entries->count;
		int sel = top->selected;
		int order[5];
		int no = (mask != 0) ? AutoArt_neighborOrder(sel, n, 2, order, 5) : 0;
		AutoArtTarget targets[5];
		int nt = 0;
		for (int k = 0; k < no; k++) {
			Entry* e = top->entries->items[order[k]];
			char rom[MAX_PATH], out_png[MAX_PATH], tag[MAX_PATH];
			if (!e || !entryArtInfo(e, rom, out_png, tag)) {
				if (k == 0) {
					nt = 0; // focused item isn't a fetchable game (console, collection, tool, plain folder)
					break;
				}
				continue;
			}
			snprintf(targets[nt].rom_path, sizeof(targets[nt].rom_path), "%s", rom);
			snprintf(targets[nt].entry_path, sizeof(targets[nt].entry_path), "%s", e->path);
			snprintf(targets[nt].out_png, sizeof(targets[nt].out_png), "%s", out_png);
			snprintf(targets[nt].tag, sizeof(targets[nt].tag), "%s", tag);
			nt++;
		}
		AutoArt_observe(now_ms, targets, nt, mask);
	}

	if (AutoArt_poll(now_ms) && dirty)
		*dirty = true;
}
