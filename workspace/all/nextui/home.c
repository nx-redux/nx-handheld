// The Home tab (home.h). Grid: one unit grid (home_grid.c: units, packing, scroll, D-pad in screen px) holding
// Continue (or Pick a game), the This month and Most played cards, the pinned games and the shelves' games
// (home_shelves.c), named by the name line under the top row (home_name.c); tiles run on under the top and bottom
// rows' 90% grounds as far as the screen's edges. The pinned tools are on the bottom row (home_bar.c). With Layouts >
// Home layout on Carousel, one row as a game list's Carousel (placed by carousel_place.c or cutout_place.c by Home's
// Art type, its caption by carousel_caption.c, the Backdrop picture by carousel_picture.c) holds All games, the stat
// cards, Continue (or Pick a game), the pinned games and the shelves' games (home_carousel_layout.c), the tools on the
// bottom row under it; the cards' cache, the bottom row, A, X and MENU are shared. On List
// (home_list_layout.c), gamelist.c draws the rows as the frame's List over a list of Home's own (Home_listDir:
// Continue, the pinned games, then the shown shelves' games); Home keeps the rows, their reason tags, the art, the
// hints and the input. A List with no Continue (a fresh install) draws the Carousel instead.
// On Minimal, the same rows are big names, one a line, on the body every Minimal page shares (minimal_body.h), each
// with its row's tag after it.
//
// Drawing: the page is painted straight onto the screen. Each tile is composed once into its own surface (base,
// picture, fade, text, edge, anti-aliased corners) and cached under a key of its kind, size, look and a stamp of what
// it shows; a tile is recomposed only when its key changes. A look change crossfades the cached new look over the old
// one. The Grid's look is a grey level per game picture (Appearance > Unselected art, HomeGrid_artLevel) with a ring
// on the selection; the Carousel's cards take the same grey levels, its games' pictures are drawn as they come from
// HomeArt (no card composed). The name line and the bottom row are each rendered whole into a surface of their own
// when their text changes.
//
// Frame cost (the Brick's A133 draws the UI in software): SDL's per-pixel-alpha blit runs ~20 ns a pixel there, so a
// tile goes through it only for its four anti-aliased corners. Everything else in a tile is opaque and is copied, or
// for a crossfade lerped, by UI_blitOpaque; the fades use UI_blitFade. On the Grid the rows' grounds are drawn over
// the tiles each frame (UI_dimRect at 90%), and the name line and the bottom row (and, scrolled, the top row nextui
// drew) laid over them with a premultiplied "over" that only blends their edge pixels (GridDraw_overPremul).
//
// Files: this one holds Home's state, its units and timing, the data each layout is built from (the pins, Continue,
// the shelves, the stats' cards), the game info, the Home_* API and the input. home_gridview.c draws the Grid,
// home_carousel.c the Carousel (and builds its textures ahead, Home_prefetchStep), home_minimal.c the Minimal and the
// reason tags, home_hints.c the bottom row; home_cards.c composes the tiles and keeps their cache, home_draw.c holds
// the pixel and text helpers they draw with, grid_draw.c the Grid's card look, ring and blits. A game list on Grid
// is drawn by the same Grid code (home.h Home_listGrid*: home_gridview.c builds its page over the list's entries,
// home_cards.c composes its cards); home_internal.h is what Home's files share.

#include "home.h"
#include "home_internal.h"
#include "gameswitcher.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "config.h"
#include "defines.h"
#include "utils.h"

#include "autoart_model.h"
#include "carousel_draw.h"
#include "carousel_picture.h"
#include "carousel_place.h"
#include "content.h"
#include "gameinfo.h"
#include "gamelist.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_list_layout.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "menustyle_model.h"
#include "menutabs.h"
#include "minimal_draw.h"
#include "recents.h"
#include "rowview.h" // RowView_hasPicture
#include "ui_contextmenu.h"
#include "ui_fade.h"
#include "ui_layout_profile.h"
#include "view_common.h"

#define HOME_PIC_OWNER 0x7FFFFFFFu // Home's Carousel as the Backdrop picture's owner (a list's serial counts up from 1)

///////////////////////////////////////
// State

static bool need_rebuild = true; // Home_reset: the pins or Continue may have changed
// The stats are asked for each time Home becomes the shown view (boot into Home, a tab step onto it, a list popped
// back to it), so a midnight rollover or an RA sync is picked up on the next show. Not on boot before a show nor on
// Home_reset (a pin from inside Home): the pins and Continue don't feed the stats. A request is cheap when nothing
// changed (home_stats.c compares its input key off the UI thread; a miss re-parses every cached RA game).
static bool was_active = false; // Home_active()'s last answer: the false → true edge sets stats_due
static bool stats_due = false;
// A count due, asked for once Home shows a layout that draws one (List and Minimal show no stat cards: a count
// meanwhile would be a worker pass for nothing; a switch to another layout asks then).
static bool stats_wanted = false;
// GameList_render's frame (Home_frameHold): Home brought up to date at its start, then left as built until it ends.
static bool frame_held = false;
unsigned card_epoch = 0; // bumped when what the cards show may have changed (see stampEpoch)
// The stats are asked for again when the local day changes while Home stays shown (a midnight rollover, a wake from
// sleep the next day): checked once a wall-clock minute (ensureBuilt), the worker's key check keeps it cheap.
static int stats_day = 0;			// HomeStats_localDay of the last request
static long long stats_minute = -1; // time(NULL) / 60 at the last check
static unsigned built_root = 0;		// the root Directory's serial (0 = none)
static int built_w = 0, built_h = 0;
static float built_scale = 0;

Entry* cont = NULL; // owned; NULL = no Continue (the Pick-a-game card takes its slot)
char cont_preview[MAX_PATH] = {0};
static GameInfo cont_info; // Continue's game info once GameInfo had it (asked for on rebuild; infoFor)
static bool cont_info_ready = false;
Entry* games[HOME_MAX_PINS] = {0};		   // borrowed from stack[0], valid while its serial is built_root
static bool game_plain_dir[HOME_MAX_PINS]; // a legacy pinned folder (no cue/m3u): A opens it
// The game file the ROM index lists for a pinned folder game (its folder-named cue, else m3u), "" for any other pin;
// and for Continue, its folder's game file when that is another file (Continue's m3u while the index lists the cue).
// The shelves name games by that file, so these keep a pin and Continue off the shelves (shelvesPick).
static char game_file[HOME_MAX_PINS][MAX_PATH];
static char cont_file[MAX_PATH];
int ngames = 0;
Entry* tools[HOME_MAX_PINS] = {0};
int ntools = 0;

// The Grid (Layouts > Home layout: Grid): its items in page order, placed by HomeGrid_compute in screen px. grid_sel
// is the focused item while the bar does not hold the focus; grid_prev / grid_prev_bar the look the selection
// crossfade comes from (every tile whose look changed with the move fades from that one to its new one).
HomeGrid grid = {0};
static HomeGridItem grid_items[HOMEGRID_MAX];
static int grid_sel = 0;
static int grid_prev = 0;
static bool grid_prev_bar = false;
// The shelves' candidates, copied only when HomeShelves_gen() moves (about 68 KB: kept static, never on the stack),
// and the games picked from them on each relayout, owned here (MENU's context menu copies the one it acts on).
HomeShelfCands shelf_cands = {0};
unsigned shelf_gen = 0;
HomeShelfItem shelf_items[HOMESHELF_ITEMS] = {0};
Entry* shelf_games[HOMESHELF_ITEMS] = {0};
int nshelf = 0;
Entry* most_entry = NULL;		 // owned: the Most played card's game (ROMS_PATH/top.path, when it exists)
static char most_path[MAX_PATH]; // the stats' top path the card was built from ("" none)
// What the Grid was built from beyond the rebuild's inputs: Art type, the cards shown (bit 0 This month, 1 Most played)
int built_art = -1;
static int built_cards = -1;
static unsigned built_stats = 0; // HomeStats_gen() the cards were last stamped against
// The shelves are asked for with the stats' edge (a show, a day change), and only while Home is on Grid with a shelf
// shown or no Continue, or on List or Minimal with a shelf shown (shelvesRequestIfDue): held until then, so a switch
// to one of them within the same show still asks.
static bool shelves_due = false;
// Game Tracker (This month's A, and the Most played card's whose game is gone): the Tools list's pak, looked up once
// when such a card first takes the focus, kept until Home_reset. 0 not looked up, 1 found, -1 none.
static Entry* tracker = NULL;
static int tracker_state = 0;

// The pinned tools on the bottom row (home_bar.h), placed in relayout for every layout: the layouts are built without
// them. While the bar holds the focus (bar_focus, on place bar_place) the layout keeps its own focus for the step back.
HomeBar bar = {0};
bool bar_focus = false;
int bar_place = 0;
static HomeTile bar_tile; // the focused tool as a tile (focusedTile)

