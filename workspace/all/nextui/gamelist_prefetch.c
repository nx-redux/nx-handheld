// What the game list screen gets ready ahead of a step: the neighbours' art, pictures and info looked up between
// frames, and the automatic art fetch for the games in view.

#include "gamelist_internal.h"

#include "gamelist.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_contextmenu.h"
#include "utils.h"

#include "gameswitcher.h"
#include "imgloader.h"
#include "artfetch.h"
#include "autoart.h"
#include "gameentry.h"
#include "gameinfo.h"
#include "gridview.h"
#include "minview.h"
#include "rowview.h"
#include "home.h"
#include "launcher.h"
#include "layoutpanel.h"
#include "controller_art.h"
#include "controller_art_model.h"
#include "menutabs.h"
#include "types.h"

#include <stdio.h>
#include <string.h>

#define LIST_ART_AHEAD 2	 // neighbours each way whose controller art is decoded ahead
#define LIST_ART_UPLOAD_MS 6 // the slot a pad's texture upload needs, at least
#define LIST_INFO_AHEAD 2	 // neighbours each way whose play time and achievements are looked up ahead
#define LIST_PIC_AHEAD 1	 // neighbours each way whose List picture is decoded ahead (the thumbnail cache keeps 8)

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

void GameList_autoArtInit(void) {
	AutoArt_init(ArtFetch_landed);
}

// The games of entries (the focused one first) into targets; 0 when the focused one isn't a fetchable game (console,
// collection, tool, plain folder). Checks a folder game's files on the card.
static int autoArtTargets(Entry** entries, int n, AutoArtTarget* targets) {
	int nt = 0;
	for (int k = 0; k < n; k++) {
		char rom[MAX_PATH], out_png[MAX_PATH], tag[MAX_PATH];
		if (!ArtFetch_target(entries[k], rom, out_png, tag)) {
			if (k == 0)
				return 0;
			continue;
		}
		AutoArtTarget* t = &targets[nt++];
		snprintf(t->rom_path, sizeof(t->rom_path), "%s", rom);
		snprintf(t->entry_path, sizeof(t->entry_path), "%s", entries[k]->path);
		snprintf(t->out_png, sizeof(t->out_png), "%s", out_png);
		snprintf(t->tag, sizeof(t->tag), "%s", tag);
	}
	return nt;
}

void GameList_autoArtTick(uint32_t now_ms, int currentScreen, bool* dirty) {
	unsigned int mask = 0;
	Entry* entries[5];
	int n = 0;
	if (currentScreen != SCREEN_GAMELIST || ContextMenu_isOpen() || LayoutPanel_isOpen()) {
		// nothing to fetch for
	} else if (Home_active()) {
		AutoArtViewKind view = Home_isCarousel()						  ? AUTOART_VIEW_CAROUSEL
							   : Home_isList()							  ? AUTOART_VIEW_LIST
							   : CFG_getHomeStyle() == MENU_STYLE_MINIMAL ? AUTOART_VIEW_MINIMAL
																		  : AUTOART_VIEW_GRID;
		mask = AutoArt_maskForLayout(view, CFG_getHomeListArt(), CFG_getHomeGridArt(), CFG_getHomeCarouselArt(),
									 CFG_getHomeCarouselBackdrop(), CFG_getInfoDetails(INFO_PAGE_HOME));
		n = (mask != 0) ? Home_focusWindow(entries, 5, 2) : 0;
	} else if (top && top->entries && top->entries->count > 0) {
		AutoArtViewKind view = MinView_active()	   ? AUTOART_VIEW_MINIMAL
							   : GridView_active() ? AUTOART_VIEW_GRID
							   : RowView_active()  ? AUTOART_VIEW_CAROUSEL
												   : AUTOART_VIEW_LIST;
		mask = AutoArt_maskForLayout(view, CFG_getGameListArt(), CFG_getGameListGridArt(), CFG_getCarouselArt(),
									 CFG_getGameListBackdrop(), CFG_getInfoDetails(INFO_PAGE_GAMES));
		int order[5];
		n = (mask != 0) ? AutoArt_neighborOrder(top->selected, top->entries->count, 2, order, 5) : 0;
		for (int k = 0; k < n; k++)
			entries[k] = top->entries->items[order[k]];
	}
	Entry* focus = n > 0 ? entries[0] : NULL;
	bool may_fetch = focus && (focus->type == ENTRY_ROM || GameEntry_isRomsFolder(focus));
	if (AutoArt_due(now_ms, may_fetch ? focus->path : NULL, mask)) {
		AutoArtTarget targets[5];
		AutoArt_queue(now_ms, targets, autoArtTargets(entries, n, targets));
	}

	if (AutoArt_poll(now_ms) && dirty)
		*dirty = true;
}
