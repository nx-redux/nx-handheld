// Game list screen: the ROM/console browser that nextui.c boots into.
// The screen's state shared by its files, the List's geometry and what the
// list on top is live here; gamelist_input.c handles the input,
// gamelist_bg.c the background and List art lookups, gamelist_list_render.c
// the drawing and gamelist_prefetch.c the work done ahead of a step.
// nextui.c only dispatches to it.

#include "gamelist.h"
#include "gamelist_internal.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_font.h"
#include "ui_list.h"
#include "utils.h"

#include "games_sort.h"
#include "gameswitcher.h"
#include "imgloader.h"
#include "gameentry.h"
#include "gameinfo.h"
#include "gridview.h"
#include "minview.h"
#include "rowview.h"
#include "home.h"
#include "launcher.h"
#include "list_body.h"
#include "menutabs.h"
#include "types.h"

#include <stdio.h>
#include <string.h>

bool gl_simple_mode = false;

ScrollTextState list_scroll = {0};
int list_scroll_font_px = 0; // non-zero when list_scroll.last_font came from UIFont_getPx (re-fetched before idle tick)
// that font was fetched bold: part of the font cache key, so the re-fetch needs it too
bool list_scroll_font_bold = false;

// the selected row's held marquee title as a sprite over the sprite pill (UI_listItemMarqueeHoldSprite), from the last
// List render: dropped when its GPU scroll starts between full frames, or the static and the scrolling title would both
// show (NULL: none)
SDL_Texture* list_hold_tex = NULL;

void GameList_init(bool simple_mode) {
	gl_simple_mode = simple_mode;
}

bool GameList_simpleMode(void) {
	return gl_simple_mode;
}

bool GameList_scrollBusy(void) {
	return ScrollText_isScrolling(&list_scroll) || ScrollText_needsRender(&list_scroll);
}

bool GameList_scrollIsScrolling(void) {
	return ScrollText_isScrolling(&list_scroll);
}

// The shown List has a bottom row: the hint bar (Layouts > Button hints), or on Home's List its pinned tools with the
// hints hidden (Home_bottomRow). The Game Switcher's info line moves into the row only while it is empty.
bool bottomRowShown(void) {
	return MenuTabs_bottomBar() || Home_bottomRow();
}

void GameList_scrollTickIdle(void) {
	if (list_scroll_font_px > 0 && list_scroll.text[0]) {
		TTF_Font* f = UIFont_getPx(list_scroll_font_px, list_scroll_font_bold);
		if (f)
			list_scroll.last_font = f;
	}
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

bool GameList_minimalMarquee(const char* text, TTF_Font* f, int x, int y, int w, SDL_Color c, SDL_Texture* hold) {
	if (!text || !text[0] || !f) {
		if (list_scroll.text[0]) {
			ScrollText_clear(&list_scroll);
			GFX_clearLayers(LAYER_SCROLLTEXT);
		}
		list_scroll_font_px = 0;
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
	list_scroll_font_px = UIFont_pxFor(f);
	list_scroll_font_bold = true; // the Minimal pages fetch their fonts bold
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

void GameList_layoutChanged(void) {
	// what a fresh start in the new layout has (nextui reads the settings anew after Settings): every view's state
	// starts over (the tab generation), no marquee or list art of the old one, each list's window rebuilt around its
	// selection (MenuTabs_clampWindow keeps the row); Home rebuilds itself on its style's change (home_data.c ensureBuilt)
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
		last_is_game = GameEntry_folderGame(entry, game_file);
	}
	return last_is_game;
}

// The main menu (the root: a tab's own list) or a game list (anything pushed over it). Before the stack exists
// (boot), the first list built is a root.
bool atRoot(void) {
	return !stack || stack->count <= 1;
}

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
InfoBandLayout switcherLayout(void) {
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

ListBody shownBody(void) {
	return GameSwitcher_isList() ? switcherBody() : frameBody(Home_isList());
}

// The List shown: the Game Switcher's (Layouts > Game Switcher layout: List, as a game list's), Home's (Layouts > Home
// layout: List) or the top Directory's.
Directory* shownList(void) {
	Directory* sw = GameSwitcher_listDir();
	if (sw)
		return sw;
	Directory* home = Home_listDir();
	return home ? home : top;
}

// Only the Game Switcher's List shows a game's info line (its own INFO toggles); every other List names the
// selection with its pill alone.
bool listInfoShown(void) {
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

// The list on top is Search's results (Search_open).
bool searchShown(void) {
	return top && exactMatch(top->path, FAUX_SEARCH_PATH);
}

const char* GameList_emptyText(void) {
	return searchShown() ? "No results" : "Empty folder";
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
int lookCategory(void) {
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