// The layout as built (Layouts > Home layout; checked each frame so live LayoutPanel changes trigger a rebuild)
static int built_style = -1;
static int built_top = -1;	  // MenuTabs_topRowKept() as the layout was built
static int built_bottom = -1; // bottomRow() as the layout was built (it sizes the page)
// The Carousel: its items in row order (HomeCar_rows) and its selection, kept while the bar holds the focus (the item
// the bar was entered from, where UP or DOWN return). What the items were built from (the stats' cards, the Most
// played card's game, the shelves) is checked each frame (ensureBuilt).
HomeCarRow car_rows[HOMECAR_MAX] = {0};
int car_n = 0;
int car_sel = 0;
static HomeTile car_tile; // the focused item as a tile (focusedTile)
static int car_built_cards = -1;
bool car_snap = true;			// the next frame places the row and its caption at once (a rebuild)
Tween focus_tw = {0};			// the row's greying easing in or out as the bar takes or gives the focus
char mosaic[4][MAX_PATH] = {0}; // the All games card's pictures: the most recent games
int nmosaic = 0;
static bool pic_mine = false; // Home set the Backdrop picture's owner
bool pic_shown = false;		  // the last Home_renderPicture showed a picture
CarSlide home_slide = {0};	  // the Carousel's row and the Minimal's names: the selection's index, tweened between
HomeMinGlide min_glide = {0}; // the Minimal's held glide (minGlideStep)
bool focus_can_resume = false;

// The List (Layouts > Home layout: List, with a Continue): its rows as a Directory of Home's own for gamelist.c's List
// (the entries borrowed: Continue's, stack[0]'s and the shelves' picks), its serial apart from every Directory_new's
// (they count up from 1), so the pill snaps on a rebuild as on a new list
static Directory hl_dir;
static Array* hl_entries = NULL;
static unsigned hl_gen = 0;
static HomeTile hl_tile; // the selected row as a tile (focusedTile)
// The reason tags (the List's and the Minimal's), each word in each look made once (tagSurface): a screen shows a
// handful of words at a time, and a shelf's times recur across rows
ListTag list_tags[LIST_TAGS] = {0};
unsigned list_tags_tick = 0;

// The Minimal (Layouts > Home layout: Minimal): the List's rows (Continue or Pick a game, the pinned games, the shown
// shelves' games) as big names on the Minimal body every Minimal page shares (minimal_body.h: the band under the top
// row, the selection's line a third of the way down, the others outlined on the distance ladder), each with the List's
// tag after it. Only the names near the selection are composed (MinNames). The row's slide is the
// Carousel's (home_slide); the look (the font, the outline, the open band) is minimal_draw's.
int min_sel = 0; // the selected row, in HomeList order
MinBody min_body = {0};
MinNames min_names = {0};
MinMetrics min_m = {0};
bool min_have_m = false; // the names' fonts are there
MinOpen min_open = {0};
bool min_sprites = false; // this frame draws the names as GPU sprites (not under a context menu: as the Carousel)

static GridMotion grid_motion = {0}; // the Grid's looks crossfade and page scroll (the other layouts don't scroll)

SDL_Surface* hint_bar = NULL; // the rendered hint bar (see renderHints)
char hint_key[256] = {0};

///////////////////////////////////////
// Units and timing

// Home's scale: two thirds of the UI scale (the Brick's 2 at 3.0), so Home is one physical size on every device too.
float homeScale(void) {
	return roundf(FIXED_SCALE * 2.0f / 3.0f * 16.0f) / 16.0f;
}

// An sp for UIFont_get / Tiles_fitWordsSp / NX_SP (which scale by FIXED_SCALE) that comes out at Home's scale.
float homeSp(float sp) {
	return sp * homeScale() / FIXED_SCALE;
}

// NX_DP at Home's scale.
int homeDp(float dp) {
	return (int)(dp * homeScale() * 30.0f / 42.0f + 0.5f);
}

// Screen px per Brick px (Home's layout is in the Brick's 3x px): 2/3 on the Brick.
static float unitPx(void) {
	return homeScale() / 3.0f;
}

int px(float bpx) {
	return (int)floorf(bpx * unitPx() + 0.5f);
}

// The List with no Continue (a fresh install) draws the Carousel instead, opening on its Pick a game.
bool carousel(void) {
	return built_style == HOME_STYLE_CAROUSEL || (built_style == HOME_STYLE_LIST && !cont);
}

// The Carousel's item i as a tile: All games, a stat card, Continue (or Pick a game), a pin or a shelf game.
HomeTile carTile(int i) {
	HomeTile t = {HOME_TILE_CONTINUE, 0, {0, 0, 0, 0}};
	if (i < 0 || i >= car_n)
		return t;
	switch (car_rows[i].kind) {
	case HOMECAR_ALL:
		t.kind = HOME_TILE_ALL;
		break;
	case HOMECAR_MOST:
		t.kind = HOME_TILE_MOST;
		break;
	case HOMECAR_MONTH:
		t.kind = HOME_TILE_MONTH;
		break;
	case HOMECAR_CONTINUE:
	case HOMECAR_PICK:
		break;
	case HOMECAR_PIN:
		t.kind = HOME_TILE_GAME;
		t.ref = car_rows[i].ref;
		break;
	case HOMECAR_SHELF:
		t.kind = HOME_TILE_SHELF;
		t.ref = car_rows[i].ref;
		break;
	}
	return t;
}

static bool listMode(void) {
	return built_style == HOME_STYLE_LIST && cont;
}

static bool minimalMode(void) {
	return built_style == HOME_STYLE_MINIMAL;
}

bool gridMode(void) {
	return built_style == HOME_STYLE_GRID;
}

float currentPos(void) {
	if (min_glide.dir)
		return min_glide.pos;
	return CarSlide_pos(&home_slide);
}

static float currentScroll(void) {
	return gridMotionScroll(&grid_motion);
}

///////////////////////////////////////
// Data

bool Home_active(void) {
	// the Game Switcher's List is drawn as a game list (gamelist.c), over Home or not: Home stays as it was meanwhile
	// (was_active kept, so coming back to it is not a new show)
	if (GameSwitcher_isList())
		return false;
	bool active = stack && stack->count == 1 && MenuTabs_current() == MENU_TAB_HOME;
	// gamelist.c asks every frame (input and render), so this sees every show; main thread only
	if (active && !was_active) {
		stats_due = true;
		card_epoch++; // anything changed away from Home (a setting, the theme) is looked at again: cachedCard
	}
	was_active = active;
	return active;
}

// Home's bottom row shows with the button hints (Layouts > Button hints) and, the hints hidden, while tools are pinned:
// they live on it. ntools is the last build's.
bool bottomRow(void) {
	return MenuTabs_bottomBar() || ntools > 0;
}

bool Home_bottomRow(void) {
	return Home_active() && bottomRow();
}

bool Home_barFocused(void) {
	return Home_active() && bar_focus && bar.n > 0;
}

static void ensureBuilt(void);

const HomeTile* focusedTile(void) {
	if (bar_focus) { // the bar's tool; "+N" is no item (MENU then opens THIS PAGE alone)
		int t = HomeBar_tool(&bar, bar_place);
		if (t < 0 || t >= ntools)
			return NULL;
		bar_tile = (HomeTile){HOME_TILE_TOOL, t, {0, 0, 0, 0}};
		return &bar_tile;
	}
	if (listMode() || minimalMode()) { // the selected row: Continue (or Pick a game), a pin or a shelf game
		HomeListItem it = HomeList_item(minimalMode() ? min_sel : hl_dir.selected, ngames, nshelf);
		HomeTileKind kind = it.kind == HOMELIST_GAME	? HOME_TILE_GAME
							: it.kind == HOMELIST_SHELF ? HOME_TILE_SHELF
														: HOME_TILE_CONTINUE;
		hl_tile = (HomeTile){kind, it.ref, {0, 0, 0, 0}};
		return &hl_tile;
	}
	if (carousel()) { // the row's selected item
		car_tile = carTile(car_sel);
		return &car_tile;
	}
	if (grid_sel >= 0 && grid_sel < grid.n)
		return &grid.tiles[grid_sel];
	return NULL;
}

// A tile's entry: Continue's, a pin's, a tool's, a shelf game's, the Most played card's game; NULL for Pick a game and
// This month (MENU then opens THIS PAGE alone).
Entry* tileEntry(const HomeTile* t) {
	if (!t)
		return NULL;
	switch (t->kind) {
	case HOME_TILE_CONTINUE:
		return cont;
	case HOME_TILE_GAME:
		return t->ref >= 0 && t->ref < ngames ? games[t->ref] : NULL;
	case HOME_TILE_TOOL:
		return t->ref >= 0 && t->ref < ntools ? tools[t->ref] : NULL;
	case HOME_TILE_SHELF:
		return t->ref >= 0 && t->ref < nshelf ? shelf_games[t->ref] : NULL;
	case HOME_TILE_MOST:
		return most_entry;
	case HOME_TILE_MONTH:
	case HOME_TILE_ALL:
		return NULL;
	}
	return NULL;
}

// The Carousel's item i's game: Continue's, a pin's, a shelf game's; NULL for the cards and Pick a game.
Entry* carEntry(int i) {
	HomeTile t = carTile(i);
	return t.kind == HOME_TILE_MOST ? NULL : tileEntry(&t);
}

bool plainDir(const HomeTile* t) {
	return t && t->kind == HOME_TILE_GAME && t->ref >= 0 && t->ref < ngames && game_plain_dir[t->ref];
}

// The focus held across a layout change (Home_holdFocus): the item the new layout lands on (rebuild).
static bool held_valid = false;
static HomeTile held;
static char held_path[MAX_PATH]; // a held shelf game's path: its ref is an index into picks that are made again

