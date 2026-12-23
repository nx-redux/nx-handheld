// The Home tab (home.h). Grid: one unit grid (home_grid.c: units, packing, scroll, D-pad in screen px) holding
// Continue (or Pick a game), the This month and Most played cards, the pinned games and the shelves' games
// (home_shelves.c), named by the name line under the top row (home_name.c); tiles run on under the top and bottom
// rows' 90% grounds as far as the screen's edges. The pinned tools are on the bottom row (home_bar.c). With Layouts >
// Home layout on Carousel, one row as a game list's Carousel (placed by carousel_place.c or cutout_place.c by Home's
// Art type, its caption by carousel_caption.c, the Backdrop picture by carousel_picture.c) holds All games, the stat
// cards, Continue (or Pick a game), the pinned games and the shelves' games (home_carousel_layout.c), the tools on the
// bottom row under it; the cards' cache, the bottom row, A, X and MENU are shared. On List
// (home_list_layout.c), gamelist_list_render.c draws the rows as the frame's List over a list of Home's own
// (Home_listDir: Continue, the pinned games, then the shown shelves' games); Home keeps the rows, their reason tags,
// the art, the hints and the input. A List with no Continue (a fresh install) draws the Carousel instead.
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
// Files: this one holds Home's units and timing, the focused item, the page's drawing and the Home_* API. home_data.c
// holds Home's state, the data each layout is built from (the pins, Continue, the shelves, the stats' cards) and the
// game info, home_input.c the input. home_gridview.c draws the Grid,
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
#include <string.h>

#include "config.h"
#include "defines.h"
#include "utils.h"

#include "autoart_model.h"
#include "carousel_draw.h"
#include "carousel_picture.h"
#include "gamelist.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_layout.h"
#include "home_list_layout.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "menustyle_model.h"
#include "menutabs.h"
#include "minimal_draw.h"
#include "rowview.h" // RowView_hasPicture
#include "ui_contextmenu.h"
#include "ui_fade.h"
#include "view_common.h"

#define HOME_PIC_OWNER 0x7FFFFFFFu // Home's Carousel as the Backdrop picture's owner (a list's serial counts up from 1)

///////////////////////////////////////
// State

// The stats are asked for each time Home becomes the shown view (boot into Home, a tab step onto it, a list popped
// back to it), so a midnight rollover or an RA sync is picked up on the next show. Not on boot before a show nor on
// Home_reset (a pin from inside Home): the pins and Continue don't feed the stats. A request is cheap when nothing
// changed (home_stats.c compares its input key off the UI thread; a miss re-parses every cached RA game).
static bool was_active = false; // Home_active()'s last answer: the false → true edge sets stats_due

static HomeTile bar_tile; // the focused tool as a tile (focusedTile)

static HomeTile car_tile; // the focused item as a tile (focusedTile)

int nmosaic = 0;
static bool pic_mine = false; // Home set the Backdrop picture's owner
bool pic_shown = false;		  // the last Home_renderPicture showed a picture

bool focus_can_resume = false;

static HomeTile hl_tile; // the selected row as a tile (focusedTile)

bool min_sprites = false; // this frame draws the names as GPU sprites (not under a context menu: as the Carousel)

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

bool listMode(void) {
	return built_style == HOME_STYLE_LIST && cont;
}

bool minimalMode(void) {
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
	return GridMotion_scroll(&grid_motion);
}

///////////////////////////////////////
// The shown view and the focused item

bool Home_active(void) {
	// the Game Switcher's List is drawn as a game list (gamelist_list_render.c), over Home or not: Home stays as it was meanwhile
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

///////////////////////////////////////
// Drawing: each layout's page over the bottom row, and the Carousel's Backdrop picture

// Home's Grid page: its items' bands, the focus and the tile the looks crossfade from (none while the bar holds them)
static GridPage homePage(void) {
	return (GridPage){
		.b = grid.b,
		.scroll_end = grid.scroll_end,
		.list = NULL,
		.sel = bar_focus ? -1 : grid_sel,
		.prev = grid_prev_bar ? -1 : grid_prev,
		.m = &grid_motion,
		.bottom_row = bottomRow(),
	};
}

void Home_render(SDL_Surface* dst, int lastScreen) {
	(void)lastScreen;
	if (!dst || !Home_active())
		return;
	ensureBuilt();
	if (!minimalMode()) // no marquee on Home's other layouts
		GameList_minimalMarquee(NULL, NULL, 0, 0, 0, (SDL_Color){0}, NULL);
	if (listMode()) // gamelist_list_render.c draws the List (Home_isList)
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
// The List (gamelist_list_render.c draws its rows over Home_listDir)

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
		GridMotion_snap(&grid_motion, grid_motion.to);
		if (min_glide.dir) // left Home mid-glide: settled on its name
			home_slide.to = (float)min_sel, min_glide.dir = 0;
		CarSlide_to(&home_slide, home_slide.to, true);
		return false;
	}
	bool grid_moving = GridMotion_tick(&grid_motion);
	bool c = CarSlide_tick(&home_slide);
	bool car = carousel() && carAnimating(pic_mine);
	return grid_moving || c || car || min_open.active || min_glide.dir;
}