void Home_holdFocus(void) {
	if (!Home_active())
		return;
	ensureBuilt(); // the last change's layout first (it lands on what was held then)
	held_valid = false;
	const HomeTile* t = focusedTile();
	if (t) {
		held = *t;
		Entry* e = tileEntry(t);
		snprintf(held_path, sizeof(held_path), "%s", e ? e->path : "");
		held_valid = true;
	}
}

// The Grid's item for (kind, ref), a shelf game by its path (path, its ref meaning nothing once the shelves are picked
// again); -1 when it is gone.
static int gridFind(HomeTileKind kind, int ref, const char* path) {
	if (kind != HOME_TILE_SHELF)
		return HomeGrid_find(&grid, kind, ref);
	for (int i = 0; i < nshelf; i++)
		if (path && path[0] && shelf_games[i] && exactMatch(shelf_games[i]->path, path))
			return HomeGrid_find(&grid, HOME_TILE_SHELF, i);
	return -1;
}

// The List's and the Minimal's row of a tile: Continue (or Pick a game) 0, the pinned game's row, a shelf game's by
// its path (as gridFind); -1 when it isn't on the rows.
static int listRowOf(HomeTileKind kind, int ref, const char* path) {
	if (kind == HOME_TILE_CONTINUE)
		return 0;
	int n = HomeList_count(ngames, nshelf);
	for (int i = 1; i < n; i++) {
		HomeListItem it = HomeList_item(i, ngames, nshelf);
		if (kind == HOME_TILE_GAME && it.kind == HOMELIST_GAME && it.ref == ref)
			return i;
		if (kind == HOME_TILE_SHELF && it.kind == HOMELIST_SHELF && path && path[0] && shelf_games[it.ref] &&
			exactMatch(shelf_games[it.ref]->path, path))
			return i;
	}
	return -1;
}

Entry* Home_focusedEntry(void) {
	if (!Home_active())
		return NULL;
	ensureBuilt(); // the pins are borrowed from stack[0]: never hand out one from a replaced list
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	// a shelf game or the Most played card's game whose file went since it was picked: none (Y launches nothing)
	if (e && (t->kind == HOME_TILE_SHELF || t->kind == HOME_TILE_MOST) && !exists(e->path))
		return NULL;
	return e;
}

int Home_focusWindow(Entry** out, int max_out, int radius) {
	if (!Home_active() || !out || max_out <= 0)
		return 0;
	ensureBuilt();
	if (bar_focus || minimalMode())
		return 0;

	int sel = 0, count = 0;
	bool is_list = listMode();
	bool is_car = !is_list && carousel();
	if (is_list) {
		sel = hl_dir.selected;
		count = hl_dir.entries ? hl_dir.entries->count : 0;
	} else if (is_car) {
		sel = car_sel;
		count = car_n;
	} else {
		sel = grid_sel;
		count = grid.n;
	}

	int cap = max_out > 8 ? 8 : max_out;
	int order[8];
	int no = AutoArt_neighborOrder(sel, count, radius, order, cap);
	int n = 0;
	for (int k = 0; k < no && n < cap; k++) {
		int idx = order[k];
		Entry* e = NULL;
		if (is_list) {
			e = hl_dir.entries->items[idx];
		} else if (is_car) {
			e = carEntry(idx);
		} else if (idx >= 0 && idx < grid.n) {
			const HomeTile* t = &grid.tiles[idx];
			e = (t->kind == HOME_TILE_MOST) ? NULL : tileEntry(t);
		}
		if (!e) {
			if (k == 0)
				return 0; // focused item isn't a game (stat card, Pick a game, All games)
			continue;
		}
		out[n++] = e;
	}
	return n;
}

// Game Tracker's pak (This month's A): the Tools list read once (a directory walk), only when a card that opens it
// takes the focus.
Entry* gameTracker(void) {
	if (tracker_state == 0) {
		tracker_state = -1;
		Array* list = getTools();
		for (int i = 0; list && i < list->count; i++) {
			Entry* e = list->items[i];
			if (e->type == ENTRY_PAK && suffixMatch("/Game Tracker.pak", e->path)) {
				Array_remove(list, e);
				tracker = e;
				tracker_state = 1;
				break;
			}
		}
		if (list)
			EntryArray_free(list);
	}
	return tracker;
}

static void trackerFree(void) {
	if (tracker)
		Entry_free(tracker);
	tracker = NULL;
	tracker_state = 0;
}

// The Most played card's game is gone: the stats name one (most_path) whose file isn't there. Not while they are
// pending: the card then has no game yet and A does nothing.
static bool mostGone(void) {
	return most_path[0] && !most_entry;
}

// A card whose A opens Game Tracker: This month, and the Most played card whose game is gone.
bool opensTracker(const HomeTile* t) {
	return t && (t->kind == HOME_TILE_MONTH || (t->kind == HOME_TILE_MOST && mostGone()));
}

// The focused game's resume state for the hint (readyResume stats the SD card: once per focus change).
void readyFocus(void) {
	const HomeTile* t = focusedTile();
	if (!bar_focus && opensTracker(t))
		gameTracker();
	Entry* e = tileEntry(t);
	focus_can_resume = false;
	if (!e || e->type == ENTRY_PAK || plainDir(t))
		return;
	readyResume(e);
	focus_can_resume = resume.can_resume;
}

// The tab "Pick a game" opens (MenuTabs_pickGameTab): Consoles, else Games; MENU_TAB_COUNT for none.
MenuTabId pickGameTab(void) {
	return MenuTabs_pickGameTab(MenuTabs_isVisible(MENU_TAB_CONSOLES), MenuTabs_isVisible(MENU_TAB_GAMES));
}

// Whether X resumes the focused item: a game (Continue or a pin) with a save state while A starts fresh (Settings >
// System > A resumes off), as the Game Switcher's X; while A resumes X does nothing here (A is the resume).
bool xResumes(const HomeTile* t) {
	return t && t->kind != HOME_TILE_TOOL && !plainDir(t) && focus_can_resume && !CFG_getAResumes();
}

// The latest stats, copied from the worker only when it published (HomeStats_gen): read several times a frame.
static HomeStats stats_seen;
static unsigned stats_seen_gen = 0;
static bool stats_seen_valid = false;

bool currentStats(HomeStats* st) {
	unsigned g = HomeStats_gen();
	if (!stats_seen_valid || g != stats_seen_gen) {
		stats_seen_gen = g;
		stats_seen_valid = true;
		memset(&stats_seen, 0, sizeof(stats_seen));
		if (!HomeStats_get(&stats_seen))
			stats_seen.ready = false;
	}
	*st = stats_seen;
	return st->ready;
}

// The List's rows on the frame's body under the top row (gamelist.c draws them): the window kept on the selection for
// the rows that now fit.
static void listRelayout(void) {
	int n = hl_entries ? hl_entries->count : 0;
	hl_dir.selected = ListWindow_reload(n, GameList_homeRows(), hl_dir.selected, &hl_dir.start,
										&hl_dir.end);
	gridMotionSnap(&grid_motion, 0);
}

// The shelves' games for this build: each shown shelf's picks (Continue, the pins and, for Not started, the recents
// left out; a folder game also by the file the ROM index lists for it, game_file / cont_file), as entries of their
// own. A game whose file is gone (a cached result while the ROM index is rebuilt) is
// left out: the shelf is one short until the worker runs again.
static void shelvesPick(void) {
	for (int i = 0; i < nshelf; i++)
		Entry_free(shelf_games[i]);
	nshelf = 0;
	const char* exclude[2 + 2 * HOME_MAX_PINS];
	int nexclude = 0;
	if (cont)
		exclude[nexclude++] = cont->path;
	if (cont_file[0])
		exclude[nexclude++] = cont_file;
	for (int i = 0; i < ngames; i++) {
		exclude[nexclude++] = games[i]->path;
		if (game_file[i][0]) // a folder game is pinned as its folder; the shelves list its file
			exclude[nexclude++] = game_file[i];
	}
	static char recent_paths[MAX_RECENTS][MAX_PATH]; // the stored form is under SDCARD_PATH: the shelves' are full
	const char* recent[MAX_RECENTS];
	int nrecent = 0;
	for (int i = 0; i < Recents_count() && nrecent < MAX_RECENTS; i++) {
		Recent* r = Recents_at(i);
		if (!r || !r->path)
			continue;
		snprintf(recent_paths[nrecent], MAX_PATH, "%s%s", SDCARD_PATH, r->path);
		recent[nrecent] = recent_paths[nrecent];
		nrecent++;
	}
	bool shown[HOME_SHELF_COUNT];
	for (int s = 0; s < HOME_SHELF_COUNT; s++)
		shown[s] = CFG_getHomeShelf(s);
	HomeShelfItem picked[HOMESHELF_ITEMS];
	int n = HomeShelves_pick(&shelf_cands, exclude, nexclude, recent, nrecent, shown, picked);
	for (int i = 0; i < n; i++) {
		const HomeShelfGame* g = HomeShelves_game(&shelf_cands, picked[i]);
		if (!g || !exists((char*)g->path))
			continue;
		Entry* e = Entry_newNamed(g->path, ENTRY_ROM, g->name);
		if (!e)
			continue;
		shelf_items[nshelf] = picked[i];
		shelf_games[nshelf++] = e;
	}
}

static void shelvesFree(void) {
	for (int i = 0; i < nshelf; i++)
		Entry_free(shelf_games[i]);
	nshelf = 0;
}

// The worker's latest shelves, copied once per result (the Grid and the List pick from the copy).
static void shelvesSync(void) {
	if (HomeShelves_gen() != shelf_gen) {
		shelf_gen = HomeShelves_gen();
		HomeShelves_get(&shelf_cands);
	}
}

// The List's rows: Continue, the pinned games, then the shown shelves' games (home_list_layout.c's order; the tools
// are on the bottom row). Home_reset puts the selection back on Continue; any other rebuild keeps it on its row
// (clamped).
static void listBuild(bool to_continue) {
	if (!hl_entries)
		hl_entries = Array_new();
	if (!hl_entries)
		return;
	// the shelf entries are made again: the rows refilled right after, never read between
	hl_entries->count = 0;
	shelvesSync();
	shelvesPick();
	int n = HomeList_count(ngames, nshelf);
	for (int i = 0; i < n; i++) {
		HomeListItem it = HomeList_item(i, ngames, nshelf);
		Array_push(hl_entries, it.kind == HOMELIST_CONTINUE ? cont
							   : it.kind == HOMELIST_GAME	? games[it.ref]
															: shelf_games[it.ref]);
	}
	Directory* root = stack->items[0];
	hl_dir.path = root->path;
	hl_dir.name = root->name;
	hl_dir.entries = hl_entries;
	hl_dir.serial = 0x80000000u | (++hl_gen & 0x7FFFFFFFu);
	hl_dir.selected = to_continue ? 0 : HomeList_clampSel(hl_dir.selected, ngames, nshelf);
}

// The cards the Grid shows (bit 0 This month, bit 1 Most played): with Continue and Layouts > Home > Stats on; Most
// played also while the stats are pending (so a return from a game never moves the pins), gone once they say nothing
// was played this month.
static int gridCards(const HomeStats* st) {
	if (!CFG_getHomeStats() || !cont)
		return 0;
	return 1 | (st->ready && st->ntop == 0 ? 0 : 2);
}

// The stats' top game as the play log names it: under ROMS_PATH, "" before the stats or with nothing played.
static const char* statsTopPath(const HomeStats* st) {
	return st->ready && st->ntop > 0 ? st->top[0].path : "";
}

// The Most played card's game: the play log's path joined to ROMS_PATH (a disc mapped to its game's m3u), while the
// file is there.
static void mostBuild(const char* rel) {
	if (most_entry && strcmp(rel, most_path) == 0)
		return;
	if (most_entry)
		Entry_free(most_entry);
	most_entry = NULL;
	snprintf(most_path, sizeof(most_path), "%s", rel);
	if (!rel[0])
		return;
	char full[MAX_PATH], m3u[MAX_PATH];
	snprintf(full, sizeof(full), "%s/%s", ROMS_PATH, rel);
	// the log names a multi-disc game by the disc played: the card is the game (MENU pins it, its art keyed by it)
	if (hasM3u(full, m3u))
		snprintf(full, sizeof(full), "%s", m3u);
	if (exists(full))
		most_entry = Entry_new(full, ENTRY_ROM);
}

// The Carousel's stat cards (bit 0 This month, bit 1 Most played): with Continue and Layouts > Home > Stats on; Most
// played once the stats name its game and its time this month.
static int carCards(const HomeStats* st) {
	if (!CFG_getHomeStats() || !cont)
		return 0;
	return 1 | (st->ready && st->ntop > 0 && st->top[0].seconds > 0 ? 2 : 0);
}

// The Carousel's item for (kind, ref), a shelf game by its path (as gridFind); -1 when it is gone.
static int carFind(HomeTileKind kind, int ref, const char* path) {
	for (int i = 0; i < car_n; i++) {
		HomeTile t = carTile(i);
		if (t.kind != kind || (kind == HOME_TILE_GAME && t.ref != ref))
			continue;
		if (kind == HOME_TILE_SHELF &&
			!(path && path[0] && shelf_games[t.ref] && exactMatch(shelf_games[t.ref]->path, path)))
			continue;
		return i;
	}
	return -1;
}

static void mosaicAdd(const char* path) {
	for (int i = 0; i < nmosaic; i++)
		if (exactMatch(mosaic[i], path))
			return;
	if (nmosaic < 4)
		snprintf(mosaic[nmosaic++], MAX_PATH, "%s", path);
}

// The All games card's pictures: the most recently played games, then the pinned games and the shelves' games, to
// four (no add date to take the newest by).
static void mosaicBuild(void) {
	nmosaic = 0;
	char path[MAX_PATH];
	for (int i = 0; i < Recents_count() && nmosaic < 4; i++) {
		Recent* r = Recents_at(i);
		if (!r || !r->path)
			continue;
		snprintf(path, sizeof(path), "%s%s", SDCARD_PATH, r->path); // the stored form is under SDCARD_PATH
		mosaicAdd(path);
	}
	for (int i = 0; i < ngames && nmosaic < 4; i++)
		if (!game_plain_dir[i])
			mosaicAdd(games[i]->path);
	for (int i = 0; i < nshelf && nmosaic < 4; i++)
		mosaicAdd(shelf_games[i]->path);
}

// The Carousel's items for this build's data (the shelves, the stats' cards, the Most played card's game). The
// selection stays on its item (a shelf game by its path), else (or to_initial) it goes to Continue / Pick a game; an
// item kept at another index takes the row's position and its lit look along, so nothing slides.
static void carBuild(bool to_initial) {
	HomeTile was = carTile(car_sel);
	char path[MAX_PATH] = "";
	if (was.kind == HOME_TILE_SHELF && was.ref < nshelf && shelf_games[was.ref])
		snprintf(path, sizeof(path), "%s", shelf_games[was.ref]->path);
	bool had = car_n > 0 && !to_initial;
	int old_sel = car_sel;
	shelvesSync();
	HomeStats st;
	currentStats(&st);
	shelvesPick();
	mostBuild(statsTopPath(&st));
	int cards = carCards(&st);
	HomeCarIn in = {CFG_getHomeStats(), cont != NULL, (cards & 2) != 0, ngames, nshelf};
	car_n = HomeCar_rows(&in, car_rows, HOMECAR_MAX);
	car_built_cards = cards;
	mosaicBuild();
	int at = had ? carFind(was.kind, was.ref, path) : -1;
	car_sel = at >= 0 ? at : HomeCar_initial(car_rows, car_n);
	if (at >= 0 && at != old_sel) {
		float d = (float)(at - old_sel);
		home_slide.from += d;
		home_slide.to += d;
	}
	carRebuilt(at, old_sel);
}

// The Carousel's row placed at once on its selection (a rebuild: no slide, no glide).
static void carRelayout(void) {
	CarSlide_to(&home_slide, (float)car_sel, true);
	gridMotionSnap(&grid_motion, 0);
	car_snap = true;
}

// Set by ensureBuilt around a relayout for new data or a setting (gridRelayout keeps a motion under way then).
static bool grid_data_relayout = false;

// The scroll that shows the focused row, set at once (a rebuild doesn't animate); a bar tool keeps the scroll there was.
static void gridSnapScroll(void) {
	if (!bar_focus)
		grid_motion.to = HomeGrid_scrollFor(&grid, grid_sel);
	else if (grid_motion.to > grid.scroll_end)
		grid_motion.to = grid.scroll_end;
	if (grid_motion.to < 0)
		grid_motion.to = 0;
	grid_motion.from = grid_motion.to;
	grid_motion.scroll.active = false;
}

// The Grid's items in page order (Continue or Pick a game, the cards, the pins, the shelves' games) placed on its units;
// the focus stays on the item it was on (a shelf game by its path), else its index is clamped. For new data or a
// setting (grid_data_relayout) with the focus where it was: a crossfade under way runs on, and the page stays where it
// is while the focused tile didn't move (rows appended under it; clamped to the new end), else a scroll under way
// turns to the new target. Otherwise the scroll is set at once.
static void gridRelayout(void) {
	int old_sel = grid_sel;
	HomeTileKind kind = HOME_TILE_CONTINUE;
	int ref = 0;
	char path[MAX_PATH] = "";
	HomeRect old_r = {0, 0, 0, 0};
	if (grid_sel >= 0 && grid_sel < grid.n) {
		old_r = grid.tiles[grid_sel].r;
		kind = grid.tiles[grid_sel].kind;
		ref = grid.tiles[grid_sel].ref;
		if (kind == HOME_TILE_SHELF && ref >= 0 && ref < nshelf)
			snprintf(path, sizeof(path), "%s", shelf_games[ref]->path);
	}
	shelvesSync();
	HomeStats st;
	currentStats(&st);
	shelvesPick();
	mostBuild(statsTopPath(&st));
	int cards = gridCards(&st), n = 0;
	grid_items[n++] = (HomeGridItem){HOME_TILE_CONTINUE, 0};
	if (cards & 1)
		grid_items[n++] = (HomeGridItem){HOME_TILE_MONTH, 0};
	if (cards & 2)
		grid_items[n++] = (HomeGridItem){HOME_TILE_MOST, 0};
	for (int i = 0; i < ngames && n < HOMEGRID_MAX; i++)
		grid_items[n++] = (HomeGridItem){HOME_TILE_GAME, i};
	for (int i = 0; i < nshelf && n < HOMEGRID_MAX; i++)
		grid_items[n++] = (HomeGridItem){HOME_TILE_SHELF, i};
	built_art = CFG_getHomeGridArt();
	built_cards = cards;
	UILayoutProfile prof = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME));
	HomeGridFrame f = {screen->w, screen->h, pxPerDp(), pxPerSp(), Home_edgePx(), BAR_HEIGHT,
					   bottomRow() ? BAR_HEIGHT : 0, prof.small_screen, built_art == HOME_GRID_ART_LANDSCAPE, false,
					   !MenuTabs_topRowKept()};
	HomeGrid_compute(&f, grid_items, n, &grid);
	int at = gridFind(kind, ref, path);
	if (at >= 0)
		grid_sel = at;
	else if (grid_sel > grid.n - 1)
		grid_sel = grid.n - 1;
	if (grid_sel < 0)
		grid_sel = 0;
	bool keep = grid_data_relayout && grid_sel == old_sel;
	if (!keep || grid_prev >= grid.n) {
		grid_prev = grid_sel;
		grid_prev_bar = bar_focus;
		grid_motion.look.active = false;
	}
	HomeRect nr = grid.n > 0 ? grid.tiles[grid_sel].r : old_r;
	bool same_place = fabsf(nr.x - old_r.x) < 0.5f && fabsf(nr.y - old_r.y) < 0.5f && fabsf(nr.w - old_r.w) < 0.5f &&
					  fabsf(nr.h - old_r.h) < 0.5f;
	if (keep && same_place) {
		float end = grid.scroll_end > 0 ? grid.scroll_end : 0;
		if (grid_motion.to > end)
			grid_motion.to = end;
		if (!grid_motion.scroll.active)
			grid_motion.from = grid_motion.to;
		return;
	}
	if (keep && grid_motion.scroll.active && !bar_focus) {
		float target = HomeGrid_scrollFor(&grid, grid_sel);
		if (fabsf(target - grid_motion.to) >= 0.5f) { // the row moved: on from where the page is now
			grid_motion.from = currentScroll();
			grid_motion.to = target;
			tweenStart(&grid_motion.scroll);
			if (!grid_motion.scroll.active)
				grid_motion.from = grid_motion.to;
		}
		return;
	}
	gridSnapScroll();
}

// The names' fonts fetched again from the body's sizes: each Minimal frame and each input-side use starts here, since
// the font cache may close a size another page evicted (the same pointer comes back while it stays cached).
bool minFonts(void) {
	min_have_m = MinDraw_metricsFor(&min_body, &min_m);
	return min_have_m;
}

// The Minimal's body on this screen and bottom row, the selection kept in range and the names snapped to it; the names
// composed again on the next draw (their rows may hold other games now).
static void minRelayout(void) {
	MinBody_compute(screen->w, screen->h, pxPerDp(),
					UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).minimal_name_dp,
					MenuTabs_topRowKept() ? BAR_HEIGHT : 0, bottomRow() ? BAR_HEIGHT : 0, &min_body);
	minFonts();
	min_sel = HomeList_clampSel(min_sel, ngames, nshelf);
	CarSlide_to(&home_slide, (float)min_sel, true);
	min_glide.dir = 0;
	grid_motion.from = grid_motion.to = 0; // the Grid's scroll stays with it: the Minimal doesn't scroll
	grid_motion.scroll.active = false;
	MinNames_clear(&min_names);
}

// The geometry for this screen; the focus kept in range, the scroll kept, clamped (no tween across it).
static void relayout(void) {
	card_epoch++;
	HomeBar_compute(screen->w, screen->h, BAR_HEIGHT, pxPerDp(), Home_edgePx(), ntools, &bar);
	if (bar.n == 0)
		bar_focus = false;
	else if (bar_place > bar.n - 1)
		bar_place = bar.n - 1;
	if (minimalMode()) {
		minRelayout();
		return;
	}
	if (listMode()) {
		listRelayout();
		return;
	}
	if (carousel()) {
		carRelayout();
		return;
	}
	gridRelayout();
}

static void rebuild(void) {
	if (!screen || !stack || stack->count < 1)
		return;
	bool reset = need_rebuild;
	need_rebuild = false;
	if (reset) {
		bar_focus = false;
		grid_sel = 0;
		car_n = 0; // back on Continue / Pick a game
		trackerFree();
	}
	built_root = ((Directory*)stack->items[0])->serial;
	built_w = screen->w;
	built_h = screen->h;
	built_scale = homeScale();
	built_style = CFG_getHomeStyle();

	if (cont)
		Entry_free(cont);
	cont = Home_continueEntry();
	cont_preview[0] = '\0';
	cont_file[0] = '\0';
	if (cont) { // a folder game's file, when Continue is its other one (the m3u beside a cue)
		char dir[MAX_PATH];
		snprintf(dir, sizeof(dir), "%s", cont->path);
		char* slash = strrchr(dir, '/');
		if (slash) {
			*slash = '\0';
			if (!dirGameFile(dir, cont_file) || exactMatch(cont_file, cont->path))
				cont_file[0] = '\0';
		}
	}
	cont_info_ready = false;
	if (cont) {
		readyResume(cont);
		if (resume.can_resume && resume.has_preview)
			snprintf(cont_preview, sizeof(cont_preview), "%s", resume.preview_path);
		// Continue's info asked for once here, ahead of the focused pin's (GameInfo serves the latest request): its
		// card then only polls while that answer is on the way (infoFor)
		if (GameInfo_pageShows(INFO_PAGE_HOME) && GameInfo_get(cont->path, &cont_info))
			cont_info_ready = true;
	}

	// games (ROMs, folder games, legacy folders) and tools, each in stored order; a missing tool and the Continue game
	// are skipped (both stay pinned)
	Directory* root = stack->items[0];
	ngames = ntools = 0;
	for (int i = 0; i < root->entries->count; i++) {
		Entry* e = root->entries->items[i];
		if (e->type == ENTRY_PAK) {
			if (ntools < HOME_MAX_PINS && exists(e->path))
				tools[ntools++] = e;
			continue;
		}
		if (ngames >= HOME_MAX_PINS || (cont && exactMatch(e->path, cont->path)))
			continue;
		game_plain_dir[ngames] = e->type == ENTRY_DIR && !canPinEntry(e);
		if (e->type != ENTRY_DIR || game_plain_dir[ngames] || !dirGameFile(e->path, game_file[ngames]))
			game_file[ngames][0] = '\0';
		games[ngames++] = e;
	}
	built_top = MenuTabs_topRowKept();
	built_bottom = bottomRow(); // the tools first: they keep the row
	if (listMode())
		listBuild(reset);
	// the Minimal's rows are the List's; Home_reset puts the selection back on Continue, any other rebuild keeps it on
	// its row
	if (minimalMode()) {
		shelvesSync();
		shelvesPick();
		min_sel = reset ? 0 : HomeList_clampSel(min_sel, ngames, nshelf);
	}
	if (carousel())
		carBuild(reset);
	// a layout change (the Layout panel) lands on the item the old layout had focused: the rows and the row's item
	// before their geometry (which clamps them), the Grid's tile once its tiles are placed; a tool on the bar, on its
	// place once the bar is placed (a tool behind "+N" lands there)
	bool hold = held_valid && !reset;
	held_valid = false;
	int held_tool = -1;
	if (hold && held.kind == HOME_TILE_TOOL) {
		held_tool = held.ref;
		hold = false;
	}
	if (hold && (listMode() || minimalMode())) {
		int row = listRowOf(held.kind, held.ref, held_path);
		if (row < 0)
			row = 0;
		if (listMode())
			hl_dir.selected = row;
		else
			min_sel = row;
	} else if (hold && carousel()) {
		int at = carFind(held.kind, held.ref, held_path);
		if (at >= 0)
			car_sel = at;
	}
	relayout();
	if (held_tool >= 0 && bar.n > 0) {
		bar_focus = true;
		bar_place = HomeBar_placeOf(&bar, held_tool);
	}
	if (hold && gridMode()) {
		int at = gridFind(held.kind, held.ref, held_path);
		if (at >= 0) {
			grid_sel = grid_prev = at;
			gridSnapScroll();
		}
	}
	// the card cache is kept: each card's key carries a stamp of everything it shows (cardStamp), so a changed pin or
	// Continue recomposes on its own, and a card unchanged since the last visit is blitted without being composed again
	readyFocus();
}

// The focused item as readyFocus reads it: the bar's place, the tile's kind and ref (a shelf game by its path alone, its
// ref being an index into picks made again) and its entry's path.
static Uint32 focusIdent(void) {
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	int v[4] = {bar_focus ? 1 + bar_place : 0, t ? (int)t->kind : -1,
				t && t->kind != HOME_TILE_SHELF ? t->ref : 0, mostGone()};
	return View_fnvStr(View_fnv(2166136261u, v, sizeof(v)), e && e->path ? e->path : "");
}

// New shelves on List or Minimal: the rows again, the focus kept on its item (a shelf game by its path, else its row
// clamped). The shelves only ever append after the pins, so Continue and the pins never move.
static void listDataRelayout(void) {
	held_valid = false; // spent, as the Grid's: a later rebuild doesn't land on it
	Uint32 was = focusIdent();
	int* sel = minimalMode() ? &min_sel : &hl_dir.selected;
	HomeListItem it = HomeList_item(*sel, ngames, nshelf);
	HomeTileKind kind = it.kind == HOMELIST_GAME	? HOME_TILE_GAME
						: it.kind == HOMELIST_SHELF ? HOME_TILE_SHELF
													: HOME_TILE_CONTINUE;
	char path[MAX_PATH] = "";
	if (it.kind == HOMELIST_SHELF && it.ref < nshelf && shelf_games[it.ref])
		snprintf(path, sizeof(path), "%s", shelf_games[it.ref]->path);
	int old = *sel;
	if (minimalMode()) {
		shelvesSync();
		shelvesPick();
	} else {
		listBuild(false);
	}
	int row = listRowOf(kind, it.ref, path);
	*sel = row >= 0 ? row : HomeList_clampSel(old, ngames, nshelf);
	if (minimalMode())
		minRelayout();
	else
		listRelayout();
	if (focusIdent() != was) // the resume state is read again only for another item
		readyFocus();
}

static bool anyShelfShown(void) {
	for (int s = 0; s < HOME_SHELF_COUNT; s++)
		if (CFG_getHomeShelf(s))
			return true;
	return false;
}

// The shelves asked for once due, on Grid or List with a shelf shown or no Continue (Pick a game's "N games ready"
// counts the library from their result; the pick then takes nothing from a hidden shelf; a List with no Continue
// draws the Carousel), on the Carousel always (its All games card counts the library too), or on Minimal with a shelf
// shown. Before a rebuild (Continue as last built: the result's cached copy is there for the build) and after it
// (Continue as built now).
static void shelvesRequestIfDue(void) {
	int style = CFG_getHomeStyle();
	bool wanted = style == HOME_STYLE_CAROUSEL ||
				  ((style == HOME_STYLE_GRID || style == HOME_STYLE_LIST) && (anyShelfShown() || !cont)) ||
				  (style == HOME_STYLE_MINIMAL && anyShelfShown());
	if (shelves_due && wanted) {
		shelves_due = false;
		HomeShelves_request();
	}
}

static void ensureBuilt(void) {
	if (!screen || frame_held || !Home_active())
		return;
	long long minute = (long long)time(NULL) / 60;
	if (minute != stats_minute) { // the wall clock: it moves on across a sleep too
		stats_minute = minute;
		if (HomeStats_localDay(minute * 60) != stats_day)
			stats_due = true;
	}
	if (stats_due) {
		stats_due = false;
		stats_day = HomeStats_localDay(minute * 60);
		stats_wanted = true;
		shelves_due = true;
	}
	int style = CFG_getHomeStyle();
	// Home's own inputs only: a reset, the root list (the pins are borrowed from it) and the screen. Not the tab
	// generation: stepping tabs alone changes nothing Home shows.
	if (need_rebuild || built_root != ((Directory*)stack->items[0])->serial || built_w != screen->w ||
		built_h != screen->h || built_scale != homeScale() || built_style != style ||
		built_top != (int)MenuTabs_topRowKept() || built_bottom != (int)bottomRow()) {
		rebuild();
		if (stats_wanted && !((style == HOME_STYLE_LIST && cont) || style == HOME_STYLE_MINIMAL)) {
			stats_wanted = false;
			if (CFG_getHomeStats()) // hidden, no stat card is drawn: nothing to count
				HomeStats_request();
		}
		shelvesRequestIfDue();
		return;
	}
	if (stats_wanted && !((style == HOME_STYLE_LIST && cont) || style == HOME_STYLE_MINIMAL)) {
		stats_wanted = false;
		if (CFG_getHomeStats()) // hidden, no stat card is drawn: nothing to count
			HomeStats_request();
	}
	shelvesRequestIfDue();
	if (gridMode()) {
		// new shelves (copied only when the worker published), Art type, the cards shown or the Most played card's
		// game: the items again, the focus kept
		HomeStats st;
		currentStats(&st);
		// the cards read the stats when composed: a new result is looked at again (stampEpoch)
		if (HomeStats_gen() != built_stats) {
			built_stats = HomeStats_gen();
			card_epoch++;
		}
		if (HomeShelves_gen() != shelf_gen || built_art != CFG_getHomeGridArt() || built_cards != gridCards(&st) ||
			strcmp(statsTopPath(&st), most_path) != 0) {
			// relaid out in place, the focus kept by identity: a hold taken for it (the Layout panel's Art type) is
			// spent, so a later rebuild doesn't land on it
			held_valid = false;
			Uint32 was = focusIdent();
			grid_data_relayout = true;
			relayout();
			grid_data_relayout = false;
			if (focusIdent() != was) // the resume state is read again only for another item (a stat or two)
				readyFocus();
		}
		return;
	}
	if (listMode() || minimalMode()) { // new shelves append their rows
		if (HomeShelves_gen() != shelf_gen)
			listDataRelayout();
		return;
	}
	// the Carousel: new shelves, the stat cards shown or the Most played card's game: the items again, the selection
	// kept on its item; a card reads the stats when composed (stampEpoch)
	HomeStats st;
	currentStats(&st);
	if (HomeStats_gen() != built_stats) {
		built_stats = HomeStats_gen();
		card_epoch++;
	}
	if (HomeShelves_gen() != shelf_gen || car_built_cards != carCards(&st) || strcmp(statsTopPath(&st), most_path) != 0) {
		held_valid = false; // spent, as the Grid's: a later rebuild doesn't land on it
		Uint32 was = focusIdent();
		carBuild(false);
		card_epoch++;
		if (focusIdent() != was)
			readyFocus();
	}
}

void Home_reset(void) {
	need_rebuild = true;
}

void Home_frameHold(bool hold) {
	frame_held = false;
	if (hold)
		ensureBuilt(); // the frame's one update: new shelves land here, before anything reads the List
	frame_held = hold;
}

void Home_quit(void) {
	MinNames_clear(&min_names);
	MinOpen_free(&min_open);
	if (cont)
		Entry_free(cont);
	cont = NULL;
	cont_info_ready = false;
	ngames = ntools = 0;
	shelvesFree();
	if (most_entry)
		Entry_free(most_entry);
	most_entry = NULL;
	most_path[0] = '\0';
	grid.n = 0;
	trackerFree();
	if (hl_entries)
		Array_free(hl_entries); // the list only: its entries are borrowed
	hl_entries = NULL;
	hl_dir.entries = NULL;
	for (int i = 0; i < LIST_TAGS; i++) {
		GFX_freeSurfaceAndTexture(list_tags[i].s);
		list_tags[i].s = NULL;
	}
	if (hint_bar)
		SDL_FreeSurface(hint_bar);
	hint_bar = NULL;
	hint_key[0] = '\0';
	hintsSurfacesFree();
	gridSurfacesFree();
	pickArtFree();
	cardCacheClear();
	carSurfacesFree();
	if (pic_mine)
		CarPicture_set(NULL, 0);
	pic_mine = pic_shown = false;
	car_n = 0;
	need_rebuild = true;
}

///////////////////////////////////////
// Game info

// A lookup a card's stamp read was still on its way (GameInfo, HomeArt): the card is looked at again next frame
// instead of keeping its stamp (cachedCard).
bool stamp_waiting = false;

// The game's info as Home shows it (Layouts > Home > INFO: the play time and the achievements each dropped while
// hidden), false while GameInfo hasn't got it yet (queued then) or with both hidden. Continue's is kept once it came
// (asked for on rebuild), so its card doesn't ask GameInfo again.
bool infoFor(const char* path, GameInfo* out) {
	if (!path || !GameInfo_pageShows(INFO_PAGE_HOME))
		return false;
	bool is_cont = cont && path == cont->path;
	if (is_cont && cont_info_ready) {
		*out = cont_info;
	} else {
		if (!GameInfo_get(path, out)) {
			stamp_waiting = true;
			return false;
		}
		if (is_cont) {
			cont_info = *out;
			cont_info_ready = true;
		}
	}
	GameInfo_forPage(INFO_PAGE_HOME, out);
	return true;
}

// infoFor for a caption made ahead (a neighbour's): asked behind the selection's request (GameInfo_prefetch), never
// displacing it; false while it isn't there yet.
bool infoAhead(const char* path, GameInfo* out) {
	if (!path || !GameInfo_pageShows(INFO_PAGE_HOME))
		return false;
	if (cont && path == cont->path && cont_info_ready)
		*out = cont_info;
	else if (!GameInfo_prefetch(path, out))
		return false;
	GameInfo_forPage(INFO_PAGE_HOME, out);
	return true;
}

///////////////////////////////////////
// Drawing: each layout's page over the bottom row, and the Carousel's Backdrop picture

// Home's Grid page: its items' bands, the focus and the tile the looks crossfade from (none while the bar holds them)
static GridPage homePage(void) {
	GridPage pg = {
		.scroll_end = grid.scroll_end,
		.list = NULL,
		.sel = bar_focus ? -1 : grid_sel,
		.prev = grid_prev_bar ? -1 : grid_prev,
		.m = &grid_motion,
		.bottom_row = bottomRow(),
	};
	HomeGrid_bands(&grid, &pg.b);
	return pg;
}

void Home_render(SDL_Surface* dst, int lastScreen) {
	(void)lastScreen;
	if (!dst || !Home_active())
		return;
	ensureBuilt();
	if (!minimalMode()) // no marquee on Home's other layouts
		GameList_minimalMarquee(NULL, NULL, 0, 0, 0, (SDL_Color){0}, NULL);
	if (listMode()) // gamelist.c draws the List (Home_isList)
		return;
	if (minimalMode()) {
		minRender(dst);
		renderHints(dst);
		MinOpen_draw(&min_open, &min_m, min_sprites, dst); // over everything, the bars included
		minMarquee();
		return;
	}
	if (gridMode()) {
		GridPage pg = homePage();
		gridRender(dst, &pg);
		renderHints(dst);
		return;
	}
	int bar_h = barPx(), body_h = carBodyH(dst);
	// sprites: not under a context menu (it draws on the screen, which they would cover)
	carFrameBegin(!ContextMenu_isOpen());
	if (body_h > 0) {
		// the screen under the band is still clear here (nextui.c drew only the bars, and the Backdrop picture under
		// them), so the items go straight on; an empty top row stays open so what reaches up still shows
		int vis_top = MenuTabs_topRowKept() ? bar_h : 0;
		SDL_SetClipRect(dst, &(SDL_Rect){0, vis_top, dst->w, bar_h + body_h - vis_top});
		carRender(dst);
		SDL_SetClipRect(dst, NULL);
	}
	// the bottom row dropped: the rows' ground under the page's end all the same
	int foot = bar_h + (body_h > 0 ? body_h : 0);
	if (!bottomRow() && foot < dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, foot, dst->w, dst->h - foot}, CarPicture_rowAlpha());
	renderHints(dst);
}

bool Home_isCarousel(void) {
	return screen && Home_active() && (ensureBuilt(), carousel());
}

bool Home_renderPicture(SDL_Surface* dst) {
	pic_shown = false;
	if (!dst || !Home_isCarousel() || !CFG_getHomeCarouselBackdrop() || car_n <= 0) {
		// let go of it, unless a game list's picture page took it over
		if (pic_mine && !RowView_hasPicture())
			CarPicture_set(NULL, 0);
		pic_mine = false;
		return false;
	}
	// the selected game's picture; none for Home's cards, nor while the bottom row's tools hold the focus (the
	// selection is a tool then: plain black)
	Entry* e = bar_focus || carIsCard(car_sel) ? NULL : carEntry(car_sel);
	CarPicture_set(e ? e->path : NULL, HOME_PIC_OWNER);
	pic_mine = true;
	CarPicture_render(dst, !ContextMenu_isOpen());
	pic_shown = CarPicture_shown();
	return pic_shown;
}

///////////////////////////////////////
// The List (gamelist.c draws its rows over Home_listDir)

bool Home_isList(void) {
	if (!screen || !Home_active())
		return false;
	ensureBuilt();
	return listMode() && hl_entries && hl_entries->count > 0;
}

Directory* Home_listDir(void) {
	return Home_isList() ? &hl_dir : NULL;
}

bool Home_listArtPath(char* out, size_t size) {
	out[0] = '\0';
	if (!Home_isList())
		return false;
	int art = CFG_getHomeListArt();
	if (art == GAME_LIST_ART_NONE)
		return false;
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	if (!e || t->kind == HOME_TILE_TOOL || plainDir(t))
		return false;
	const char* preview = t->kind == HOME_TILE_CONTINUE ? cont_preview : "";
	// Remembered while the row, the setting, the rows, Continue's preview and the card's art stay: a box art lookup is
	// 2-6 stats and the List redraws every frame of a glide or marquee
	static char last_rom[MAX_PATH], last_preview[MAX_PATH], last_out[MAX_PATH];
	static unsigned last_serial, last_epoch;
	static int last_art = -1;
	static bool last_fit;
	unsigned epoch = GameList_listArtEpoch();
	if (last_art != art || last_serial != hl_dir.serial || last_epoch != epoch || strcmp(last_rom, e->path) != 0 ||
		strcmp(last_preview, preview) != 0) {
		last_fit = art != GAME_LIST_ART_SCREENSHOT && ROM_findListArt(e->path, art, last_out, sizeof(last_out));
		if (!last_fit) // Continue's resume frame, the screenshot, else the abstract picture, behind the rows
			HomeArt_listPath(e->path, preview[0] ? preview : NULL, last_out, sizeof(last_out));
		last_art = art;
		last_serial = hl_dir.serial;
		last_epoch = epoch;
		snprintf(last_rom, sizeof(last_rom), "%s", e->path);
		snprintf(last_preview, sizeof(last_preview), "%s", preview);
	}
	snprintf(out, size, "%s", last_out);
	return last_fit && out[0];
}

int Home_edgePx(void) {
	return px(HOME_EDGE);
}

#define CONT_INSET 29.0f // a title card's side inset (Brick px at Home's scale)

GridDrawTitle Home_gridTitleText(void) {
	return (GridDrawTitle){homeSp(15), homeSp(11), px(CONT_INSET)};
}

void Home_renderListHints(SDL_Surface* dst) {
	if (Home_isList())
		renderHints(dst);
}

///////////////////////////////////////
// Animation

bool Home_animating(void) {
	if (!Home_active()) {
		gridMotionSnap(&grid_motion, grid_motion.to);
		if (min_glide.dir) // left Home mid-glide: settled on its name
			home_slide.to = (float)min_sel, min_glide.dir = 0;
		CarSlide_to(&home_slide, home_slide.to, true);
		return false;
	}
	bool grid_moving = gridMotionTick(&grid_motion);
	bool c = CarSlide_tick(&home_slide);
	bool car = carousel() && carAnimating(pic_mine);
	return grid_moving || c || car || min_open.active || min_glide.dir;
}

///////////////////////////////////////
// Input

// The Grid's focus on item i: every tile whose look changes crossfades from the look it had (from_bar: the bar held
// the focus), and the page scrolls to the item's row (the only thing that scrolls it).
static void gridSetFocus(int i, bool from_bar) {
	grid_prev = grid_sel;
	grid_prev_bar = from_bar;
	grid_sel = i;
	gridMotionFocus(&grid_motion, HomeGrid_scrollFor(&grid, grid_sel));
	readyFocus();
}

// The Carousel's selection on item i: the row slides there from wherever it is (a held D-pad retargets the slide, as
// the game lists' Carousel).
static void setCarFocus(int i) {
	if (i != car_sel)
		CarSlide_to(&home_slide, (float)i, false);
	car_sel = i;
	readyFocus();
}

// The Carousel's focus into the bottom row (on its place) or back to the row (on item i, the one it was left from):
// the row's greying eases from where it is.
static void carBarFocus(bool on, int place, int i) {
	float rf = rowFocus();
	bar_focus = on;
	if (on)
		bar_place = place;
	else
		car_sel = i;
	tweenStart(&focus_tw);
	float p = on ? 1.0f - rf : rf; // the progress that gives the focus the row has now
	if (focus_tw.active)
		focus_tw.start -= (Uint32)(p * CAR_LIT_MS + 0.5f);
	readyFocus();
}

// The Carousel's D-pad (HomeCar_step) over its row and the bottom row's places after it: along the row (stood on end:
// UP / DOWN along the stack, DOWN past its end to the first tool), into the bottom row and back on a fresh press (a
// held key stops at the row it is on), past an end the next tab on a fresh press.
static void carMove(HomeDir dir, bool fresh, bool* dirty) {
	int index = bar_focus ? car_n + bar_place : car_sel;
	bool vertical = CFG_getHomeOrient3() != MENU_ORIENT3_HORIZONTAL;
	HomeCarMove m = HomeCar_step(index, car_n, dir, car_n, car_n + bar.n - 1, car_sel, vertical);
	if (m.act == HOMECAR_SWITCH_TAB) {
		if (fresh)
			GameList_switchTab(m.dir, dirty);
		return;
	}
	if (m.act != HOMECAR_TO)
		return;
	bool to_bar = m.index >= car_n;
	if (to_bar != bar_focus && !fresh)
		return;
	if (to_bar != bar_focus)
		carBarFocus(to_bar, m.index - car_n, m.index);
	else if (to_bar) {
		bar_place = m.index - car_n;
		readyFocus();
	} else
		setCarFocus(m.index);
	*dirty = true;
}

// Resume (save state) or play, exactly as the list's A does (Settings > System > A resumes: off starts fresh); Home
// marks the launch so the return opens Home.
static void launchGame(Entry* e) {
	readyResume(e);
	resume.should_resume = CFG_getAResumes() && resume.can_resume;
	MenuTabs_markHomeLaunch();
	Entry_open(e);
}

static void activate(bool* dirty) {
	*dirty = true;
	const HomeTile* t = focusedTile();
	if (!t) {
		if (bar_focus) // "+N": the Tools tab, or its list pushed over Home while the tab is hidden
			GameList_openOrPushTab(MENU_TAB_TOOLS, dirty);
		return;
	}
	Entry* e = tileEntry(t);
	switch (t->kind) {
	case HOME_TILE_MONTH:
		if (gameTracker()) {
			MenuTabs_markHomeLaunch();
			Entry_open(gameTracker());
		}
		break;
	case HOME_TILE_ALL: // the Games tab, or its list pushed over Home while the tab is hidden
		if (allOpens())
			GameList_openOrPushTab(MENU_TAB_GAMES, dirty);
		break;
	case HOME_TILE_MOST:
	case HOME_TILE_SHELF:
		if (e) { // a game whose file went since the shelves were read: nothing (it leaves on the next rebuild)
			if (exists(e->path))
				launchGame(e);
		} else if (t->kind == HOME_TILE_MOST && mostGone() && gameTracker()) { // its game is gone: Game Tracker
			MenuTabs_markHomeLaunch();
			Entry_open(gameTracker());
		}
		break;
	case HOME_TILE_CONTINUE:
		if (cont)
			launchGame(cont);
		else if (pickGameTab() != MENU_TAB_COUNT) // Pick a game: Consoles, or Games while Consoles is hidden
			GameList_openTab(pickGameTab(), dirty);
		break;
	case HOME_TILE_TOOL:
		if (e && GameList_settingsPinAllows(e)) { // simple mode's Settings PIN
			MenuTabs_markHomeLaunch();
			Entry_open(e);
		}
		break;
	case HOME_TILE_GAME:
		if (!e)
			break;
		if (plainDir(t))
			Entry_open(e); // a legacy pinned folder opens as a list
		else
			launchGame(e);
		break;
	}
}

// X: the focused game's save state (xResumes), Home marking the launch as its A does.
static void resumeFocused(bool* dirty) {
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	if (!e || !xResumes(t))
		return;
	// a shelf game or the Most played card's game whose file went since it was picked: nothing, as A
	if ((t->kind == HOME_TILE_SHELF || t->kind == HOME_TILE_MOST) && !exists(e->path))
		return;
	readyResume(e);
	if (!resume.can_resume)
		return;
	resume.should_resume = true;
	MenuTabs_markHomeLaunch();
	Entry_open(e);
	resume.should_resume = false; // openRom consumed it; never left set when nothing launched
	*dirty = true;
}

// Into the bar from the layout (a fresh press past its first or last row) at the place nearest x (px): the layout
// shows no selection meanwhile; the Grid's tiles crossfade to their looks with no row focused, its scroll kept.
static void barEnter(int x) {
	bar_focus = true;
	bar_place = HomeBar_nearest(&bar, x);
	if (bar_place < 0)
		bar_place = 0;
	grid_motion.look.active = false;
	if (gridMode()) {
		grid_prev = grid_sel;
		grid_prev_bar = false;
		tweenStart(&grid_motion.look);
	}
	readyFocus();
}

// Out of the bar: UP to the layout's last row, DOWN to its first, at the item nearest the place's centre (the List's
// and the Minimal's rows are one column). Not the Carousel's (carMove).
static void barLeave(bool up) {
	int x = bar.x[bar_place] + bar.sq / 2;
	bar_focus = false;
	if (minimalMode()) {
		minSetSel(up ? minCount() - 1 : 0);
		return;
	}
	if (listMode()) {
		int n = hl_entries ? hl_entries->count : 0;
		hl_dir.selected = ListWindow_reload(n, GameList_homeRows(), up ? n - 1 : 0, &hl_dir.start,
											&hl_dir.end);
		readyFocus();
		return;
	}
	int i = HomeGrid_nearestInRow(&grid, up ? grid.rows - 1 : 0, (float)x);
	gridSetFocus(i >= 0 ? i : 0, true);
}

// The D-pad on the bar: LEFT/RIGHT along it (past an end the tab switches, a fresh press only); UP back to the layout's
// last row; DOWN wraps to its first, a fresh press only (a held key stops at the edge, as the List's wrap does).
static void barMove(HomeDir dir, bool fresh, bool* dirty) {
	if (dir == HOME_DIR_LEFT || dir == HOME_DIR_RIGHT) {
		int step = dir == HOME_DIR_LEFT ? -1 : 1, to = bar_place + step;
		if (to >= 0 && to < bar.n) {
			bar_place = to;
			readyFocus();
			*dirty = true;
		} else if (fresh) {
			GameList_switchTab(step, dirty);
		}
		return;
	}
	if (dir == HOME_DIR_UP || fresh) {
		barLeave(dir == HOME_DIR_UP);
		*dirty = true;
	}
}

bool Home_handleInput(unsigned long now, bool* dirty) {
	if (!screen || !Home_active())
		return false;
	ensureBuilt();
	if (min_glide.dir && !minimalMode())
		min_glide.dir = 0;
	minGlideStep(dirty);
	if (min_open.active) { // the Minimal's open band: the item opens once it has gone dark; nothing else meanwhile
		if (MinOpen_done(&min_open)) {
			min_open.active = false;
			activate(dirty);
		}
		*dirty = true;
		return true;
	}

	if (PAD_tappedMenu(now)) {
		// the focused item's menu; nothing focused ("Pick a game", a fresh card): THIS PAGE alone (Layout, the hidden
		// tabs), so Tools > Settings stays reachable from Home
		GameList_openContextMenuFor(tileEntry(focusedTile()));
		*dirty = true;
		return true;
	}

	static const struct {
		int btn;
		HomeDir dir;
	} dpad[] = {{BTN_UP, HOME_DIR_UP}, {BTN_DOWN, HOME_DIR_DOWN}, {BTN_LEFT, HOME_DIR_LEFT}, {BTN_RIGHT, HOME_DIR_RIGHT}};
	for (size_t i = 0; i < sizeof(dpad) / sizeof(dpad[0]); i++) {
		if (!PAD_justRepeated(dpad[i].btn))
			continue;
		bool into_bar = bar.n > 0 && PAD_justPressed(dpad[i].btn); // a fresh press past the first or last row
		if (carousel()) {										   // the row and the bottom row's places after it, one D-pad
			carMove(dpad[i].dir, PAD_justPressed(dpad[i].btn), dirty);
			return true;
		}
		if (bar_focus) {
			barMove(dpad[i].dir, PAD_justPressed(dpad[i].btn), dirty);
			return true;
		}
		if (minimalMode()) { // UP/DOWN one name, a fresh press at either end wrapping to the other (as the List);
			// LEFT/RIGHT tab
			bool fresh = PAD_justPressed(dpad[i].btn);
			int n = minCount();
			if (dpad[i].dir == HOME_DIR_LEFT || dpad[i].dir == HOME_DIR_RIGHT) {
				if (fresh)
					GameList_switchTab(dpad[i].dir == HOME_DIR_LEFT ? -1 : 1, dirty);
			} else if (!fresh && animationsOn()) { // held: glide (from the first repeat on)
				int dir = dpad[i].dir == HOME_DIR_UP ? -1 : 1;
				if (min_glide.dir != dir)
					minGlideStart(dir);
			} else if (dpad[i].dir == HOME_DIR_UP) {
				if (min_sel > 0)
					minSetSel(min_sel - 1);
				else if (into_bar) // the bar is part of the wrap (the names' left edge nearest)
					barEnter(Home_edgePx());
				else if (fresh && n > 1)
					minSetSel(n - 1);
			} else if (min_sel < n - 1) {
				minSetSel(min_sel + 1);
			} else if (into_bar) {
				barEnter(Home_edgePx());
			} else if (fresh && n > 1) {
				minSetSel(0);
			}
			*dirty = true;
			return true;
		}
		if (listMode()) { // as the main menu's List: UP/DOWN one row (a fresh press wraps), LEFT/RIGHT switch tab
			bool fresh = PAD_justPressed(dpad[i].btn);
			if (dpad[i].dir == HOME_DIR_LEFT || dpad[i].dir == HOME_DIR_RIGHT) {
				if (fresh) // fresh press only, so holding doesn't cycle
					GameList_switchTab(dpad[i].dir == HOME_DIR_LEFT ? -1 : 1, dirty);
				return true;
			}
			int n = hl_entries ? hl_entries->count : 0, sel = hl_dir.selected;
			if (n > 0 && into_bar && (dpad[i].dir == HOME_DIR_UP ? sel == 0 : sel == n - 1)) {
				barEnter(Home_edgePx()); // the bar is part of the wrap (the rows' text nearest)
				*dirty = true;
				return true;
			}
			if (n > 0 && ListWindow_step(n, GameList_homeRows(), dpad[i].dir == HOME_DIR_UP ? -1 : 1,
										 fresh, &sel, &hl_dir.start, &hl_dir.end)) {
				hl_dir.selected = sel;
				readyFocus();
				*dirty = true;
			}
			return true;
		}
		// the Grid: along a row, to the adjacent row's nearest item; past a row's end a fresh press switches tab, past
		// the first or last row it reaches the bar (or wraps)
		bool fresh = PAD_justPressed(dpad[i].btn);
		int to = grid_sel;
		HomeGridMove m = HomeGrid_step(&grid, &to, dpad[i].dir, bar.n > 0, fresh);
		if (m == HOMEGRID_MOVED) {
			gridSetFocus(to, false);
			*dirty = true;
		} else if (m == HOMEGRID_TO_BAR) {
			barEnter((int)lroundf(HomeGrid_centreX(&grid, grid_sel)));
			*dirty = true;
		} else if (fresh && (m == HOMEGRID_TAB_PREV || m == HOMEGRID_TAB_NEXT)) {
			GameList_switchTab(m == HOMEGRID_TAB_PREV ? -1 : 1, dirty);
		}
		return true;
	}

	if (PAD_justReleased(BTN_RESUME) && !PAD_isPressed(BTN_L2) && !PAD_isPressed(BTN_R2) && xResumes(focusedTile())) {
		resumeFocused(dirty);
		return true;
	}

	if (PAD_justPressed(BTN_A)) {
		if (minimalMode() && !bar_focus && minOpenStart()) { // the band first; activate() once it has gone dark
			*dirty = true;
			return true;
		}
		activate(dirty);
		return true;
	}
	return false;
}
