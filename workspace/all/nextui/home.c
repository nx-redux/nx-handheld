// The Home tab (home.h). Grid: one unit grid (home_grid.c: units, packing, scroll, D-pad in screen px) holding
// Continue (or Pick a game), the This month and Most played cards, the pinned games and the shelves' games
// (home_shelves.c), named by the name line under the top row (home_name.c); tiles run on under the top and bottom
// rows' 90% grounds as far as the screen's edges. The pinned tools are on the bottom row (home_bar.c). With Layouts >
// Home layout on Carousel, one row as a game list's Carousel (placed by carousel_place.c or cutout_place.c by Home's
// Art type, its caption by carousel_caption.c, the Backdrop picture by carousel_picture.c) holds All games, the stat
// cards, Continue (or Pick a game), the pinned games and the shelves' games (home_carousel_layout.c), the tools on the
// bottom row under it; the cards' cache, the bottom row, A, X and MENU are shared. On List
// (home_list_layout.c), gamelist.c draws the rows as the frame's List over a list of Home's own (Home_listDir:
// Continue, the pinned games, then the shown shelves' games); this file keeps the rows, their reason tags, the art,
// the hints and the input. A List with no Continue (a fresh install) draws the Carousel instead.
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
// drew) laid over them with a premultiplied "over" that only blends their edge pixels (overPremul).

#include "home.h"
#include "gameswitcher.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <msettings.h>

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_text_sizes.h"
#include "utils.h"

#include "carousel_caption.h"
#include "carousel_draw.h"
#include "carousel_picture.h"
#include "carousel_place.h"
#include "content.h"
#include "cutout_place.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "gamelist.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_list_layout.h"
#include "home_name.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "home_strip.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "menustyle_model.h"
#include "menuart.h"
#include "menutabs.h"
#include "ui_menubar.h" // UI_statusWidth
#include "minimal_draw.h"
#include "placeholder_art.h"
#include "recents.h"
#include "rowview.h" // RowView_hasPicture, RowView_placeholderCase, the prefetch budget
#include "stack_model.h"
#include "stackview.h" // StackView_edgeFadeBegin
#include "ui_accent.h"
#include "ui_font.h"
#include "ui_list.h"
#include "tiles.h"
#include "ui_buttonhintbar.h"
#include "ui_contextmenu.h"
#include "ui_draw.h" // UI_getScrimAlpha
#include "ui_ease.h"
#include "ui_fade.h"
#include "ui_layout_profile.h"
#include "view_common.h"

#define BORDER_ALPHA 36		  // white at 14%: a subtle grey edge on every card (as the Grid's tiles)
#define SEL_MS 120			  // selection crossfade
#define SCROLL_MS 320		  // page scroll, UI_easeStandard
#define SLIDE_MS CAR_SLIDE_MS // the Carousel row's slide, UI_easeStandard (as the game lists' Carousel)
#define LINE_MAX MIN_LINE_MAX
#define PENDING "\xE2\x80\xA6"	   // U+2026: a card's or the name line's value before the stats arrive
#define CONT_INSET 29.0f		   // a title card's side inset (Brick px at Home's scale)
#define HOME_PIC_OWNER 0x7FFFFFFFu // Home's Carousel as the Backdrop picture's owner (a list's serial counts up from 1)

static const SDL_Color C_WHITE = {255, 255, 255, 255};
static const SDL_Color C_BLACK = {0, 0, 0, 255};
static const SDL_Color C_GREY = {0x99, 0x99, 0x99, 255}; // COLOR_GRAY, the hint grey

// A card's ground and ink: black / white plain, the accent / its ink lit (selected), opaque (only the List pill wears
// Color 1's opacity).
static SDL_Color opaque(SDL_Color c) {
	c.a = 255;
	return c;
}
static SDL_Color cardBg(bool lit) {
	return lit ? opaque(UI_accent()) : C_BLACK;
}
static SDL_Color cardInk(bool lit) {
	return lit ? opaque(UI_onAccent()) : C_WHITE;
}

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
static unsigned card_epoch = 0; // bumped when what the cards show may have changed (see stampEpoch)
// The stats are asked for again when the local day changes while Home stays shown (a midnight rollover, a wake from
// sleep the next day): checked once a wall-clock minute (ensureBuilt), the worker's key check keeps it cheap.
static int stats_day = 0;			// HomeStats_localDay of the last request
static long long stats_minute = -1; // time(NULL) / 60 at the last check
static unsigned built_root = 0;		// the root Directory's serial (0 = none)
static int built_w = 0, built_h = 0;
static float built_scale = 0;

static Entry* cont = NULL; // owned; NULL = no Continue (the Pick-a-game card takes its slot)
static char cont_preview[MAX_PATH];
static GameInfo cont_info; // Continue's game info once GameInfo had it (asked for on rebuild; infoFor)
static bool cont_info_ready = false;
static Entry* games[HOME_MAX_PINS];		   // borrowed from stack[0], valid while its serial is built_root
static bool game_plain_dir[HOME_MAX_PINS]; // a legacy pinned folder (no cue/m3u): A opens it
// The game file the ROM index lists for a pinned folder game (its folder-named cue, else m3u), "" for any other pin;
// and for Continue, its folder's game file when that is another file (Continue's m3u while the index lists the cue).
// The shelves name games by that file, so these keep a pin and Continue off the shelves (shelvesPick).
static char game_file[HOME_MAX_PINS][MAX_PATH];
static char cont_file[MAX_PATH];
static int ngames = 0;
static Entry* tools[HOME_MAX_PINS];
static int ntools = 0;

// The Grid (Layouts > Home layout: Grid): its items in page order, placed by HomeGrid_compute in screen px. grid_sel
// is the focused item while the bar does not hold the focus; grid_prev / grid_prev_bar the look the selection
// crossfade comes from (every tile whose look changed with the move fades from that one to its new one).
static HomeGrid grid;
static HomeGridItem grid_items[HOMEGRID_MAX];
static int grid_sel = 0;
static int grid_prev = 0;
static bool grid_prev_bar = false;
// The shelves' candidates, copied only when HomeShelves_gen() moves (about 68 KB: kept static, never on the stack),
// and the games picked from them on each relayout, owned here (MENU's context menu copies the one it acts on).
static HomeShelfCands shelf_cands;
static unsigned shelf_gen = 0;
static HomeShelfItem shelf_items[HOMESHELF_ITEMS];
static Entry* shelf_games[HOMESHELF_ITEMS];
static int nshelf = 0;
static Entry* most_entry = NULL; // owned: the Most played card's game (ROMS_PATH/top.path, when it exists)
static char most_path[MAX_PATH]; // the stats' top path the card was built from ("" none)
// What the Grid was built from beyond the rebuild's inputs: Art type, the cards shown (bit 0 This month, 1 Most played)
static int built_art = -1, built_cards = -1;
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
static HomeBar bar;
static bool bar_focus = false;
static int bar_place = 0;
static HomeTile bar_tile; // the focused tool as a tile (focusedTile)

// The layout as built (Layouts > Home layout, read on each use; the settings pak restarts nextui anyway)
static int built_style = -1;
static int built_bottom = -1; // bottomRow() as the layout was built (it sizes the page)
// The Carousel: its items in row order (HomeCar_rows) and its selection, kept while the bar holds the focus (the item
// the bar was entered from, where UP or DOWN return). What the items were built from (the stats' cards, the Most
// played card's game, the shelves) is checked each frame (ensureBuilt).
static HomeCarRow car_rows[HOMECAR_MAX];
static int car_n = 0;
static int car_sel = 0;
static HomeTile car_tile; // the focused item as a tile (focusedTile)
static int car_built_cards = -1;
static CarLit car_lit;				  // which item is lit, easing as the selection moves
static CarGlide car_glide;			  // the caption height the row is placed by
static bool car_snap = true;		  // the next frame places the row and its caption at once (a rebuild)
static Tween focus_tw;				  // the row's greying easing in or out as the bar takes or gives the focus
static float car_aspect[HOMECAR_MAX]; // a cut-out row's pictures' shapes once known (0: the Art type's usual)
static int car_aspect_art = -1;		  // the Art type car_aspect holds shapes for
static char mosaic[4][MAX_PATH];	  // the All games card's pictures: the most recent games
static int nmosaic = 0;
static bool pic_mine = false;		   // Home set the Backdrop picture's owner
static bool pic_shown = false;		   // the last Home_renderPicture showed a picture
static float pos_from = 0, pos_to = 0; // the row's position: the selection's index, tweened between
static Tween slide_tw;
static unsigned slide_ms = SLIDE_MS; // the slide's length: SLIDE_MS, or the Minimal's settle (minGlideRelease)
static bool slide_decel = false;	 // the slide eases out (the Minimal's settle) rather than UI_easeStandard
static bool car_retargeted = false;	 // the Carousel's slide began while another ran (a held D-pad's repeats)
static HomeMinGlide min_glide;		 // the Minimal's held glide (minGlideStep)
static bool focus_can_resume = false;

// The List (Layouts > Home layout: List, with a Continue): its rows as a Directory of Home's own for gamelist.c's List
// (the entries borrowed: Continue's, stack[0]'s and the shelves' picks), its serial apart from every Directory_new's
// (they count up from 1), so the pill snaps on a rebuild as on a new list
static Directory hl_dir;
static Array* hl_entries = NULL;
static unsigned hl_gen = 0;
static HomeTile hl_tile; // the selected row as a tile (focusedTile)
// The reason tags (the List's and the Minimal's), each word in each look made once (tagSurface): a screen shows a
// handful of words at a time, and a shelf's times recur across rows
#define LIST_TAGS 24 // twice the rows a frame draws (about 12 on the Brick at most, the window's edges included)
static struct {
	char text[32];
	bool lit;
	bool minimal; // the Minimal's size
	Uint32 key;	  // the tag's px and its ink
	SDL_Surface* s;
	unsigned lru;
} list_tags[LIST_TAGS];
static unsigned list_tags_tick = 0;

// The Minimal (Layouts > Home layout: Minimal): the List's rows (Continue or Pick a game, the pinned games, the shown
// shelves' games) as big names on the Minimal body every Minimal page shares (minimal_body.h: the band under the top
// row, the selection's line a third of the way down, the others outlined on the distance ladder), each with the List's
// tag after it. Only the names near the selection are composed (MinNames). The row's slide is the
// Carousel's (pos_from / pos_to); the look (the font, the outline, the open band) is minimal_draw's.
static int min_sel = 0; // the selected row, in HomeList order
static MinBody min_body;
static MinNames min_names;
static MinMetrics min_m;
static bool min_have_m = false; // the names' fonts are there
static MinOpen min_open;
static bool min_sprites = false; // this frame draws the names as GPU sprites (not under a context menu: as the Carousel)

static Tween sel_tw;
static float scroll_from = 0, scroll_to = 0; // the Grid's page scroll, screen px (the other layouts don't scroll)
static Tween scroll_tw;

static SDL_Surface* hint_bar = NULL; // the rendered hint bar (see renderHints)
static char hint_key[256];

static void cardCacheClear(void);
static void gridSurfacesFree(void);
static void pickArtFree(void);
static void carSurfacesFree(void);

///////////////////////////////////////
// Units and timing

// Home's scale: two thirds of the UI scale (the Brick's 2 at 3.0), so Home is one physical size on every device too.
static float homeScale(void) {
	return roundf(FIXED_SCALE * 2.0f / 3.0f * 16.0f) / 16.0f;
}

// An sp for UIFont_get / Tiles_fitWordsSp / NX_SP (which scale by FIXED_SCALE) that comes out at Home's scale.
static float homeSp(float sp) {
	return sp * homeScale() / FIXED_SCALE;
}

// NX_DP at Home's scale.
static int homeDp(float dp) {
	return (int)(dp * homeScale() * 30.0f / 42.0f + 0.5f);
}

// Screen px per Brick px (Home's layout is in the Brick's 3x px): 2/3 on the Brick.
static float unitPx(void) {
	return homeScale() / 3.0f;
}

static int px(float bpx) {
	return (int)floorf(bpx * unitPx() + 0.5f);
}

static int dpPx(float dp) {
	return (int)(dp * pxPerDp() + 0.5f);
}

// The List with no Continue (a fresh install) draws the Carousel instead, opening on its Pick a game.
static bool carousel(void) {
	return built_style == HOME_STYLE_CAROUSEL || (built_style == HOME_STYLE_LIST && !cont);
}

// The Carousel's item i as a tile: All games, a stat card, Continue (or Pick a game), a pin or a shelf game.
static HomeTile carTile(int i) {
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

static bool gridMode(void) {
	return built_style == HOME_STYLE_GRID;
}

static float currentPos(void) {
	if (min_glide.dir)
		return min_glide.pos;
	if (!slide_tw.active)
		return pos_to;
	float t = tweenProgress(&slide_tw, slide_ms);
	float e = slide_decel ? HomeMin_easeOut(t) : UI_easeStandard(t);
	return pos_from + (pos_to - pos_from) * e;
}

static float currentScroll(void) {
	if (!scroll_tw.active)
		return scroll_to;
	return scroll_from + (scroll_to - scroll_from) * UI_easeStandard(tweenProgress(&scroll_tw, SCROLL_MS));
}


///////////////////////////////////////
// Pixels (ARGB8888 surfaces this file creates; software, no locking)

// Source-over of (r, g, b) at coverage a (0..1) onto one pixel, inside the clip rect.
static inline void blendPx(SDL_Surface* s, int x, int y, Uint8 r, Uint8 g, Uint8 b, float a) {
	const SDL_Rect* c = &s->clip_rect;
	if (a <= 0.0f || x < c->x || y < c->y || x >= c->x + c->w || y >= c->y + c->h)
		return;
	Uint32* p = (Uint32*)((Uint8*)s->pixels + y * s->pitch) + x;
	if (a >= 1.0f) {
		*p = 0xFF000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | b;
		return;
	}
	Uint32 d = *p;
	Uint32 col = ((Uint32)r << 16) | ((Uint32)g << 8) | b;
	if ((d >> 24) == 0) { // over clear: the colour at a, premultiplied as SDL's blend leaves it (the screen is
		// composited premultiplied: a straight colour here showed full white at any a, e.g. the ring at 40%)
		Uint32 a8 = (Uint32)(a * 255.0f + 0.5f);
		Uint32 rb = (col & 0x00FF00FFu) * a8 + 0x00800080u;
		rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
		Uint32 gg = ((col >> 8) & 0xFFu) * a8 + 0x80u;
		gg = ((gg + (gg >> 8)) >> 8) & 0xFFu;
		*p = (a8 << 24) | rb | (gg << 8);
		return;
	}
	if ((d >> 24) == 255) { // over opaque: a lerp (exact /255, two lanes per multiply)
		Uint32 a8 = (Uint32)(a * 255.0f + 0.5f), ia = 255 - a8;
		Uint32 rb = (col & 0x00FF00FFu) * a8 + (d & 0x00FF00FFu) * ia + 0x00800080u;
		rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
		Uint32 gg = ((col >> 8) & 0xFFu) * a8 + ((d >> 8) & 0xFFu) * ia + 0x80u;
		gg = ((gg + (gg >> 8)) >> 8) & 0xFFu;
		*p = 0xFF000000u | rb | (gg << 8);
		return;
	}
	float da = ((d >> 24) & 0xFF) / 255.0f;
	float k = da * (1.0f - a);
	float oa = a + k;
	if (oa <= 0.0f) {
		*p = 0;
		return;
	}
	Uint32 orr = (Uint32)((r * a + ((d >> 16) & 0xFF) * k) / oa + 0.5f);
	Uint32 og = (Uint32)((g * a + ((d >> 8) & 0xFF) * k) / oa + 0.5f);
	Uint32 ob = (Uint32)((b * a + (d & 0xFF) * k) / oa + 0.5f);
	*p = ((Uint32)(oa * 255.0f + 0.5f) << 24) | (orr << 16) | (og << 8) | ob;
}

static void fillRectA(SDL_Surface* s, int x, int y, int w, int h, SDL_Color c, int alpha) {
	if (w <= 0 || h <= 0 || alpha <= 0)
		return;
	if (alpha >= 255) {
		SDL_FillRect(s, &(SDL_Rect){x, y, w, h}, SDL_MapRGBA(s->format, c.r, c.g, c.b, 255));
		return;
	}
	SDL_Rect r = {x, y, w, h}, clipped;
	if (!SDL_IntersectRect(&r, &s->clip_rect, &clipped))
		return;
	float a = alpha / 255.0f;
	for (int py = clipped.y; py < clipped.y + clipped.h; py++)
		for (int px = clipped.x; px < clipped.x + clipped.w; px++)
			blendPx(s, px, py, c.r, c.g, c.b, a);
}

static float clamp01(float v) {
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// The four r×r corner squares of a rounded rect: coverage of the ring between radius r_out and r_in
// (r_in <= 0: the whole quarter disc), times a. Corner centres sit r in from each edge.
static void paintCorners(SDL_Surface* s, int x, int y, int w, int h, int r, float r_in, SDL_Color c, float a) {
	int xs[2] = {x, x + w - r}, ys[2] = {y, y + h - r};
	float cxs[2] = {x + r, x + w - r}, cys[2] = {y + r, y + h - r};
	for (int j = 0; j < 2; j++)
		for (int i = 0; i < 2; i++)
			for (int py = ys[j]; py < ys[j] + r; py++)
				for (int px = xs[i]; px < xs[i] + r; px++) {
					float dx = px + 0.5f - cxs[i], dy = py + 0.5f - cys[j];
					float d = sqrtf(dx * dx + dy * dy);
					float cov = clamp01(r - d + 0.5f);
					if (r_in > 0.0f)
						cov -= clamp01(r_in - d + 0.5f);
					if (cov > 0.0f)
						blendPx(s, px, py, c.r, c.g, c.b, cov * a);
				}
}

static int clampRadius(int r, int w, int h) {
	if (r > w / 2)
		r = w / 2;
	if (r > h / 2)
		r = h / 2;
	return r < 0 ? 0 : r;
}

static void fillRounded(SDL_Surface* s, int x, int y, int w, int h, int r, SDL_Color c, int alpha) {
	if (w <= 0 || h <= 0 || alpha <= 0)
		return;
	r = clampRadius(r, w, h);
	fillRectA(s, x, y + r, w, h - 2 * r, c, alpha);
	fillRectA(s, x + r, y, w - 2 * r, r, c, alpha);
	fillRectA(s, x + r, y + h - r, w - 2 * r, r, c, alpha);
	if (r > 0)
		paintCorners(s, x, y, w, h, r, -1.0f, c, alpha / 255.0f);
}

// A t px outline just inside (x, y, w, h), rounded r.
static void strokeRounded(SDL_Surface* s, int x, int y, int w, int h, int r, int t, SDL_Color c, int alpha) {
	if (w <= 0 || h <= 0 || t <= 0 || alpha <= 0)
		return;
	r = clampRadius(r, w, h);
	fillRectA(s, x + r, y, w - 2 * r, t, c, alpha);
	fillRectA(s, x + r, y + h - t, w - 2 * r, t, c, alpha);
	fillRectA(s, x, y + r, t, h - 2 * r, c, alpha);
	fillRectA(s, x + w - t, y + r, t, h - 2 * r, c, alpha);
	if (r > 0)
		paintCorners(s, x, y, w, h, r, (float)(r - t), c, alpha / 255.0f);
}

// Multiply the alpha of the corner squares by the rounded shape's coverage (anti-aliased corners).
static void maskCorners(SDL_Surface* s, int w, int h, int r) {
	r = clampRadius(r, w, h);
	if (r <= 0)
		return;
	int xs[2] = {0, w - r}, ys[2] = {0, h - r};
	float cxs[2] = {(float)r, (float)(w - r)}, cys[2] = {(float)r, (float)(h - r)};
	for (int j = 0; j < 2; j++)
		for (int i = 0; i < 2; i++)
			for (int py = ys[j]; py < ys[j] + r; py++) {
				Uint32* row = (Uint32*)((Uint8*)s->pixels + py * s->pitch);
				for (int px = xs[i]; px < xs[i] + r; px++) {
					float dx = px + 0.5f - cxs[i], dy = py + 0.5f - cys[j];
					float cov = clamp01(r - sqrtf(dx * dx + dy * dy) + 0.5f);
					if (cov >= 1.0f)
						continue;
					Uint32 a = (Uint32)(((row[px] >> 24) & 0xFF) * cov + 0.5f);
					row[px] = (row[px] & 0x00FFFFFFu) | (a << 24);
				}
			}
}

///////////////////////////////////////
// Text

static int textW(TTF_Font* f, const char* text) {
	return MinDraw_textW(f, text);
}

// Text with its top-left at (x, y), at alpha. Rendered fresh, not through GFX_getCachedText: cards are composed
// rarely (they are cached whole), and Home's many strings would only evict the lists' text from that shared cache.
static void drawText(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int alpha) {
	if (!f || !text || !text[0] || alpha <= 0)
		return;
	SDL_Surface* surf = GFX_renderText(f, text, c);
	if (!surf)
		return;
	if (alpha < 255)
		SDL_SetSurfaceAlphaMod(surf, (Uint8)alpha);
	SDL_BlitSurface(surf, NULL, dst, &(SDL_Rect){x, y});
	SDL_FreeSurface(surf);
}

// `in` cut to max_w with "..." (out: LINE_MAX); empty when nothing fits (MinDraw_ellipsize)
static void ellipsize(TTF_Font* f, const char* in, char* out, int max_w) {
	MinDraw_ellipsize(f, in, out, max_w);
}

// Greedy word wrap into at most max_lines lines; the last line takes the rest, ellipsized. Returns the count.
static int wrapLines(TTF_Font* f, const char* text, int max_w, int max_lines, char lines[][LINE_MAX]) {
	char work[LINE_MAX];
	snprintf(work, sizeof(work), "%s", text ? text : "");
	int n = 0;
	const char* p = work;
	while (*p == ' ')
		p++;
	while (*p && n < max_lines) {
		if (n == max_lines - 1) { // the rest, cut to fit
			ellipsize(f, p, lines[n], max_w);
			if (lines[n][0])
				n++;
			break;
		}
		// take words while they fit; a single word too wide is cut on its own line
		char line[LINE_MAX] = "";
		const char* q = p;
		const char* taken_end = p;
		while (*q) {
			const char* word_end = strchr(q, ' ');
			if (!word_end)
				word_end = q + strlen(q);
			char cand[LINE_MAX];
			snprintf(cand, sizeof(cand), "%.*s", (int)(word_end - p), p);
			if (line[0] && textW(f, cand) > max_w)
				break;
			snprintf(line, sizeof(line), "%s", cand);
			taken_end = word_end;
			q = word_end;
			while (*q == ' ')
				q++;
		}
		ellipsize(f, line, lines[n], max_w);
		if (lines[n][0])
			n++;
		p = taken_end;
		while (*p == ' ')
			p++;
	}
	return n;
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
static bool bottomRow(void) {
	return MenuTabs_bottomBar() || ntools > 0;
}

bool Home_bottomRow(void) {
	return Home_active() && bottomRow();
}

bool Home_barFocused(void) {
	return Home_active() && bar_focus && bar.n > 0;
}

static void ensureBuilt(void);

static const HomeTile* focusedTile(void) {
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
static Entry* tileEntry(const HomeTile* t) {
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
static Entry* carEntry(int i) {
	HomeTile t = carTile(i);
	return t.kind == HOME_TILE_MOST ? NULL : tileEntry(&t);
}

static bool plainDir(const HomeTile* t) {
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

// Game Tracker's pak (This month's A): the Tools list read once (a directory walk), only when a card that opens it
// takes the focus.
static Entry* gameTracker(void) {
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
static bool opensTracker(const HomeTile* t) {
	return t && (t->kind == HOME_TILE_MONTH || (t->kind == HOME_TILE_MOST && mostGone()));
}

// The focused game's resume state for the hint (readyResume stats the SD card: once per focus change).
static void readyFocus(void) {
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
static MenuTabId pickGameTab(void) {
	return MenuTabs_pickGameTab(MenuTabs_isVisible(MENU_TAB_CONSOLES), MenuTabs_isVisible(MENU_TAB_GAMES));
}

// Whether X resumes the focused item: a game (Continue or a pin) with a save state while A starts fresh (Settings >
// System > A resumes off), as the Game Switcher's X; while A resumes X does nothing here (A is the resume).
static bool xResumes(const HomeTile* t) {
	return t && t->kind != HOME_TILE_TOOL && !plainDir(t) && focus_can_resume && !CFG_getAResumes();
}

// The latest stats, copied from the worker only when it published (HomeStats_gen): read several times a frame.
static HomeStats stats_seen;
static unsigned stats_seen_gen = 0;
static bool stats_seen_valid = false;

static bool currentStats(HomeStats* st) {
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
	sel_tw.active = false;
	scroll_from = scroll_to = 0;
	scroll_tw.active = false;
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
	memset(car_aspect, 0, sizeof(car_aspect));
	int at = had ? carFind(was.kind, was.ref, path) : -1;
	car_sel = at >= 0 ? at : HomeCar_initial(car_rows, car_n);
	if (at >= 0 && at != old_sel) {
		float d = (float)(at - old_sel);
		pos_from += d;
		pos_to += d;
		car_lit.from += at - old_sel;
		car_lit.to += at - old_sel;
	}
}

// The Carousel's row placed at once on its selection (a rebuild: no slide, no glide).
static void carRelayout(void) {
	pos_from = pos_to = (float)car_sel;
	slide_tw.active = false;
	sel_tw.active = false;
	scroll_from = scroll_to = 0;
	scroll_tw.active = false;
	car_snap = true;
}

// Set by ensureBuilt around a relayout for new data or a setting (gridRelayout keeps a motion under way then).
static bool grid_data_relayout = false;

// The scroll that shows the focused row, set at once (a rebuild doesn't animate); a bar tool keeps the scroll there was.
static void gridSnapScroll(void) {
	if (!bar_focus)
		scroll_to = HomeGrid_scrollFor(&grid, grid_sel);
	else if (scroll_to > grid.scroll_end)
		scroll_to = grid.scroll_end;
	if (scroll_to < 0)
		scroll_to = 0;
	scroll_from = scroll_to;
	scroll_tw.active = false;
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
					   bottomRow() ? BAR_HEIGHT : 0, prof.small_screen, built_art == HOME_GRID_ART_LANDSCAPE};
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
		sel_tw.active = false;
	}
	HomeRect nr = grid.n > 0 ? grid.tiles[grid_sel].r : old_r;
	bool same_place = fabsf(nr.x - old_r.x) < 0.5f && fabsf(nr.y - old_r.y) < 0.5f && fabsf(nr.w - old_r.w) < 0.5f &&
					  fabsf(nr.h - old_r.h) < 0.5f;
	if (keep && same_place) {
		float end = grid.scroll_end > 0 ? grid.scroll_end : 0;
		if (scroll_to > end)
			scroll_to = end;
		if (!scroll_tw.active)
			scroll_from = scroll_to;
		return;
	}
	if (keep && scroll_tw.active && !bar_focus) {
		float target = HomeGrid_scrollFor(&grid, grid_sel);
		if (fabsf(target - scroll_to) >= 0.5f) { // the row moved: on from where the page is now
			scroll_from = currentScroll();
			scroll_to = target;
			tweenStart(&scroll_tw);
			if (!scroll_tw.active)
				scroll_from = scroll_to;
		}
		return;
	}
	gridSnapScroll();
}

// The names' fonts fetched again from the body's sizes: each Minimal frame and each input-side use starts here, since
// the font cache may close a size another page evicted (the same pointer comes back while it stays cached).
static bool minFonts(void) {
	min_have_m = MinDraw_metricsFor(&min_body, &min_m);
	return min_have_m;
}

// The Minimal's body on this screen and bottom row, the selection kept in range and the names snapped to it; the names
// composed again on the next draw (their rows may hold other games now).
static void minRelayout(void) {
	MinBody_compute(screen->w, screen->h, pxPerDp(),
					UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).minimal_name_dp, BAR_HEIGHT,
					bottomRow() ? BAR_HEIGHT : 0, &min_body);
	minFonts();
	min_sel = HomeList_clampSel(min_sel, ngames, nshelf);
	pos_from = pos_to = (float)min_sel;
	min_glide.dir = 0;
	slide_tw.active = false;
	scroll_from = scroll_to = 0; // the Grid's scroll stays with it: the Minimal doesn't scroll
	scroll_tw.active = false;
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
	if (stats_wanted && !((style == HOME_STYLE_LIST && cont) || style == HOME_STYLE_MINIMAL)) {
		stats_wanted = false;
		if (CFG_getHomeStats()) // hidden, no stat card is drawn: nothing to count
			HomeStats_request();
	}
	shelvesRequestIfDue();
	// Home's own inputs only: a reset, the root list (the pins are borrowed from it) and the screen. Not the tab
	// generation: stepping tabs alone changes nothing Home shows.
	if (need_rebuild || built_root != ((Directory*)stack->items[0])->serial || built_w != screen->w ||
		built_h != screen->h || built_scale != homeScale() || built_style != CFG_getHomeStyle() ||
		built_bottom != (int)bottomRow()) {
		rebuild();
		shelvesRequestIfDue();
		return;
	}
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
static bool stamp_waiting = false;

// The game's info as Home shows it (Layouts > Home > INFO: the play time and the achievements each dropped while
// hidden), false while GameInfo hasn't got it yet (queued then) or with both hidden. Continue's is kept once it came
// (asked for on rebuild), so its card doesn't ask GameInfo again.
static bool infoFor(const char* path, GameInfo* out) {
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
static bool infoAhead(const char* path, GameInfo* out) {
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
// Tiles (each composed at 0,0 into its cached surface)

typedef enum { CARD_CONTINUE, // the Grid's Continue, Pick a game, pins, shelf games and cards (the Carousel's too)
			   CARD_PICK,
			   CARD_GAME,
			   CARD_SHELF,
			   CARD_MONTH,
			   CARD_MOST,
			   CARD_ALL,			  // the Carousel's All games
			   CARD_WELCOME,		  // the Carousel's Pick a game
			   CARD_TITLE } CardKind; // a Carousel game with no picture at all: its name (ref: its item)

#define GRID_RADIUS_DP 8.0f		  // the cards and the Grid's games
#define GRID_WIDE_RADIUS_DP 12.0f // Continue (or Pick a game in its place): rounder than the tiles beside it
#define GRID_EDGE_DP 1.0f
// A Carousel card's look in greyscale as a whole: a cut-out row's side item greying with the boxes (or'd into a look).
#define CARD_LOOK_GREY 0x10000
#define TITLE_TILE_W_DP 140.0f // a title card's insets scale with its width over this (never above 1, tiles.c)

// A title card is drawn whole by Tiles_draw, its corners and edge a game card's.
static int cardRadius(CardKind kind) {
	if (kind == CARD_TITLE)
		return 0;
	float dp = kind == CARD_CONTINUE || kind == CARD_PICK || kind == CARD_WELCOME ? GRID_WIDE_RADIUS_DP : GRID_RADIUS_DP;
	return (int)(dp * pxPerDp() + 0.5f);
}

static void tileBorder(SDL_Surface* s, int w, int h, CardKind kind) {
	int t = (int)(GRID_EDGE_DP * pxPerDp() + 0.5f);
	strokeRounded(s, 0, 0, w, h, cardRadius(kind), t > 0 ? t : 1, C_WHITE, BORDER_ALPHA);
}

// A plain (unselected) card's picture, already on s: grey at 25%, as over black, so the lit card stands out.
static void drainCard(SDL_Surface* s, int w, int h) {
	HomeArt_drain(s->pixels, w, h, s->pitch / 4, HOMEART_DRAIN_LEVEL);
}

// A card's text alpha: the lit look's own a, else the plain look's dimmed ink (white at 38%, so it reads under the lit
// card; the lines under a name at 70% of that).
#define DIM_NAME_A 97
#define DIM_SUB_A 68

// Lines of lh px centred as a block in (0, top, w, h), each line centred across.
static void drawCentredLines(SDL_Surface* s, TTF_Font* f, char lines[][LINE_MAX], int n, int lh, SDL_Color c, int a,
							 int w, int top, int h) {
	if (!f || n <= 0)
		return;
	int y = top + (h - n * lh) / 2;
	for (int i = 0; i < n; i++, y += lh) {
		int lw = textW(f, lines[i]);
		drawText(s, f, lines[i], c, (w - lw) / 2, y + (lh - TTF_FontHeight(f)) / 2, a);
	}
}

// Text in a line box of lh px whose top is y, centred in it.
static void drawInLine(SDL_Surface* s, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int lh) {
	if (f)
		drawText(s, f, text, c, x, y + (lh - TTF_FontHeight(f)) / 2, 255);
}

// The accent as 0xRRGGBB (the theme's alpha dropped).
static Uint32 accentRgb(void) {
	SDL_Color a = UI_accent();
	return (Uint32)a.r << 16 | (Uint32)a.g << 8 | a.b;
}

// Pick a game's background: an abstract picture (placeholder_art.c) in the accent's hue, made once per size and accent
// and kept (the card itself is cached too, so this runs on a size or accent change only). Two sizes kept, so a size
// change and back doesn't make it again.
static SDL_Surface* pick_art[2] = {NULL, NULL};
static Uint32 pick_art_rgb[2] = {0, 0};
static unsigned pick_art_lru[2] = {0, 0}, pick_art_clock = 0;

static void pickArtFree(void) {
	for (int i = 0; i < 2; i++) {
		if (pick_art[i])
			SDL_FreeSurface(pick_art[i]);
		pick_art[i] = NULL;
	}
}

static SDL_Surface* pickArt(int w, int h) {
	Uint32 rgb = accentRgb();
	int i = -1;
	for (int k = 0; k < 2 && i < 0; k++)
		if (pick_art[k] && pick_art[k]->w == w && pick_art[k]->h == h)
			i = k;
	if (i < 0) // else the empty or least recently used one
		i = !pick_art[0] ? 0 : !pick_art[1]						? 1
						   : pick_art_lru[0] <= pick_art_lru[1] ? 0
																: 1;
	pick_art_lru[i] = ++pick_art_clock;
	SDL_Surface* art = pick_art[i];
	if (art && art->w == w && art->h == h && pick_art_rgb[i] == rgb)
		return art;
	if (art && (art->w != w || art->h != h)) {
		SDL_FreeSurface(art);
		art = pick_art[i] = NULL;
	}
	if (!art)
		art = pick_art[i] = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!art)
		return NULL;
	SDL_LockSurface(art);
	PlaceholderArt_renderRgb(art->pixels, w, h, art->pitch / 4, "nx-pick-a-game", rgb);
	SDL_UnlockSurface(art);
	SDL_SetSurfaceBlendMode(art, SDL_BLENDMODE_NONE);
	pick_art_rgb[i] = rgb;
	return art;
}

// Pick a game (nothing played yet): the accent's abstract picture full-bleed, the mark over it at 10%, the title and
// its line in white and grey; plain, the picture grey and the text dimmed, as Continue's.
static void composePick(SDL_Surface* s, int w, int h, bool lit) {
	SDL_Surface* art = pickArt(w, h);
	int name_a = lit ? 255 : DIM_NAME_A, sub_a = lit ? 255 : DIM_SUB_A;
	if (art) {
		SDL_BlitSurface(art, NULL, s, &(SDL_Rect){0, 0, w, h});
		if (!lit)
			drainCard(s, w, h);
	} else
		SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	// the mark's ink (the PNG is cropped to it) 60% of the card tall, its width following
	SDL_Surface* mark = MenuArt_get("nx_mark.png", w, (int)(h * 0.6f));
	if (mark) {
		SDL_SetSurfaceAlphaMod(mark, 26); // white at 10%
		SDL_BlitSurface(mark, NULL, s, &(SDL_Rect){(w - mark->w) / 2, (h - mark->h) / 2});
		SDL_SetSurfaceAlphaMod(mark, 255);
	}
	// heights first, then each font fetched again right before it draws (a font is only good until the next
	// UIFont_get)
	TTF_Font* big = UIFont_get(homeSp(24), false);
	int big_h = big ? TTF_FontHeight(big) : 0;
	TTF_Font* small = UIFont_get(homeSp(14), false);
	int small_h = small ? TTF_FontHeight(small) : 0;
	if (big_h > 0 && small_h > 0) {
		const char* title = "Pick a game";
		const char* sub = "Nothing played yet";
		int gap = homeDp(4);
		int y = (h - (big_h + gap + small_h)) / 2;
		big = UIFont_get(homeSp(24), false);
		drawText(s, big, title, C_WHITE, (w - textW(big, title)) / 2, y, name_a);
		y += big_h + gap;
		small = UIFont_get(homeSp(14), false);
		drawText(s, small, sub, lit ? C_GREY : C_WHITE, (w - textW(small, sub)) / 2, y, sub_a);
	}
}

// The Grid's picture kind for its tiles (Layouts > Home > Art type, as the Grid was built).
static HomeArtTile gridArtKind(void) {
	return built_art == HOME_GRID_ART_LANDSCAPE ? HOMEART_TILE_LANDSCAPE : HOMEART_TILE_SQUARE;
}

// The Most played card's picture kind: the Grid's Art type's on the Grid, else square.
static HomeArtTile mostArtKind(void) {
	return gridMode() ? gridArtKind() : HOMEART_TILE_SQUARE;
}

// A Grid picture already on s at (x, y, w, h), at its look: HOMEGRID_ART_COLOUR leaves it as it is (HomeArt_drain at
// 256 would turn it grey at full brightness), any other level greys it.
static void gridGrey(SDL_Surface* s, int x, int y, int w, int h, int level) {
	if (level == HOMEGRID_ART_COLOUR || w <= 0 || h <= 0)
		return;
	HomeArt_drain((unsigned*)((Uint8*)s->pixels + y * s->pitch) + x, w, h, s->pitch / 4, level);
}

// A game with no picture at all: its name centred, 15 sp, smaller (to 11) until its longest word fits, up to 3 lines.
static void drawTitleCard(SDL_Surface* s, int w, int h, Entry* e) {
	int side = px(CONT_INSET);
	float sp = Tiles_fitWordsSp(View_displayName(e), homeSp(15), homeSp(11), false, w - 2 * side);
	TTF_Font* f = UIFont_get(sp, false);
	if (!f)
		return;
	float lh = NX_SP(sp) * 1.15f;
	int max_lines = (int)floorf(h / lh);
	if (max_lines > 3)
		max_lines = 3;
	if (max_lines < 1)
		max_lines = 1;
	char lines[3][LINE_MAX];
	int nl = wrapLines(f, View_displayName(e), w - 2 * side, max_lines, lines);
	drawCentredLines(s, f, lines, nl, (int)(lh + 0.5f), C_WHITE, 255, w, 0, h);
}

// Continue on the Grid: its picture alone (the name line names it): the resume frame, else the screenshot, else the
// abstract picture; none at all, the title card.
static void composeContinue(SDL_Surface* s, int w, int h, int level) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	SDL_Surface* pic = NULL;
	HomeArtState st = HomeArt_continue(cont->path, cont_preview[0] ? cont_preview : NULL, w, h, 0, &pic);
	if (pic) {
		SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){0, 0});
		gridGrey(s, 0, 0, w, h, level);
	} else if (st == HOMEART_NONE) {
		drawTitleCard(s, w, h, cont);
	}
}

// A pinned or shelf game on the Grid: its picture alone (HomeArt_tile, the Art type's kind); none at all, the title
// card.
static void composeGame(SDL_Surface* s, int w, int h, int level, Entry* e) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	SDL_Surface* pic = NULL;
	HomeArtState st = e ? HomeArt_tile(e->path, gridArtKind(), w, h, &pic) : HOMEART_NONE;
	if (pic) {
		SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){0, 0});
		gridGrey(s, 0, 0, w, h, level);
	} else if (st == HOMEART_NONE && e) {
		drawTitleCard(s, w, h, e);
	}
}

///////////////////////////////////////
// The Grid's cards (This month, Most played): sizes in dp (pxPerDp) and sp (NX_SP); a card under 150 dp wide takes
// the small text sizes

#define CARD_PAD_DP 10.0f
#define CARD_CELL_GAP_DP 3.0f
#define CARD_ART_TOP_DP 26.0f  // the title band over the Most played card's picture
#define CARD_TOP_FADE_DP 28.0f // the band melting into the picture under it
#define CARD_GRID_TOP_DP 28.0f // This month's day grid, under its title
#define CARD_FADE_SHARE 0.55f  // the bottom fade, of the card's height
#define CARD_SMALL_DP 150.0f

static bool cardSmall(int w) {
	return w / pxPerDp() < CARD_SMALL_DP;
}

// The cards' fades: black down rows [y0, y0 + n) of s at the stops' alphas (t from 0 at y0 to 1 at the last row,
// linear between them).
static void cardGradient(SDL_Surface* s, int w, int y0, int n, const float* t, const float* a, int nstops) {
	for (int r = 0; r < n; r++) {
		float u = n > 1 ? (float)r / (n - 1) : 0.0f;
		int k = 0;
		while (k < nstops - 2 && u > t[k + 1])
			k++;
		float span = t[k + 1] - t[k], f = span > 0 ? clamp01((u - t[k]) / span) : 1.0f;
		float alpha = a[k] + (a[k + 1] - a[k]) * f;
		if (alpha > 0.0f)
			UI_dimRect(s, &(SDL_Rect){0, y0 + r, w, 1}, (Uint8)(alpha * 255.0f + 0.5f));
	}
}

// The cards' bottom fade, so the text over it reads: clear, 85% at 55% of its height, black at the foot.
static void cardBottomFade(SDL_Surface* s, int w, int h) {
	static const float t[] = {0.0f, 0.55f, 1.0f}, a[] = {0.0f, 0.85f, 1.0f};
	int n = (int)(h * CARD_FADE_SHARE + 0.5f);
	cardGradient(s, w, h - n, n, t, a, 3);
}

// The stat cards' text at a size of theirs: on the Grid sp, in the regular face, as it always drew them; on the
// Carousel the size read as dp, in the bold face, as its own cards beside them.
static TTF_Font* cardSizeFont(float size) {
	return carousel() ? UIFont_getPx(dpPx(size), true) : UIFont_get(size, false);
}

// A line box of the stat cards at a size of theirs (cardSizeFont's units), px.
static int cardSizePx(float size) {
	return carousel() ? dpPx(size) : NX_SP(size);
}

// A line of card text at size (cardSizeFont), its top at y, cut with "..." to max_w.
static void cardText(SDL_Surface* s, float size, const char* text, SDL_Color c, int x, int y, int max_w) {
	TTF_Font* f = cardSizeFont(size);
	if (!f || !text || !text[0])
		return;
	char line[LINE_MAX];
	ellipsize(f, text, line, max_w);
	drawText(s, f, line, c, x, y, 255);
}

static int cardTextH(float size) {
	TTF_Font* f = cardSizeFont(size);
	return f ? TTF_FontHeight(f) : 0;
}

// This month: its title, the month's days 7 a row from the 1st (across under the title on a square card, its bottom
// fading under the text; on a landscape card on the right, centred top to bottom), the month's time and the
// achievements bottom-left. Selected (lit), the played days and today in the accent. Its days keep their look
// whatever Appearance > Unselected art says (a cut-out row greys the card as a whole, as its boxes).
static void composeMonth(SDL_Surface* s, int w, int h, bool lit) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	HomeStats st;
	currentStats(&st);
	float dp = pxPerDp(), pad = CARD_PAD_DP * dp, gap = CARD_CELL_GAP_DP * dp;
	bool small = cardSmall(w), wide = w > h * 1.4f;
	int text_right = w - (int)(pad + 0.5f);
	if (st.ready) {
		float cell, gx, gy;
		if (wide) {
			cell = (h - (CARD_ART_TOP_DP + CARD_PAD_DP + 4 * CARD_CELL_GAP_DP) * dp) / 5;
			float gw = 7 * cell + 6 * gap, gh = 5 * cell + 4 * gap;
			gx = w - pad - gw;
			gy = (h - gh) / 2;
			text_right = (int)(gx - pad + 0.5f);
		} else {
			cell = (w - 2 * pad - 6 * gap) / 7;
			gx = pad;
			gy = CARD_GRID_TOP_DP * dp;
		}
		int days = HomeStats_monthDays(st.window_start);
		for (int i = 0; i < days && i < HOME_DAYS; i++) {
			bool accent = false;
			int a = HomeStats_cellAlpha(&st, i, lit, &accent);
			float x = gx + (i % 7) * (cell + gap), y = gy + (i / 7) * (cell + gap);
			int x0 = (int)lroundf(x), y0 = (int)lroundf(y);
			int cw = (int)lroundf(x + cell) - x0, ch = (int)lroundf(y + cell) - y0;
			fillRounded(s, x0, y0, cw, ch, (int)lroundf(cell * 0.2f), accent ? cardBg(true) : C_WHITE, a);
		}
		if (!wide)
			cardBottomFade(s, w, h);
	}
	int x = (int)(pad + 0.5f), room = text_right - x;
	cardText(s, small ? 11 : 12, "This month", C_GREY, x, x, room);
	char value[64], ach[64] = "";
	bool played = st.ready && st.total > 0;
	if (!st.ready)
		snprintf(value, sizeof(value), PENDING);
	else if (played)
		GameInfo_durationText(st.total, value, sizeof(value));
	else
		snprintf(value, sizeof(value), "No play yet");
	if (played && CFG_getRAEnable() && CFG_getRAAuthenticated())
		snprintf(ach, sizeof(ach), "%d achievements", st.unlocks < 0 ? 0 : st.unlocks);
	float value_sp = small ? 17 : 20;
	int bottom = h - (int)(pad + 0.5f);
	if (ach[0]) {
		bottom -= cardTextH(11);
		cardText(s, 11, ach, C_GREY, x, bottom, room);
	}
	cardText(s, value_sp, value, played || !st.ready ? C_WHITE : C_GREY, x, bottom - cardTextH(value_sp), room);
}

// Most played this month: the title band, the game's picture from under it (greyed at the card's level, as any game
// picture), its top melting into the band, the bottom fade under the cleaned title (up to 2 lines) and its time this
// month. Pending: an ellipsis for the name and no picture.
static void composeMost(SDL_Surface* s, int w, int h, int level) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	HomeStats st;
	currentStats(&st);
	float dp = pxPerDp();
	bool small = cardSmall(w);
	int art_top = (int)(CARD_ART_TOP_DP * dp + 0.5f), pad = (int)(CARD_PAD_DP * dp + 0.5f);
	SDL_Surface* pic = NULL;
	if (most_entry && h > art_top)
		HomeArt_tile(most_entry->path, mostArtKind(), w, h - art_top, &pic);
	if (pic) {
		SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){0, art_top});
		gridGrey(s, 0, art_top, w, h - art_top, level);
		static const float t[] = {0.0f, 0.45f, 1.0f}, a[] = {1.0f, 0.6f, 0.0f};
		cardGradient(s, w, art_top, (int)(CARD_TOP_FADE_DP * dp + 0.5f), t, a, 3);
	}
	cardBottomFade(s, w, h);
	int room = w - 2 * pad;
	cardText(s, small ? 11 : 12, "Most played", C_GREY, pad, (int)(8 * dp + 0.5f), room);
	bool known = st.ready && st.ntop > 0;
	char name[256] = PENDING, when[64] = "";
	if (known) {
		HomeStrip_cleanTitle(st.top[0].title, name, sizeof(name));
		char d[48];
		GameInfo_durationText(st.top[0].seconds, d, sizeof(d));
		snprintf(when, sizeof(when), "%s this month", d);
	}
	int bottom = h - pad;
	if (when[0]) {
		bottom -= cardTextH(11);
		cardText(s, 11, when, C_GREY, pad, bottom, room);
	}
	float name_sp = small ? 14 : 16;
	int lh = cardSizePx(small ? 17 : 19);
	TTF_Font* f = cardSizeFont(name_sp);
	if (f) {
		char lines[2][LINE_MAX];
		int nl = wrapLines(f, name, room, 2, lines);
		int fh = TTF_FontHeight(f);
		for (int i = 0; i < nl; i++) // the lines' boxes stacked up from the time, each line centred in its box
			drawText(s, f, lines[i], C_WHITE, pad, bottom - (nl - i) * lh + (lh - fh) / 2, 255);
	}
}

// The tool's bundled icon (the one mapping, in tiles.c): by its shown name, else its pak's file name, else the
// unknown-tool icon.
static const char* toolIcon(Entry* e) {
	const char* file = Tiles_toolIcon(View_displayName(e));
	if (!file) {
		const char* slash = strrchr(e->path, '/');
		file = Tiles_toolIcon(slash ? slash + 1 : e->path);
	}
	return file ? file : TILE_UNKNOWN_TOOL_ICON;
}

///////////////////////////////////////
// The Carousel's own cards (All games, Pick a game): sizes in dp, their text too (px = dp × pxPerDp)

#define ALL_PAD_DP 12.0f
#define ALL_TITLE_DP 12.0f
#define ALL_TITLE_TOP_DP 8.0f
#define ALL_COUNT_DP 34.0f
#define ALL_COUNT_LINE_DP 38.0f
#define ALL_SUB_DP 12.0f
#define WELCOME_PAD_DP 16.0f
#define WELCOME_GAP_DP 6.0f
#define WELCOME_TITLE_DP 22.0f
#define WELCOME_TITLE_LINE_DP 26.0f
#define WELCOME_SUB_DP 13.0f
static const SDL_Color C_PANEL = {0x12, 0x12, 0x12, 255}; // a mosaic cell's ground while its picture loads

// The font at dp's px, bold (the cards' weight); its height in *h when h is set.
static TTF_Font* cardFont(float dp, bool bold, int* h) {
	TTF_Font* f = UIFont_getPx(dpPx(dp), bold);
	if (h)
		*h = f ? TTF_FontHeight(f) : 0;
	return f;
}

// The library's count: the shelves' last result ("" before the first one).
static bool libraryGames(int* games) {
	*games = shelf_cands.games;
	return shelf_gen != 0;
}

// The All games card's mosaic cell k (2 x 2 from art_top, gap apart): its rect.
static SDL_Rect mosaicCell(int w, int h, int art_top, int gap, int k) {
	int cw = (w - gap) / 2, ch = (h - art_top - gap) / 2;
	int col = k % 2, row = k / 2;
	return (SDL_Rect){col ? cw + gap : 0, art_top + (row ? ch + gap : 0), col ? w - cw - gap : cw,
					  row ? h - art_top - ch - gap : ch};
}

// All games: four recent games' pictures as a 2 x 2 mosaic under the title band, 3 dp of black between them (greyed at
// the card's level, as any game picture), the band melting into them, then the bottom fade under the library's
// count and "games · N consoles".
static void composeAll(SDL_Surface* s, int w, int h, int level) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	float dp = pxPerDp();
	int art_top = (int)(CARD_ART_TOP_DP * dp + 0.5f), gap = (int)(CARD_CELL_GAP_DP * dp + 0.5f);
	for (int k = 0; k < 4 && h > art_top + gap; k++) {
		SDL_Rect r = mosaicCell(w, h, art_top, gap, k);
		if (r.w <= 0 || r.h <= 0)
			continue;
		SDL_FillRect(s, &r, SDL_MapRGBA(s->format, C_PANEL.r, C_PANEL.g, C_PANEL.b, 255));
		SDL_Surface* pic = NULL;
		if (k < nmosaic)
			HomeArt_tile(mosaic[k], HOMEART_TILE_SQUARE, r.w, r.h, &pic);
		if (pic)
			SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){r.x, r.y});
	}
	if (h > art_top)
		gridGrey(s, 0, art_top, w, h - art_top, level);
	static const float t[] = {0.0f, 0.45f, 1.0f}, a[] = {1.0f, 0.6f, 0.0f};
	cardGradient(s, w, art_top, (int)(CARD_TOP_FADE_DP * dp + 0.5f), t, a, 3);
	cardBottomFade(s, w, h);
	int pad = dpPx(ALL_PAD_DP), room = w - 2 * pad;
	char line[LINE_MAX];
	TTF_Font* f = cardFont(ALL_TITLE_DP, true, NULL);
	if (f) {
		ellipsize(f, "All games", line, room);
		drawText(s, f, line, C_GREY, pad, dpPx(ALL_TITLE_TOP_DP), 255);
	}
	int games = 0, sub_h = 0;
	char count[32], sub[64];
	if (libraryGames(&games))
		snprintf(count, sizeof(count), "%d", games);
	else
		snprintf(count, sizeof(count), PENDING);
	snprintf(sub, sizeof(sub), "games" HOMENAME_SEP "%d consoles", Content_consoleCount());
	int bottom = h - pad;
	f = cardFont(ALL_SUB_DP, true, &sub_h);
	if (f) {
		ellipsize(f, sub, line, room);
		drawText(s, f, line, C_GREY, pad, bottom - sub_h, 255);
	}
	int count_h = 0, lh = dpPx(ALL_COUNT_LINE_DP);
	f = cardFont(ALL_COUNT_DP, true, &count_h);
	if (f) { // in its line box over the line under it
		ellipsize(f, count, line, room);
		drawText(s, f, line, C_WHITE, pad, bottom - sub_h - lh + (lh - count_h) / 2, 255);
	}
}

// Pick a game (nothing played yet): "N games ready" and where the last game will wait, at the card's foot.
static void composeWelcome(SDL_Surface* s, int w, int h) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	int pad = dpPx(WELCOME_PAD_DP), room = w - 2 * pad, sub_h = 0;
	TTF_Font* f = cardFont(WELCOME_SUB_DP, true, &sub_h);
	if (!f || room <= 0)
		return;
	char lines[2][LINE_MAX];
	int nl = wrapLines(f, "The last game you play waits here", room, 2, lines);
	int y = h - pad - nl * sub_h;
	for (int i = 0; i < nl; i++)
		drawText(s, f, lines[i], C_GREY, pad, y + i * sub_h, 255);
	int games = 0, title_h = 0, lh = dpPx(WELCOME_TITLE_LINE_DP);
	char title[64], line[LINE_MAX];
	if (libraryGames(&games))
		snprintf(title, sizeof(title), "%d games ready", games);
	else
		snprintf(title, sizeof(title), PENDING);
	f = cardFont(WELCOME_TITLE_DP, true, &title_h);
	if (f) {
		int top = y - dpPx(WELCOME_GAP_DP) - lh;
		ellipsize(f, title, line, room);
		drawText(s, f, line, C_WHITE, pad, top + (lh - title_h) / 2, 255);
	}
}

///////////////////////////////////////
// Card cache

#define CARD_CACHE_MAX 48

typedef struct {
	bool used;
	CardKind kind;
	int ref, w, h;
	float scale;
	int look;	  // the Carousel's plain (0) or lit (1); the Grid's grey level, or This month's and Pick a game's lit
	Uint32 stamp; // what the card shows (see cardStamp)
	Uint32 epoch; // stampEpoch() when stamp was taken
	bool settled; // nothing stamp read was still on its way: kept while the epoch holds
	bool full;	  // the composed look is a settled one (cachedCard holds it while its game's lookups come back)
	Uint32 ident; // its game's path (cardIdent)
	unsigned lru;
	SDL_Surface* surf;
} CardSlot;

static CardSlot card_cache[CARD_CACHE_MAX];
static unsigned card_lru = 0;

static void cardCacheClear(void) {
	for (int i = 0; i < CARD_CACHE_MAX; i++) {
		GFX_freeSurfaceAndTexture(card_cache[i].surf); // a Carousel card may have its sprite texture
		card_cache[i] = (CardSlot){0};
	}
}

// Every tile in two looks (a crossfade's). The Carousel composes only its own cards and the games with no picture.
static int cardCacheLimit(void) {
	int n = carousel() ? 2 * car_n + 4 : 2 * grid.n + 2;
	return n < CARD_CACHE_MAX ? n : CARD_CACHE_MAX;
}

// Home's stamps hash a NULL string as "" (View_fnvStr's Grid rule hashes it apart): kept, so the card stamps don't
// change.
static Uint32 fnvStr(Uint32 h, const char* s) {
	return View_fnvStr(h, s ? s : "");
}


// gen = HomeArt_lastGen() of pic's lookup: a re-decoded art (after HomeArt_forget) may reuse the old pointer
static Uint32 artStamp(Uint32 h, HomeArtState st, SDL_Surface* pic, unsigned gen) {
	if (st == HOMEART_LOADING)
		stamp_waiting = true;
	h = View_fnv(h, &st, sizeof(st));
	h = View_fnv(h, &gen, sizeof(gen));
	return View_fnv(h, &pic, sizeof(pic));
}
// What a settled card's stamp is kept against: Home's own changes (rebuild, relayout, a show), a picture loaded or
// forgotten, the wall-clock minute (the relative "Today" / "3 days ago", a wake from sleep), Layouts > Home > INFO and
// the theme's accent. Cheap (no lock), so cachedCard skips cardStamp's lookups (HomeArt's mutex and slot compares,
// GameInfo's, the names) for every visible card every frame.
static Uint32 stampEpoch(void) {
	Uint32 e = 2166136261u;
	e = View_fnv(e, &card_epoch, sizeof(card_epoch));
	unsigned art = HomeArt_changes();
	e = View_fnv(e, &art, sizeof(art));
	long long minute = (long long)time(NULL) / 60;
	e = View_fnv(e, &minute, sizeof(minute));
	bool info[2] = {CFG_getInfoAch(INFO_PAGE_HOME), CFG_getInfoTime(INFO_PAGE_HOME)};
	e = View_fnv(e, info, sizeof(info));
	SDL_Color bg = cardBg(true), ink = cardInk(true);
	e = View_fnv(e, &bg, sizeof(bg));
	return View_fnv(e, &ink, sizeof(ink));
}

// A stamp of the data a card's composition reads (the same lookups compose does, all cached and cheap). The cache
// outlives rebuilds (and so Home visits), so this must cover every input compose reads beyond the slot's key (kind, ref,
// w, h, homeScale(), look).
static Uint32 cardStamp(CardKind kind, int ref, int w, int h, int look) {
	Uint32 hs = 2166136261u;
	SDL_Surface* pic = NULL;
	// the accent, where a look draws in it: This month's lit days, a title card's lit ink (Pick a game's picture stamps
	// its own); the game levels never use it
	if ((look & ~CARD_LOOK_GREY) && (kind == CARD_MONTH || kind == CARD_TITLE)) {
		SDL_Color bg = cardBg(true), ink = cardInk(true);
		hs = View_fnv(hs, &bg, sizeof(bg));
		hs = View_fnv(hs, &ink, sizeof(ink));
	}
	switch (kind) {
	case CARD_CONTINUE: {
		HomeArtState as = HomeArt_continue(cont->path, cont_preview[0] ? cont_preview : NULL, w, h, 0, &pic);
		hs = artStamp(hs, as, pic, HomeArt_lastGen()); // right after the lookup it describes
		hs = fnvStr(hs, cont->path);
		hs = fnvStr(hs, cont_preview);
		hs = fnvStr(hs, View_displayName(cont));
		break;
	}
	case CARD_PICK: {
		Uint32 rgb = accentRgb(); // its picture is in the accent
		hs = View_fnv(hs, &rgb, sizeof(rgb));
		break;
	}
	case CARD_GAME:
	case CARD_SHELF: {
		Entry* e = kind == CARD_GAME ? games[ref] : shelf_games[ref];
		HomeArtTile art = gridArtKind();
		HomeArtState as = HomeArt_tile(e->path, art, w, h, &pic);
		hs = artStamp(hs, as, pic, HomeArt_lastGen()); // right after the lookup it describes
		hs = View_fnv(hs, &art, sizeof(art));
		hs = fnvStr(hs, e->path);
		hs = fnvStr(hs, View_displayName(e));
		break;
	}
	case CARD_MONTH:
	case CARD_MOST: {
		HomeStats st;
		currentStats(&st);
		int v[6] = {st.ready, st.today, st.total, st.unlocks, CFG_getRAEnable() && CFG_getRAAuthenticated(),
					carousel()}; // the text's units (cardSizeFont)
		hs = View_fnv(hs, v, sizeof(v));
		if (kind == CARD_MONTH) {
			hs = View_fnv(hs, st.days, sizeof(st.days));
			hs = View_fnv(hs, &st.window_start, sizeof(st.window_start));
			break;
		}
		bool known = st.ready && st.ntop > 0;
		hs = fnvStr(hs, known ? st.top[0].path : "");
		hs = fnvStr(hs, known ? st.top[0].title : "");
		int secs = known ? st.top[0].seconds : 0;
		hs = View_fnv(hs, &secs, sizeof(secs));
		hs = fnvStr(hs, most_entry ? most_entry->path : "");
		int art_top = (int)(CARD_ART_TOP_DP * pxPerDp() + 0.5f);
		if (most_entry && h > art_top) {
			HomeArtTile art = mostArtKind();
			HomeArtState as = HomeArt_tile(most_entry->path, art, w, h - art_top, &pic);
			hs = artStamp(hs, as, pic, HomeArt_lastGen());
			hs = View_fnv(hs, &art, sizeof(art));
		}
		break;
	}
	case CARD_ALL: {
		int v[3] = {shelf_cands.games, shelf_gen != 0, Content_consoleCount()};
		hs = View_fnv(hs, v, sizeof(v));
		float dp = pxPerDp();
		int art_top = (int)(CARD_ART_TOP_DP * dp + 0.5f), gap = (int)(CARD_CELL_GAP_DP * dp + 0.5f);
		for (int k = 0; k < nmosaic && h > art_top + gap; k++) {
			SDL_Rect r = mosaicCell(w, h, art_top, gap, k);
			HomeArtState as = HomeArt_tile(mosaic[k], HOMEART_TILE_SQUARE, r.w, r.h, &pic);
			hs = artStamp(hs, as, pic, HomeArt_lastGen());
			hs = fnvStr(hs, mosaic[k]);
		}
		break;
	}
	case CARD_WELCOME: {
		int v[2] = {shelf_cands.games, shelf_gen != 0};
		hs = View_fnv(hs, v, sizeof(v));
		break;
	}
	case CARD_TITLE: {
		Entry* e = carEntry(ref);
		hs = fnvStr(hs, e ? e->path : "");
		hs = fnvStr(hs, e ? View_displayName(e) : "");
		break;
	}
	}
	return hs;
}

// A Carousel game with no picture at all (HomeArt couldn't make one): its name as a game list's card shows it, on a
// clear ground (its rounded base leaves the corners clear).
static void composeTitle(SDL_Surface* s, int w, int h, bool lit, int i) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, 0);
	Entry* e = carEntry(i);
	if (!e)
		return;
	float k = w / pxPerDp() / TITLE_TILE_W_DP;
	TileSpec t = {.kind = TILE_TITLE, .name = View_displayName(e), .carousel = true, .drained = true};
	t.scale = k > 1.0f ? 1.0f : k;
	Tiles_draw(s, (SDL_Rect){0, 0, w, h}, &t, lit ? 1.0f : 0.0f);
}

static void composeCardKind(SDL_Surface* s, CardKind kind, int w, int h, int grey_look, int ref) {
	PLAT_freeSurfaceTexture(s); // a Carousel card's sprite texture holds the old look: made again on its next use
	SDL_SetClipRect(s, &(SDL_Rect){0, 0, w, h});
	int look = grey_look & ~CARD_LOOK_GREY;
	switch (kind) {
	case CARD_CONTINUE:
		composeContinue(s, w, h, look);
		break;
	case CARD_PICK:
		composePick(s, w, h, look != 0);
		break;
	case CARD_GAME:
		composeGame(s, w, h, look, games[ref]);
		break;
	case CARD_SHELF:
		composeGame(s, w, h, look, shelf_games[ref]);
		break;
	case CARD_MONTH:
		composeMonth(s, w, h, look != 0);
		break;
	case CARD_MOST:
		composeMost(s, w, h, look);
		break;
	case CARD_ALL:
		composeAll(s, w, h, look);
		break;
	case CARD_WELCOME:
		composeWelcome(s, w, h);
		break;
	case CARD_TITLE:
		composeTitle(s, w, h, look != 0, ref);
		break;
	}
	if (kind != CARD_TITLE) { // a title card has a game card's own
		tileBorder(s, w, h, kind);
		maskCorners(s, w, h, cardRadius(kind));
	}
	if (grey_look & CARD_LOOK_GREY) // the whole card in greyscale, its text and This month's accent included
		HomeArt_drain(s->pixels, w, h, s->pitch / 4, HOMEGRID_ART_COLOUR);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
}

// The game a card shows, hashed (0 for Pick a game).
static Uint32 cardIdent(CardKind kind, int ref) {
	const char* path = NULL;
	if (kind == CARD_CONTINUE)
		path = cont ? cont->path : NULL;
	else if (kind == CARD_GAME)
		path = games[ref]->path;
	else if (kind == CARD_TITLE)
		path = carEntry(ref) ? carEntry(ref)->path : NULL;
	else if (kind == CARD_SHELF)
		path = shelf_games[ref]->path;
	else if (kind == CARD_MOST)
		path = most_entry ? most_entry->path : NULL;
	return path ? fnvStr(2166136261u, path) : 0;
}

// The card's cached surface for this look, recomposed only when its key changed. A settled card's stamp is kept while
// stampEpoch() holds; one still waiting on a lookup is stamped again each frame until it settles. A settled look of the
// same game is held while a lookup comes back again (its picture evicted while the card kept its stamp, a fetched
// picture after HomeArt_forget, its info evicted from GameInfo's cache), so it never flashes to its loading look.
static SDL_Surface* cachedCard(CardKind kind, int ref, int w, int h, int look) {
	if (kind == CARD_PICK || kind == CARD_MONTH || kind == CARD_MOST || kind == CARD_ALL || kind == CARD_WELCOME)
		ref = -1;
	Uint32 epoch = stampEpoch();
	CardSlot* victim = NULL;
	int used = 0;
	for (int i = 0; i < CARD_CACHE_MAX; i++) {
		CardSlot* c = &card_cache[i];
		if (!c->used) {
			if (!victim || victim->used)
				victim = c;
			continue;
		}
		used++;
		if (c->kind == kind && c->ref == ref && c->w == w && c->h == h && c->scale == homeScale() && c->look == look) {
			if (!c->settled || c->epoch != epoch) {
				stamp_waiting = false;
				Uint32 stamp = cardStamp(kind, ref, w, h, look);
				bool waiting = stamp_waiting;
				Uint32 ident = cardIdent(kind, ref);
				bool hold = waiting && c->full && c->ident == ident;
				if (c->stamp != stamp && !hold) { // same card, new content: recompose in place
					c->stamp = stamp;
					c->full = !waiting;
					composeCardKind(c->surf, kind, w, h, look, ref);
				}
				c->settled = !waiting;
				c->epoch = epoch;
				c->ident = ident;
			}
			c->lru = ++card_lru;
			return c->surf;
		}
		if (!victim || (victim->used && c->lru < victim->lru))
			victim = c;
	}
	// a free slot while under the limit, else the least recently used card
	if (victim && !victim->used && used >= cardCacheLimit()) {
		victim = NULL;
		for (int i = 0; i < CARD_CACHE_MAX; i++)
			if (card_cache[i].used && (!victim || card_cache[i].lru < victim->lru))
				victim = &card_cache[i];
	}
	if (!victim)
		return NULL;
	if (victim->surf && (victim->surf->w != w || victim->surf->h != h)) {
		GFX_freeSurfaceAndTexture(victim->surf);
		victim->surf = NULL;
	}
	if (!victim->surf)
		victim->surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!victim->surf) {
		victim->used = false;
		return NULL;
	}
	SDL_Surface* surf = victim->surf;
	stamp_waiting = false;
	Uint32 stamp = cardStamp(kind, ref, w, h, look);
	*victim = (CardSlot){.used = true, .kind = kind, .ref = ref, .w = w, .h = h, .scale = homeScale(), .look = look, .stamp = stamp, .epoch = epoch, .settled = !stamp_waiting, .full = !stamp_waiting, .ident = cardIdent(kind, ref), .lru = ++card_lru, .surf = surf};
	composeCardKind(surf, kind, w, h, look, ref);
	return surf;
}

// A cached card at (r.x, r.y): the four corner squares (the only pixels with alpha, see maskCorners) through SDL's
// blend, the opaque rest through UI_blitOpaque. under (optional, see UI_blitOpaque): the card's other look, drawn in the
// same pass with surf at alpha over it. dim: black at that alpha over the card (the Carousel's neighbours), the corners
// through a colour mod so the clear around them stays clear. radius: the corners the card was composed with
// (cardRadius).
static void blitCardOver(SDL_Surface* dst, SDL_Surface* surf, SDL_Surface* under, SDL_Rect r, int alpha, Uint8 dim,
						 int radius) {
	if (!surf || alpha <= 0)
		return;
	if (under && (under->w != surf->w || under->h != surf->h))
		under = NULL;
	if (alpha > 255)
		alpha = 255;
	int w = surf->w, h = surf->h;
	int rad = clampRadius(radius, w, h);
	Uint8 cm = (Uint8)(255 - dim);
	if (rad > 0) {
		if (under) {
			SDL_SetSurfaceColorMod(under, cm, cm, cm);
			for (int j = 0; j < 2; j++)
				for (int i = 0; i < 2; i++) {
					int x = i ? w - rad : 0, y = j ? h - rad : 0;
					SDL_BlitSurface(under, &(SDL_Rect){x, y, rad, rad}, dst, &(SDL_Rect){r.x + x, r.y + y});
				}
			SDL_SetSurfaceColorMod(under, 255, 255, 255);
		}
		SDL_SetSurfaceAlphaMod(surf, (Uint8)alpha);
		SDL_SetSurfaceColorMod(surf, cm, cm, cm);
		int xs[2] = {0, w - rad}, ys[2] = {0, h - rad};
		for (int j = 0; j < 2; j++)
			for (int i = 0; i < 2; i++)
				SDL_BlitSurface(surf, &(SDL_Rect){xs[i], ys[j], rad, rad}, dst, &(SDL_Rect){r.x + xs[i], r.y + ys[j]});
		SDL_SetSurfaceAlphaMod(surf, 255);
		SDL_SetSurfaceColorMod(surf, 255, 255, 255);
	}
	SDL_Rect parts[3] = {{rad, 0, w - 2 * rad, rad},		// top, between the corners
						 {0, rad, w, h - 2 * rad},			// the full-width middle
						 {rad, h - rad, w - 2 * rad, rad}}; // bottom
	for (int i = 0; i < 3; i++) {
		SDL_Rect p = parts[i];
		UI_blitOpaque(surf, under, p.x, p.y, p.w, p.h, dst, r.x + p.x, r.y + p.y, alpha);
		if (dim)
			UI_dimRect(dst, &(SDL_Rect){r.x + p.x, r.y + p.y, p.w, p.h}, dim);
	}
}

static void blitCard(SDL_Surface* dst, SDL_Surface* surf, SDL_Rect r, int alpha, int radius) {
	blitCardOver(dst, surf, NULL, r, alpha, 0, radius);
}
// A Grid tile's card.
static CardKind gridCardKind(const HomeTile* t) {
	switch (t->kind) {
	case HOME_TILE_GAME:
		return CARD_GAME;
	case HOME_TILE_SHELF:
		return CARD_SHELF;
	case HOME_TILE_MONTH:
		return CARD_MONTH;
	case HOME_TILE_MOST:
		return CARD_MOST;
	default:
		return cont ? CARD_CONTINUE : CARD_PICK;
	}
}

// Tile i's look with the selection on sel (on_bar: the bar's tools hold the focus, so no grid row does): a game
// picture's grey level (Appearance > Unselected art; game art only), This month lit while selected, Pick a game lit.
static int gridLook(int i, int sel, bool on_bar) {
	CardKind k = gridCardKind(&grid.tiles[i]);
	bool selected = !on_bar && i == sel;
	if (k == CARD_PICK)
		return 1;
	if (k == CARD_MONTH)
		return selected;
	bool in_row = !on_bar && sel >= 0 && sel < grid.n && grid.row[i] == grid.row[sel];
	return HomeGrid_artLevel(CFG_getUnselectedArt(), selected, in_row);
}

// The selection ring outside the tile, as the bar's: black next to it, then the accent (HOMEGRID_RING_OUT_DP in all).
static void gridRing(SDL_Surface* dst, SDL_Rect r, int alpha, int radius) {
	float dp = pxPerDp();
	int g = (int)(3.0f * dp + 0.5f), w = (int)((HOMEGRID_RING_OUT_DP - 3.0f) * dp + 0.5f), o = g + w;
	strokeRounded(dst, r.x - o, r.y - o, r.w + 2 * o, r.h + 2 * o, radius + o, w, cardBg(true), alpha);
	strokeRounded(dst, r.x - g, r.y - g, r.w + 2 * g, r.h + 2 * g, radius + g, g, C_BLACK, alpha);
}

// Tile i at the page's scroll, inside dst's clip rect: its look, crossfading from the look it had before the last
// move while that fades (every tile whose look changed: the one selected, the one left, the rows gaining or losing
// the selection's row), and the ring on the selection. The size is rounded unscrolled, so a scroll never changes it
// (a new size would be composed again).
static void drawGridTile(SDL_Surface* dst, int i, float scroll, bool ring_on) {
	HomeRect pr = grid.tiles[i].r;
	int x0 = (int)lroundf(pr.x), w = (int)lroundf(pr.x + pr.w) - x0;
	int h = (int)lroundf(pr.y + pr.h) - (int)lroundf(pr.y);
	SDL_Rect r = {x0, (int)lroundf(pr.y - scroll), w, h};
	int reach = (int)(HOMEGRID_RING_OUT_DP * pxPerDp() + 0.5f);
	const SDL_Rect* clip = &dst->clip_rect;
	if (w <= 0 || h <= 0 || r.y + h + reach <= clip->y || r.y - reach >= clip->y + clip->h)
		return;
	CardKind kind = gridCardKind(&grid.tiles[i]);
	int ref = grid.tiles[i].ref;
	float p = sel_tw.active ? tweenProgress(&sel_tw, SEL_MS) : 1.0f;
	int look = gridLook(i, grid_sel, bar_focus);
	int old = p < 1.0f ? gridLook(i, grid_prev, grid_prev_bar) : look;
	bool sel_now = !bar_focus && i == grid_sel, sel_was = p < 1.0f && !grid_prev_bar && i == grid_prev;
	float ring_a = sel_now && sel_was ? 1.0f : sel_now ? p
										   : sel_was   ? 1.0f - p
													   : 0.0f;
	if (ring_on && ring_a > 0.0f)
		gridRing(dst, r, (int)(ring_a * 255 + 0.5f), cardRadius(kind));
	if (old != look) {
		blitCardOver(dst, cachedCard(kind, ref, w, h, look), cachedCard(kind, ref, w, h, old), r, (int)(p * 255 + 0.5f),
					 0, cardRadius(kind));
		return;
	}
	blitCard(dst, cachedCard(kind, ref, w, h, look), r, 255, cardRadius(kind));
}

// Premultiplied src over dst at (dx, dy), the whole of dst (no clip): the screen holds premultiplied colour (what
// SDL's blend leaves on clear pixels), so the top row's words and the bottom row's hints, drawn on clear and laid
// back over the grid, keep their edges. Clear source pixels cost a test.
static void overPremul(SDL_Surface* src, SDL_Surface* dst, int dx, int dy) {
	if (!src || !dst || src->format->BytesPerPixel != 4 || dst->format->BytesPerPixel != 4)
		return;
	for (int y = 0; y < src->h; y++) {
		int ty = dy + y;
		if (ty < 0 || ty >= dst->h)
			continue;
		const Uint32* s = (const Uint32*)((const Uint8*)src->pixels + y * src->pitch);
		Uint32* d = (Uint32*)((Uint8*)dst->pixels + ty * dst->pitch) + dx;
		int n = src->w < dst->w - dx ? src->w : dst->w - dx;
		for (int x = 0; x < n; x++) {
			Uint32 c = s[x], a = c >> 24;
			if (!a)
				continue;
			if (a == 255) {
				d[x] = c;
				continue;
			}
			Uint32 o = d[x], ia = 255 - a, out = 0;
			for (int sh = 0; sh < 32; sh += 8) {
				Uint32 v = ((c >> sh) & 0xFF) + (((o >> sh) & 0xFF) * ia + 127) / 255;
				out |= (v > 255 ? 255 : v) << sh;
			}
			d[x] = out;
		}
	}
}

// The top row as nextui drew it this frame (its words and icons on clear pixels), kept to lay back over the scrolled
// grid's ground: the tiles run on under the row.
static SDL_Surface* top_row = NULL;

static void topRowSave(SDL_Surface* dst, int h) {
	if (h <= 0 || h > dst->h || dst->format->BytesPerPixel != 4)
		return;
	if (top_row && (top_row->w != dst->w || top_row->h != h)) {
		SDL_FreeSurface(top_row);
		top_row = NULL;
	}
	if (!top_row)
		top_row = SDL_CreateRGBSurfaceWithFormat(0, dst->w, h, 32, dst->format->format);
	if (!top_row)
		return;
	for (int y = 0; y < h; y++)
		memcpy((Uint8*)top_row->pixels + y * top_row->pitch, (Uint8*)dst->pixels + y * dst->pitch, dst->w * 4);
}

// Shelf game ref's reason as home_name reads it: its shelf, its play time and when it was last played.
static void shelfNameIn(int ref, HomeNameIn* in) {
	const HomeShelfGame* g = HomeShelves_game(&shelf_cands, shelf_items[ref]);
	int shelf = shelf_items[ref].shelf;
	in->kind = shelf == HOME_SHELF_MOST_PLAYED ? HOMENAME_MOST_PLAYED
			   : shelf == HOME_SHELF_PICK_UP   ? HOMENAME_PICK_UP
											   : HOMENAME_NOT_STARTED;
	in->seconds = g ? g->seconds : 0;
	in->last = g ? g->last : 0;
}

// An item's text (not a tool's): its name, why it is on Home and, for a game, its console; *path its game's (NULL:
// none, the cards' but Most played's).
static void tileText(const HomeTile* t, char* name, size_t nsize, char* reason, size_t rsize, char* console,
					 size_t csize, const char** path_out) {
	name[0] = reason[0] = console[0] = '\0';
	*path_out = NULL;
	HomeNameIn in = {0};
	in.time_shown = CFG_getInfoTime(INFO_PAGE_HOME);
	const char* path = NULL;
	HomeStats st;
	switch (t->kind) {
	case HOME_TILE_CONTINUE:
		if (cont) {
			snprintf(name, nsize, "%s", View_displayName(cont));
			in.kind = HOMENAME_CONTINUE;
			path = cont->path;
		} else {
			snprintf(name, nsize, "%s", HOMENAME_WELCOME);
			in.kind = HOMENAME_PICK;
			in.count = shelf_cands.games > 0 ? shelf_cands.games : -1;
		}
		break;
	case HOME_TILE_GAME:
		if (t->ref < 0 || t->ref >= ngames)
			return;
		snprintf(name, nsize, "%s", View_displayName(games[t->ref]));
		in.kind = HOMENAME_PIN;
		path = games[t->ref]->path;
		break;
	case HOME_TILE_SHELF:
		if (t->ref < 0 || t->ref >= nshelf)
			return;
		snprintf(name, nsize, "%s", View_displayName(shelf_games[t->ref]));
		shelfNameIn(t->ref, &in);
		path = shelf_games[t->ref]->path;
		break;
	case HOME_TILE_MONTH:
		currentStats(&st);
		snprintf(name, nsize, "This month");
		in.kind = HOMENAME_MONTH;
		if (st.ready) {
			in.days_played = HomeStats_daysPlayed(&st);
			in.days_so_far = st.today + 1;
		}
		break;
	case HOME_TILE_MOST:
		currentStats(&st);
		if (st.ready && st.ntop > 0)
			HomeStrip_cleanTitle(st.top[0].title, name, nsize);
		else
			snprintf(name, nsize, PENDING);
		in.kind = HOMENAME_MOST_CARD;
		path = most_entry ? most_entry->path : NULL;
		break;
	case HOME_TILE_ALL: // the card says what it holds
		snprintf(name, nsize, "All games");
		return;
	case HOME_TILE_TOOL:
		return;
	}
	HomeName_reason(&in, time(NULL), reason, rsize);
	if (path)
		HomeName_console(path, ROMS_PATH, console, csize);
	*path_out = path;
}

// The name line's text, from the focused item (or the bar's tool, or "+N"): the name, the reason and, for a game, its
// console.
static void nameLineText(char* name, size_t nsize, char* reason, size_t rsize, char* console, size_t csize) {
	name[0] = reason[0] = console[0] = '\0';
	if (bar_focus) {
		HomeNameIn in = {0};
		int t = HomeBar_tool(&bar, bar_place);
		if (t >= 0 && t < ntools) {
			snprintf(name, nsize, "%s", View_displayName(tools[t]));
			in.kind = HOMENAME_TOOL;
		} else {
			snprintf(name, nsize, "Pinned tools");
			in.kind = HOMENAME_MORE_TOOLS;
			in.count = bar.more;
		}
		HomeName_reason(&in, time(NULL), reason, rsize);
		return;
	}
	const HomeTile* t = focusedTile();
	const char* path;
	if (t)
		tileText(t, name, nsize, reason, rsize, console, csize, &path);
}

static SDL_Surface* name_surf = NULL;
static Uint32 name_key = 0;

// The name line under the top row, rendered into its own surface when its text changes. Two lines (the small screen):
// the name in the accent on its row over the reason in grey; one line: the name, then " · " and the console and the
// reason in grey at the name's size, the name keeping at least half the room when both don't fit (HomeName_fit), the
// facts then whole or the reason alone.
static void drawNameLine(SDL_Surface* dst) {
	char name[256], reason[128], console[128];
	nameLineText(name, sizeof(name), reason, sizeof(reason), console, sizeof(console));
	UIDevice dev = UIScale_deviceIndex(UI_DEVICE_NAME);
	int name_px = (int)TextPx_for(TEXT_HOME_NAME, dev), reason_px = (int)TextPx_for(TEXT_HOME_REASON, dev);
	bool two = grid.reason_row > 0;
	int top = (int)lroundf(grid.name_top), h = (int)lroundf(grid.name_foot) - top;
	int x = Home_edgePx(), room = dst->w - 2 * x;
	if (h <= 0 || room <= 0)
		return;
	SDL_Color acc = cardBg(true);
	Uint32 key = 2166136261u;
	key = fnvStr(key, name);
	key = fnvStr(key, reason);
	key = fnvStr(key, console);
	int v[6] = {name_px, reason_px, dst->w, h, two, (int)accentRgb()};
	key = View_fnv(key, v, sizeof(v));
	if (!name_surf || name_key != key || name_surf->w != dst->w || name_surf->h != h) {
		if (name_surf && (name_surf->w != dst->w || name_surf->h != h)) {
			SDL_FreeSurface(name_surf);
			name_surf = NULL;
		}
		if (!name_surf)
			name_surf = SDL_CreateRGBSurfaceWithFormat(0, dst->w, h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!name_surf)
			return;
		SDL_FillRect(name_surf, NULL, 0);
		char line[LINE_MAX];
		int name_row = (int)lroundf(grid.name_row);
		TTF_Font* f = UIFont_getPx(name_px, false);
		if (two) {
			ellipsize(f, name, line, room);
			drawInLine(name_surf, f, line, acc, x, 0, name_row);
			f = UIFont_getPx(reason_px, false);
			ellipsize(f, reason, line, room);
			drawInLine(name_surf, f, line, C_GREY, x, name_row, (int)lroundf(grid.reason_row));
		} else if (f) {
			char facts[256];
			if (console[0] && reason[0])
				snprintf(facts, sizeof(facts), "%s%s%s", console, HOMENAME_SEP, reason);
			else
				snprintf(facts, sizeof(facts), "%s", console[0] ? console : reason);
			const char* short_facts = reason[0] ? reason : facts;
			int sep_w = textW(f, HOMENAME_SEP);
			HomeNameFit fit = HomeName_fit(textW(f, name), sep_w, facts[0] ? textW(f, facts) : 0,
										   short_facts[0] ? textW(f, short_facts) : 0, room);
			ellipsize(f, name, line, fit.name_w);
			drawInLine(name_surf, f, line, acc, x, 0, name_row);
			int nx = x + textW(f, line);
			if (fit.facts_w > 0 && facts[0]) {
				drawInLine(name_surf, f, HOMENAME_SEP, C_GREY, nx, 0, name_row);
				ellipsize(f, fit.whole ? facts : short_facts, line, fit.facts_w);
				drawInLine(name_surf, f, line, C_GREY, nx + sep_w, 0, name_row);
			}
		}
		name_key = key;
	}
	overPremul(name_surf, dst, 0, top);
}

static void gridSurfacesFree(void) {
	if (top_row)
		SDL_FreeSurface(top_row);
	top_row = NULL;
	if (name_surf)
		SDL_FreeSurface(name_surf);
	name_surf = NULL;
	name_key = 0;
}

// The Grid: the tiles at the page's scroll, running on under the top and bottom rows to the screen's edges. Scrolled,
// black at 90% over everything above the name line's foot (the top row's words laid back over it) and the smoothstep
// top fade under it; with more below, the bottom fade over the view's end; with the bottom row dropped, black at 90%
// under the view (the bottom row's own ground is renderHints').
static void gridRender(SDL_Surface* dst) {
	float scroll = currentScroll();
	bool scrolled = scroll > 0.5f;
	int name_top = (int)lroundf(grid.name_top), name_foot = (int)lroundf(grid.name_foot);
	int view_bottom = (int)lroundf(grid.view_bottom), fade = (int)lroundf(grid.fade);
	if (scrolled)
		topRowSave(dst, name_top);
	int clip_top = scrolled ? 0 : name_top; // at rest nothing reaches above the name line
	SDL_SetClipRect(dst, &(SDL_Rect){0, clip_top, dst->w, dst->h - clip_top});
	bool ring_on = HomeGrid_ringShown(CFG_getUnselectedArt(), CFG_getGridRing());
	for (int i = 0; i < grid.n; i++)
		drawGridTile(dst, i, scroll, ring_on);
	SDL_SetClipRect(dst, NULL);
	if (scrolled) {
		UI_dimRect(dst, &(SDL_Rect){0, 0, dst->w, name_foot}, 230);
		if (top_row)
			overPremul(top_row, dst, 0, 0);
		SDL_Surface* f = fade > 0 ? UI_smoothFadeSurface(dst->w, fade, 0.9f, true) : NULL;
		if (f)
			UI_blitFade(f, NULL, dst, 0, name_foot);
	}
	drawNameLine(dst);
	if (HomeGrid_moreBelow(&grid, scroll) && fade > 0) {
		SDL_Surface* f = UI_smoothFadeSurface(dst->w, fade, 0.9f, false);
		if (f)
			UI_blitFade(f, NULL, dst, 0, view_bottom - fade);
	}
	if (!bottomRow() && view_bottom < dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, view_bottom, dst->w, dst->h - view_bottom}, 230);
}

///////////////////////////////////////
// The Carousel row
//
// One row as a game list's Carousel is: placed by carousel_place.c (a card Art type) or cutout_place.c (a cut-out
// one), centred or, on a profile that asks for it, left-anchored; each game's picture by Home's Art type (HomeArt_card
// at the selected card's size, or HomeArt_boxart fitted whole into the slot), Home's own cards (All games, the stat
// cards, Pick a game) composed in the card cache in a card's place; the caption under the row (or beside the
// selection) as the game lists'. Every item is drawn from a surface at its full size and scaled to its own: as GPU
// sprites (car_sprites), or blended into the screen under a context menu (it draws on the screen, which sprites
// would cover).

// The row's geometry this frame (dp unless named px).
typedef struct {
	int art;   // CAROUSEL_ART_*: Layouts > Home > Art type
	bool cut;  // cut-outs (box art fitted whole, spaced by its drawn width), else cards
	bool left; // left-anchored (lp), else centred (place, or slot for cut-outs)
	float box, body_w;
	float aspect; // a card's width over its height; a cut-out's usual one
	CarText text;
	float name_h, row_h, over_h; // the caption's lines; over_h 0 without the console over the name
	int rows;					 // centred: the info rows the caption keeps room for
	CarPlace place;				 // centred cards
	CutRow slot;				 // centred cut-outs
	CarLeft lp;					 // left-anchored
	float reach;				 // steps out an item draws
	int full_w, full_h;			 // px: the selected card, or the room a cut-out is fitted into
	float extent[HOMECAR_MAX];	 // cut-outs: each item's width at full size (stood on end: its height)
	// Orientation Vertical left / right: the row stood on end at one side, the caption beside it (stack_model.h)
	bool vert, right; // right: Vertical right, mirrored (the caption's text against the stack)
	StackGeom sg;
	StackSizes ss;
	float body_top, body_h; // the stack's body: the box between the rows it is clipped to
} CarGeo;
static CarGeo cg;

static bool car_sprites = false; // this frame draws the row as GPU sprites
// Textures made in a sprite frame: the selection's whenever it needs them, one other a frame (CarDraw_uploadAllowed);
// a look left without one is drawn a frame or two later (car_upload_waiting keeps the redraws coming) or made
// between frames first (Home_prefetchStep).
static bool car_draw_sel = false; // carLayer draws the selection's item or the caption
static int car_uploads = 0;
static bool car_upload_waiting = false;
// The selection's caption: in a sprite frame an older one of it may stand in while its own is made between frames
// (CarDraw_captionOrStandIn)
static CarCaptionWait car_cap_wait;
static SDL_Surface* car_edge = NULL; // a game card's ink edge at the selected card's size (Tiles_inkEdgeOverlay)

#define CAR_ORDER_MAX (2 * (CAR_REACH_MAX + 1)) // a reach is at most CAR_REACH_MAX + 1

static void carSurfacesFree(void) {
	GFX_freeSurfaceAndTexture(car_edge);
	car_edge = NULL;
}

// The Carousel's body under the top row (px): down to the bottom bar, or without it to where the page ends (the
// empty-row edge over the screen's edge, less the page's own bottom gap). Its items are clipped to it.
static int carBodyH(SDL_Surface* dst) {
	int bar_h = barPx();
	return dst->h - bar_h - (bottomRow() ? bar_h : NX_DP(NX_EMPTY_ROW_EDGE_DP - NX_BOTTOM_GAP_DP));
}

// Stood on end: the stack by Home's Art type (the cards, a Wheel's or a Mix's slot, or the box art's) at the left or,
// Vertical right, mirrored, centred in the body it is clipped to.
static void carStackGeo(SDL_Surface* dst) {
	float pd = pxPerDp();
	bool right = CFG_getHomeOrient3() == MENU_ORIENT3_VRIGHT;
	cg.right = right;
	cg.left = false;
	cg.text = Car_stackText();
	cg.body_top = barPx() / pd;
	cg.body_h = carBodyH(dst) / pd;
	if (cg.cut) {
		cg.aspect = Cut_kindAspect(cg.art);
		cg.sg = cg.art == CAROUSEL_ART_WHEEL
					? Stack_wheelGeom(cg.body_w, cg.body_h, STACK_GUTTER_DP, right)
					: Stack_boxGeom(cg.body_w, cg.body_h, STACK_GUTTER_DP, cg.art == CAROUSEL_ART_MIX, right);
	} else {
		cg.aspect = Car_cardAspect(cg.art);
		cg.sg = Stack_carouselGeom(cg.body_w, cg.body_h, STACK_GUTTER_DP, cg.aspect, right);
	}
	cg.ss = (StackSizes){cg.sg.w, cg.sg.h, cg.sg.scale, cg.sg.gap, 0};
	cg.reach = STACK_HIDE_D;
	cg.full_w = dpPx(cg.sg.w);
	cg.full_h = dpPx(cg.sg.h);
}

static void carGeo(SDL_Surface* dst) {
	UILayoutProfile prof = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME));
	float pd = pxPerDp();
	cg.art = CFG_getHomeCarouselArt();
	cg.cut = !MenuStyle_carouselArtIsCard(cg.art);
	if (cg.art != car_aspect_art) { // another Art type's pictures: their shapes are found again
		memset(car_aspect, 0, sizeof(car_aspect));
		car_aspect_art = cg.art;
	}
	cg.box = dst->h / pd - 2 * BAR_DP; // between the top row and the bottom row, as a game list's
	cg.body_w = dst->w / pd;
	cg.vert = CFG_getHomeOrient3() != MENU_ORIENT3_HORIZONTAL;
	if (cg.vert) {
		carStackGeo(dst);
		return;
	}
	cg.left = prof.carousel_left_anchored;
	cg.text = cg.left ? Car_leftText() : Car_centredText(prof.small_screen);
	cg.name_h = CarDraw_lineH(cg.text.name_dp, true);
	cg.row_h = CarDraw_lineH(cg.text.info_dp, false);
	cg.over_h = CFG_getHomeTitleConsole() ? cg.row_h + CAR_ROW_GAP : 0;
	// the line over the name is room kept in the caption's head, as the name's
	float head = cg.name_h + cg.over_h, w, h;
	if (cg.cut) {
		cg.aspect = Cut_kindAspect(cg.art);
		if (cg.left) {
			cg.lp = Cut_leftPlace(cg.art, cg.box, cg.body_w, NX_EDGE_DP, cg.name_h, cg.row_h, cg.over_h);
			w = cg.lp.room_w, h = cg.lp.sel_h;
		} else { // the rows the Portrait cards keep
			cg.rows = Car_captionRowCount(cg.box, cg.body_w, CAR_ASPECT_PORTRAIT, head, cg.row_h);
			cg.slot = Cut_rowPlace(cg.art, cg.box, cg.body_w, Car_captionH(head, cg.row_h, cg.rows),
								   Car_captionH(head, cg.row_h, 1));
			w = cg.slot.g.w, h = cg.slot.g.h;
		}
	} else {
		cg.aspect = Car_cardAspect(cg.art);
		if (cg.left) {
			// a square card at full size would crowd its caption and the side cards
			float share = cg.aspect == 1.0f ? CAR_LEFT_SQUARE_SHARE : 1.0f;
			cg.lp = Car_leftPlace(cg.box, cg.body_w, cg.aspect, NX_EDGE_DP, NX_EDGE_DP, cg.name_h, cg.row_h, share,
								  CAR_LEFT_SIDE_MIN, cg.over_h);
			cg.reach = CarLeft_reach(&cg.lp);
			w = cg.lp.sel_w, h = cg.lp.sel_h;
		} else {
			cg.rows = Car_captionRowCount(cg.box, cg.body_w, cg.aspect, head, cg.row_h);
			cg.place = Car_gamePlace(cg.box, cg.body_w, cg.aspect, Car_captionH(head, cg.row_h, cg.rows),
									 Car_captionH(head, cg.row_h, 1));
			cg.reach = Car_reach(&cg.place.g, cg.body_w / 2);
			w = cg.place.g.w, h = cg.place.g.h;
		}
	}
	cg.full_w = dpPx(w);
	cg.full_h = dpPx(h);
}

// Item i is one of Home's own cards (drawn in a card's place), not a game.
static bool carIsCard(int i) {
	HomeCarKind k = car_rows[i].kind;
	return k == HOMECAR_ALL || k == HOMECAR_MOST || k == HOMECAR_MONTH || k == HOMECAR_PICK;
}

static CardKind carCardKind(int i) {
	switch (car_rows[i].kind) {
	case HOMECAR_ALL:
		return CARD_ALL;
	case HOMECAR_MOST:
		return CARD_MOST;
	case HOMECAR_MONTH:
		return CARD_MONTH;
	default:
		return CARD_WELCOME;
	}
}

// Whether the games' unlit pictures go grey (Appearance > Unselected art): on_bar, the bottom row holds the focus.
static bool carGreys(bool on_bar) {
	return Car_unselectedGreys(CFG_getUnselectedArt(), !on_bar);
}

// How much the row holds the focus (1) or the bottom row does (0), eased as the focus moves between them.
static float rowFocus(void) {
	float p = focus_tw.active ? tweenProgress(&focus_tw, CAR_LIT_MS) : 1.0f;
	return bar_focus ? 1.0f - p : p;
}

// A surface scaled into r at alpha a, darkened toward black by dim (a colour mod: clear corners stay clear): a GPU
// sprite, or blended into the screen.
static void carLayer(SDL_Surface* dst, SDL_Surface* s, SDL_Rect r, int a, Uint8 dim) {
	if (!s || r.w <= 0 || r.h <= 0 || a <= 0)
		return;
	if (a > 255)
		a = 255;
	if (car_sprites) {
		if (!CarDraw_uploadAllowed(s, car_draw_sel, &car_uploads)) {
			car_upload_waiting = true;
			return;
		}
		SDL_Texture* t = PLAT_textureForSurface(s);
		if (t)
			PLAT_spriteAddShaded(t, NULL, &r, (Uint8)a, (Uint8)(255 - dim), &dst->clip_rect);
		return;
	}
	Uint8 oa, mr, mg, mb;
	SDL_BlendMode bm;
	SDL_GetSurfaceAlphaMod(s, &oa);
	SDL_GetSurfaceColorMod(s, &mr, &mg, &mb);
	SDL_GetSurfaceBlendMode(s, &bm);
	Uint8 c = (Uint8)(255 - dim);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceAlphaMod(s, (Uint8)a);
	SDL_SetSurfaceColorMod(s, c, c, c);
	SDL_Rect d = r;
	if (s->w == r.w && s->h == r.h)
		SDL_BlitSurface(s, NULL, dst, &d);
	else
		SDL_BlitScaled(s, NULL, dst, &d);
	SDL_SetSurfaceAlphaMod(s, oa);
	SDL_SetSurfaceColorMod(s, mr, mg, mb);
	SDL_SetSurfaceBlendMode(s, bm);
}

// An item's looks bottom to top, each over the one before at its alpha (the first at full): a look the same as the
// one under it is left out.
typedef struct {
	SDL_Surface* s[3];
	float a[3];
	int n;
} CarLooks;

static void looksPush(CarLooks* k, SDL_Surface* s, float a) {
	if (k->n < 3) {
		k->s[k->n] = s;
		k->a[k->n++] = a;
	}
}

static void looksDraw(SDL_Surface* dst, const CarLooks* k, SDL_Rect r, float alpha, Uint8 dim) {
	SDL_Surface* last = NULL;
	for (int j = 0; j < k->n; j++) {
		float a = j == 0 ? 1.0f : k->a[j];
		if (!k->s[j] || k->s[j] == last || a <= 0.004f)
			continue;
		carLayer(dst, k->s[j], r, (int)(a * alpha * 255.0f + 0.5f), dim);
		last = k->s[j];
	}
}

// Home's card i in its looks at w x h px (the card's full size): This month plain then lit; Pick a game one look; All
// games and Most played their grey level with the bottom row focused, then with the row focused, then in colour as
// it lights (homeArtTint: Greyscale greys every unselected one, Row focus the row's while the bottom row holds the
// focus). *base (NULL: not wanted): the first look's grey level.
static void carCardLooks(int i, int w, int h, CarLooks* k, int* base) {
	CardKind kind = carCardKind(i);
	float rf = rowFocus(), lit = CarLit_of(&car_lit, i) * rf;
	int mode = CFG_getUnselectedArt();
	k->n = 0;
	if (base)
		*base = 0;
	if (kind == CARD_WELCOME) {
		looksPush(k, cachedCard(kind, -1, w, h, 0), 1.0f);
	} else if (kind == CARD_MONTH) {
		looksPush(k, cachedCard(kind, -1, w, h, 0), 1.0f);
		if (lit > 0.004f)
			looksPush(k, cachedCard(kind, -1, w, h, 1), lit);
	} else {
		int bar_lvl = HomeGrid_artLevel(mode, false, false), row_lvl = HomeGrid_artLevel(mode, false, true);
		if (base)
			*base = bar_lvl;
		looksPush(k, cachedCard(kind, -1, w, h, bar_lvl), 1.0f);
		if (row_lvl != bar_lvl && rf > 0.004f)
			looksPush(k, cachedCard(kind, -1, w, h, row_lvl), rf);
		if (lit > 0.004f && row_lvl != HOMEGRID_ART_COLOUR)
			looksPush(k, cachedCard(kind, -1, w, h, HOMEGRID_ART_COLOUR), lit);
	}
}

// A game card's ink edge over r at alpha a (the edge's own alpha times a).
static void carInkEdge(SDL_Surface* dst, SDL_Rect r, int a) {
	if (car_edge && (car_edge->w != cg.full_w || car_edge->h != cg.full_h))
		carSurfacesFree();
	if (!car_edge)
		car_edge = Tiles_inkEdgeOverlay(cg.full_w, cg.full_h);
	if (!car_edge)
		return;
	SDL_Color c = Tiles_inkEdgeColor();
	int ea = c.a * a / 255;
	if (car_sprites) {
		SDL_Texture* t = ea > 0 ? PLAT_textureForSurface(car_edge) : NULL;
		if (t)
			PLAT_spriteAddTinted(t, NULL, &r, (Uint8)ea, (SDL_Color){c.r, c.g, c.b, 255}, &dst->clip_rect);
		return;
	}
	SDL_SetSurfaceColorMod(car_edge, c.r, c.g, c.b);
	carLayer(dst, car_edge, r, ea, 0);
	SDL_SetSurfaceColorMod(car_edge, 255, 255, 255);
}

// Game i's card picture at the selected card's size (HomeArt_card by Home's Art type, its corners cut round as a
// game list's over the Backdrop picture), and its grey copy; the state of its lookup.
static HomeArtState carCardPicture(int i, SDL_Surface** pic, SDL_Surface** grey) {
	*pic = *grey = NULL;
	Entry* e = carEntry(i);
	if (!e)
		return HOMEART_NONE;
	HomeArtState st = HomeArt_card(e->path, cg.art, cg.full_w, cg.full_h, Tiles_cornerRadius(cg.full_w, cg.full_h), pic);
	unsigned gen = HomeArt_lastGen();
	if (st != HOMEART_READY || !*pic) {
		*pic = NULL;
		return st == HOMEART_READY ? HOMEART_NONE : st;
	}
	if (carGreys(true) || carGreys(false))
		*grey = HomeArt_drained(*pic, gen, CAR_DRAIN_LEVEL);
	return st;
}

// Card row item i into r at alpha (the last step's fade), its black layer dim (Home's own cards only: a game's unlit
// look is its own, grey or in colour). A game: its unlit picture (grey while its row greys, the bottom row's and the
// row's focus crossfading), its colour one over it as it lights, the ink edge; no picture at all, its title card.
static void carDrawCard(SDL_Surface* dst, int i, SDL_Rect r, float alpha, float dim) {
	CarLooks k = {0};
	if (carIsCard(i)) {
		carCardLooks(i, cg.full_w, cg.full_h, &k, NULL);
		looksDraw(dst, &k, r, alpha, (Uint8)(dim * 255.0f + 0.5f));
		return;
	}
	SDL_Surface *pic, *grey;
	HomeArtState st = carCardPicture(i, &pic, &grey);
	int a = (int)(alpha * 255.0f + 0.5f);
	if (st == HOMEART_NONE) {
		looksPush(&k, cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 0), 1.0f);
		looksPush(&k, cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 1), CarLit_of(&car_lit, i));
		looksDraw(dst, &k, r, alpha, 0);
		return;
	}
	if (pic) {
		float rf = rowFocus();
		looksPush(&k, carGreys(true) && grey ? grey : pic, 1.0f);
		looksPush(&k, carGreys(false) && grey ? grey : pic, rf);
		looksPush(&k, pic, CarLit_of(&car_lit, i));
		looksDraw(dst, &k, r, alpha, 0);
	}
	carInkEdge(dst, r, a); // while it loads, the edge alone
}

// The card d steps from the row's position (index - pos): its rect (px), its alpha and its dim. False when it isn't
// drawn.
static bool carCardPlace(SDL_Surface* dst, float d, float shift, SDL_Rect* r, float* alpha, float* dim) {
	float pd = pxPerDp();
	float x, y, w, h; // px: the drawn card's left, top and size
	if (cg.left) {
		if (fabsf(d) >= cg.reach || !CarLeft_visible(&cg.lp, d))
			return false;
		float s = CarLeft_scale(&cg.lp, d);
		w = cg.lp.sel_w * s * pd, h = cg.lp.sel_h * s * pd;
		x = CarLeft_itemLeft(&cg.lp, d) * pd;
		y = (BAR_DP + CarLeft_itemTop(&cg.lp, d)) * pd;
		*alpha = 1.0f;
		*dim = CarLeft_dim(&cg.lp, d);
	} else {
		CarItem it = Car_item(&cg.place.g, d, cg.reach);
		if (!it.visible || !(it.alpha > 0.0f))
			return false;
		w = cg.place.g.w * it.scale * pd, h = cg.place.g.h * it.scale * pd;
		// scaled about the centre of its unscaled card's place
		x = dst->w / 2.0f + it.dx * pd - w / 2;
		y = (BAR_DP + Car_cardTop(&cg.place, fabsf(d)) + cg.place.g.h / 2 + shift) * pd - h / 2;
		*alpha = it.alpha;
		*dim = it.dim;
	}
	*r = (SDL_Rect){(int)floorf(x + 0.5f), (int)floorf(y + 0.5f), (int)(w + 0.5f), (int)(h + 0.5f)};
	// on screen only: a card past the body's edge asks for no picture
	return r->w > 0 && r->h > 0 && r->x + r->w > 0 && r->x < dst->w;
}

// The fades at the screen's sides over the cards: centred, both sides always, over every card's band; left-anchored,
// over the side cards only, each side while an item lies past it.
static void carCardFades(SDL_Surface* dst, float pos, float shift) {
	if (cg.left) {
		int top = dpPx(BAR_DP + CarLeft_rowTop(&cg.lp)), bottom = dpPx(BAR_DP + CarLeft_selBottom(&cg.lp));
		CarDraw_edgeFades(dst, top, bottom - top, CarLeft_moreBefore(&cg.lp, pos, car_n),
						  CarLeft_moreAfter(&cg.lp, pos, car_n), car_sprites);
		return;
	}
	const CarPlace* p = &cg.place;
	float side = Car_cardTop(p, 1), far = Car_cardTop(p, CAR_TAPER_STEPS);
	int top = dpPx(BAR_DP + fminf(p->sel_top, side) + shift);
	int bottom = dpPx(BAR_DP + fmaxf(fmaxf(p->sel_top, side), far) + p->g.h + shift);
	CarDraw_edgeFades(dst, top, bottom - top, true, true, car_sprites);
}

///////////////////////////////////////
// The Carousel's cut-out row

// Item i's shape: Home's card's (a square, a Landscape card in a Wheel row), else its picture's once known, else the
// Art type's usual one.
static float carCutAspect(int i) {
	if (carIsCard(i))
		return Cut_statAspect(cg.art);
	return car_aspect[i] > 0 ? car_aspect[i] : cg.aspect;
}

// A stat card in a Wheel stack: a Landscape card as wide as the slot, not one fitted in the short logo slot, which
// would leave its words too small to read; it reaches past the slot and is never greyed (a text card).
static bool carStackWheelCard(int i) {
	return cg.vert && cg.art == CAROUSEL_ART_WHEEL && carIsCard(i);
}

// Item i's size at full size (dp): its picture fitted whole in the slot (the slot's height), Home's card its shape in
// the slot; left-anchored, its place of its own shape; stood on end, fitted whole in the stack's slot (a Wheel
// stack's card as wide as the slot).
static void carCutSize(int i, float* w, float* h) {
	float a = carCutAspect(i);
	if (cg.vert) {
		*w = carStackWheelCard(i) ? cg.sg.w : Cut_drawnW(cg.sg.w, cg.sg.h, a);
		*h = *w / a;
	} else if (cg.left)
		CarLeft_cutOutSize(&cg.lp, a, w, h);
	else if (carIsCard(i))
		Car_cardInRoom(cg.slot.g.w, cg.slot.g.h, a, w, h);
	else
		*w = Cut_drawnW(cg.slot.g.w, cg.slot.g.h, a), *h = cg.slot.g.h;
}

// Every item's width at full size this frame, and the reach they give the row.
static void carCutLayout(void) {
	float narrowest = cg.lp.sel_w, h;
	for (int i = 0; i < car_n; i++) {
		carCutSize(i, &cg.extent[i], &h);
		narrowest = fminf(narrowest, cg.extent[i]);
	}
	cg.reach = cg.left ? CarLeft_cutOutReach(&cg.lp, narrowest)
					   : Cut_reach(&cg.slot.g, cg.extent, car_n, cg.body_w / 2);
}

// Whether item i lies in view with the row at pos (any of its place inside the body's width).
static bool carCutInView(int i, float pos) {
	if (i < 0 || i >= car_n)
		return false;
	if (cg.left)
		return CarLeft_cutOutVisible(&cg.lp, i, pos, cg.extent, car_n);
	float d = (float)i - pos;
	if (!(Cut_alpha(d, cg.reach) > 0.0f))
		return false;
	float half = cg.extent[i] * Car_sideScale(&cg.slot.g, fabsf(d)) / 2;
	float cx = cg.body_w / 2 + Cut_dx(&cg.slot.g, i, pos, cg.extent, car_n);
	return cx + half > 0 && cx - half < cg.body_w;
}

// Game i's box art (READY, *drawn the kind found) or NULL (the placeholder case; *loading: none yet, nothing drawn).
// Its shape is noted as it becomes known.
static SDL_Surface* carBoxart(int i, unsigned* gen, int* ox, int* oy, int* drawn, bool* loading) {
	*loading = false;
	*gen = 0;
	*ox = *oy = 0;
	*drawn = CAROUSEL_ART_BOX3D;
	Entry* e = carEntry(i);
	SDL_Surface* s = NULL;
	HomeArtState st = e ? HomeArt_boxart(e->path, cg.art, cg.full_w, cg.full_h, &s, ox, oy) : HOMEART_NONE;
	if (st == HOMEART_READY && s) {
		*gen = HomeArt_lastGen();
		*drawn = HomeArt_boxartKind();
		int aw = s->w - 2 * *ox, ah = s->h - 2 * *oy;
		if (aw > 0 && ah > 0)
			car_aspect[i] = (float)aw / ah;
		return s;
	}
	*loading = st == HOMEART_LOADING;
	if (!*loading)
		car_aspect[i] = CUT_PLACEHOLDER_ASPECT;
	return NULL;
}

// How much of a cut-out item's colour shows d steps out: Cut_saturation's while its row greys, the bottom row's and the
// row's focus crossfading.
static float carCutColour(float d) {
	float rf = rowFocus(), sat = Cut_saturation(d);
	return rf * (carGreys(false) ? sat : 1.0f) + (1.0f - rf) * (carGreys(true) ? sat : 1.0f);
}

// The width a game's placeholder case is fitted in, its place w dp wide: that place left-anchored, else the slot's.
static float carCaseRoomW(float w) {
	if (cg.vert)
		return cg.sg.w;
	return cg.left ? w : cg.slot.g.w;
}

// Cut-out item i in its place w x h dp (at full size) centred on (cx, cy) dp at scale and alpha: its picture (or the
// placeholder case, or Home's card), colour how much of its colour shows over its grey copy (as it leaves the
// selection while its row greys). floor_h: a wheel set on the floor of a slot that tall (0: centred).
static void carCutAt(SDL_Surface* dst, int i, float w, float h, float floor_h, float cx, float cy, float scale,
					 float alpha, float colour) {
	float pd = pxPerDp();
	if (carIsCard(i)) { // greying with the boxes: its colour looks over the whole card in greyscale
		int fw = dpPx(w), fh = dpPx(h), dw = (int)(fw * scale + 0.5f), dh = (int)(fh * scale + 0.5f), base;
		SDL_Rect r = {(int)(cx * pd + 0.5f) - dw / 2, (int)(cy * pd + 0.5f) - dh / 2, dw, dh};
		CarLooks k = {0};
		carCardLooks(i, fw, fh, &k, &base);
		if (colour < 1.0f)
			carLayer(dst, cachedCard(carCardKind(i), -1, fw, fh, base | CARD_LOOK_GREY), r, (int)(alpha * 255.0f + 0.5f),
					 0);
		looksDraw(dst, &k, r, alpha * colour, 0);
		return;
	}
	unsigned gen;
	int ox, oy, drawn;
	bool loading;
	SDL_Surface* s = carBoxart(i, &gen, &ox, &oy, &drawn, &loading);
	float k = scale, floor_dy = 0; // the drawn size over the surface's
	if (s) {
		float aw = (float)(s->w - 2 * ox);
		// a wheel on the slot's floor, so its caption is the row's gap away whatever its shape
		if (floor_h > 0 && drawn == CAROUSEL_ART_WHEEL)
			floor_dy = (floor_h - (s->h - 2 * oy) / pd) / 2;
		if (aw > 0)
			k = scale * w * pd / aw; // drawn at its place's width
	} else if (!loading) {
		// the case of the placeholder's shape, fitted in the item's place, greying as a box
		Entry* e = carEntry(i);
		s = e ? RowView_placeholderCase(e->path, dpPx(carCaseRoomW(w)), dpPx(h), &gen) : NULL;
	}
	if (!s)
		return;
	int dw = (int)(s->w * k + 0.5f), dh = (int)(s->h * k + 0.5f);
	SDL_Rect r = {(int)(cx * pd + 0.5f) - dw / 2, (int)((cy + floor_dy * scale) * pd + 0.5f) - dh / 2, dw, dh};
	SDL_Surface* grey = colour < 1.0f ? HomeArt_drained(s, gen, HOMEART_GREY_LEVEL) : NULL;
	CarLooks looks = {0};
	looksPush(&looks, grey ? grey : s, 1.0f);
	looksPush(&looks, s, colour);
	looksDraw(dst, &looks, r, alpha, 0);
}

// Cut-out item i, index - pos steps out, at the selected slot's top sel_top: its picture in its place, scaled and
// faded (carCutAt).
static void carDrawCut(SDL_Surface* dst, int i, float pos, float sel_top) {
	if (!carCutInView(i, pos))
		return;
	float d = (float)i - pos;
	float w, h, scale, alpha, cx, cy; // dp: the item's place and its centre
	carCutSize(i, &w, &h);
	if (cg.left) {
		scale = CarLeft_scale(&cg.lp, d);
		alpha = 1.0f - 0.5f * fminf(fabsf(d), 1.0f);
		cx = CarLeft_cutOutLeft(&cg.lp, i, pos, cg.extent, car_n) + w * scale / 2;
		cy = BAR_DP + CarLeft_cutOutTop(&cg.lp, d, h) + h * scale / 2;
	} else {
		alpha = Cut_alpha(d, cg.reach);
		scale = Car_sideScale(&cg.slot.g, fabsf(d));
		cx = cg.body_w / 2 + Cut_dx(&cg.slot.g, i, pos, cg.extent, car_n);
		// every item stepped down from the selection as the cards are, from the slot's centre
		cy = BAR_DP + Car_sideTop(sel_top, cg.slot.row_h, scale) + cg.slot.row_h / 2;
	}
	carCutAt(dst, i, w, h, cg.left ? 0 : cg.slot.g.h, cx, cy, scale, alpha, carCutColour(d));
}

// The edge fades over the cut-outs: centred, both sides always, over every item's band; left-anchored, over the side
// items only, each side while an item lies past it.
static void carCutFades(SDL_Surface* dst, float pos, float sel_top) {
	if (cg.left) {
		int t = dpPx(BAR_DP + CarLeft_rowTop(&cg.lp)), b = dpPx(BAR_DP + CarLeft_selBottom(&cg.lp));
		CarDraw_edgeFades(dst, t, b - t, CarLeft_cutOutMoreBefore(&cg.lp, pos, cg.extent, car_n),
						  CarLeft_cutOutMoreAfter(&cg.lp, pos, cg.extent, car_n), car_sprites);
		return;
	}
	const CutRow* r = &cg.slot;
	float side = Car_sideTop(sel_top, r->row_h, Car_sideScale(&r->g, 1));
	float far = Car_sideTop(sel_top, r->row_h, Car_sideScale(&r->g, CAR_TAPER_STEPS));
	int t = dpPx(BAR_DP + fminf(sel_top, side));
	int b = dpPx(BAR_DP + fmaxf(fmaxf(sel_top, side), far) + r->row_h);
	CarDraw_edgeFades(dst, t, b - t, true, true, car_sprites);
}

///////////////////////////////////////
// The Carousel's caption

typedef struct {
	CarCaptionSpec spec;
	CarRows rows;
	char name[256], over[128];
} CarCaption;

// Whether shelf game ref's reason already says its play time or when it was last played.
static bool shelfReasonHasTime(int ref) {
	int shelf = ref >= 0 && ref < nshelf ? shelf_items[ref].shelf : -1;
	return shelf == HOME_SHELF_MOST_PLAYED || shelf == HOME_SHELF_PICK_UP;
}

#define CAR_STACK_NAME_LINES 3 // the column beside a stack has the height for a long name

// Whether the Backdrop picture shows behind item i once it is selected (a game's, Layouts > Home > Backdrop on): its
// caption's text shadow, the same made ahead for a neighbour as drawn once it is the selection.
static bool carPictureFor(int i) {
	return CFG_getHomeCarouselBackdrop() && !carIsCard(i) && carEntry(i);
}

// Item i's caption: its console over its name (Layouts > Home > Page title > Console), its name, then why it is on
// Home with the game's facts by Home's Info toggles as rows (the reason the one row kept when there is room for one).
// Stood on end, beside the stack: the name in up to CAR_STACK_NAME_LINES lines and every row, in the column from the
// stack's caption edge, its text against the stack, shadowed over a cut-out stack's picture side as a game list's.
// beside_left: where a caption beside a left-anchored item starts (dp). ahead: made ahead for a neighbour (its game info
// asked behind the selection's).
static void carCaption(int i, float beside_left, int screen_w, bool ahead, CarCaption* out) {
	HomeTile t = carTile(i);
	char reason[160];
	const char* path = NULL;
	tileText(&t, out->name, sizeof(out->name), reason, sizeof(reason), out->over, sizeof(out->over), &path);
	if (t.kind == HOME_TILE_CONTINUE && !cont)
		reason[0] = '\0'; // Pick a game: its card says it
	if (!CFG_getHomeTitleConsole())
		out->over[0] = '\0';
	CarLine facts[CARCAP_MAX_LINES];
	int n = 0;
	GameInfo info;
	if (path && (ahead ? infoAhead(path, &info) : infoFor(path, &info)) && (info.has_time || info.has_ra)) {
		InfoSeg segs[3];
		int ns = GameInfo_segments(time(NULL), info.has_time ? info.last_played : 0, info.has_time ? info.seconds : -1,
								   info.has_ra ? info.unlocked : 0, info.has_ra ? info.total : 0,
								   info.has_ra ? info.next : NULL, true, segs);
		n = CarCap_fromSegs(segs, ns, facts);
	}
	CarLine lines[CARCAP_MAX_LINES], line[1];
	bool has_time = t.kind == HOME_TILE_SHELF && shelfReasonHasTime(t.ref);
	int nl = CarCap_homeInfo(reason, facts, n, has_time, lines), nline = 0;
	if (reason[0]) {
		line[0].kind = CARLINE_REASON;
		snprintf(line[0].text, sizeof(line[0].text), "%s", reason);
		nline = 1;
	}
	CarRows all;
	CarCap_rows(lines, nl, &all);
	if (cg.vert)
		out->rows = all;
	else
		CarCap_cut(&all, line, nline, cg.left ? cg.lp.caption_rows : cg.rows, &out->rows);
	bool beside = cg.left && !cg.lp.under;
	int w = beside ? screen_w - dpPx(NX_EDGE_DP) - dpPx(beside_left) : screen_w - 2 * dpPx(NX_EDGE_DP);
	int name_lines = beside ? cg.lp.name_lines : 1;
	CarAlign align = cg.left ? CAR_ALIGN_START : CAR_ALIGN_CENTRE;
	if (cg.vert) {
		float pd = pxPerDp();
		w = Stack_round((cg.body_w - cg.sg.cap_right) * pd) - Stack_round(cg.sg.cap_x * pd);
		name_lines = CAR_STACK_NAME_LINES;
		align = cg.right ? CAR_ALIGN_END : CAR_ALIGN_START;
	}
	out->spec = (CarCaptionSpec){
		.path = path ? path : out->name,
		.over = out->over,
		.over_room = CFG_getHomeTitleConsole(), // the name stays put on the cards with no console
		.name = out->name,
		.name_lines = name_lines,
		.rows = &out->rows,
		.name_dp = cg.text.name_dp,
		.info_dp = cg.text.info_dp,
		.w = w,
		.align = align,
		.shadow = cg.vert ? cg.cut : carPictureFor(i), // readable over the Backdrop picture
	};
}

// The caption at its place: centred from top (dp in the box), left-anchored under the row or beside the selection
// from beside_left (dp), ending on the side items.
static void carDrawCaption(SDL_Surface* dst, CarCaption* cc, float top, float beside_left) {
	int h = 0;
	SDL_Surface* s = CarDraw_captionOrStandIn(&cc->spec, &h, car_sprites, &car_cap_wait);
	if (!s)
		return;
	int x = dpPx(NX_EDGE_DP), y;
	if (!cg.left)
		y = dpPx(BAR_DP + top);
	else if (cg.lp.under)
		y = dpPx(BAR_DP + cg.lp.caption_top);
	else {
		x = dpPx(beside_left);
		y = dpPx(BAR_DP + CarLeft_captionBottom(&cg.lp)) - h;
	}
	car_draw_sel = true;
	carLayer(dst, s, (SDL_Rect){x, y, s->w, s->h}, 255, 0);
	car_draw_sel = false;
}

///////////////////////////////////////
// The Carousel: drawing, building ahead

// Textures made ahead (Home_prefetchStep) that the GPU refused: skipped until the selection moves (each gets its own
// when drawn), so one that keeps failing doesn't keep the building going.
#define WARM_FAILED_MAX 8
static SDL_Surface* warm_failed[WARM_FAILED_MAX];
static int warm_nfailed = 0;

static bool warmFailed(SDL_Surface* s) {
	for (int i = 0; i < warm_nfailed; i++)
		if (warm_failed[i] == s)
			return true;
	return false;
}

// Item i's surfaces a slide may draw: a game's picture and its grey copy (or its title card's looks), Home's card's
// looks.
static int carItemLooks(int i, SDL_Surface* out[4]) {
	int n = 0;
	if (carIsCard(i)) {
		float w = cg.full_w / pxPerDp(), h = cg.full_h / pxPerDp();
		if (cg.cut)
			carCutSize(i, &w, &h);
		int fw = cg.cut ? dpPx(w) : cg.full_w, fh = cg.cut ? dpPx(h) : cg.full_h, base;
		CarLooks k = {0};
		carCardLooks(i, fw, fh, &k, &base);
		for (int j = 0; j < k.n; j++)
			out[n++] = k.s[j];
		if (cg.cut && !carStackWheelCard(i) && (carGreys(true) || carGreys(false)))
			out[n++] = cachedCard(carCardKind(i), -1, fw, fh, base | CARD_LOOK_GREY);
		return n;
	}
	if (cg.cut) {
		unsigned gen;
		int ox, oy, drawn;
		bool loading;
		SDL_Surface* s = carBoxart(i, &gen, &ox, &oy, &drawn, &loading);
		if (!s && !loading) { // its placeholder case
			Entry* e = carEntry(i);
			float w, h;
			carCutSize(i, &w, &h);
			s = e ? RowView_placeholderCase(e->path, dpPx(carCaseRoomW(w)), dpPx(h), &gen) : NULL;
		}
		if (s) {
			out[n++] = s;
			if (carGreys(true) || carGreys(false))
				out[n++] = HomeArt_drained(s, gen, HOMEART_GREY_LEVEL);
		}
		return n;
	}
	SDL_Surface *pic, *grey;
	if (carCardPicture(i, &pic, &grey) == HOMEART_NONE) {
		out[n++] = cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 0);
		out[n++] = cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 1);
		return n;
	}
	out[n++] = pic;
	out[n++] = grey;
	return n;
}

// Where a caption beside left-anchored item i starts (dp): past the card, or past a cut-out's drawn edge.
static float carBesideLeft(int i) {
	return cg.cut ? CarLeft_cutOutCaptionLeft(&cg.lp, cg.extent[i]) : cg.lp.caption_left;
}

// The row: its items far to near (the selection lands on top), the edge fades, the caption; first..last: the items
// within reach.
static void carRowRender(SDL_Surface* dst, float pos, int* first, int* last) {
	if (cg.cut) { // the pictures in view asked for first: a shape that became known places them this frame
		carCutLayout();
		Car_window(pos, car_n, cg.reach, first, last);
		for (int i = *first; i <= *last; i++) {
			unsigned gen;
			int ox, oy, drawn;
			bool loading;
			if (carCutInView(i, pos) && !carIsCard(i))
				carBoxart(i, &gen, &ox, &oy, &drawn, &loading);
		}
		carCutLayout();
	}
	float beside_left = carBesideLeft(car_sel);
	CarCaption cap;
	carCaption(car_sel, beside_left, dst->w, false, &cap);
	// the caption's height places the centred row: it glides to each item's
	float shift = 0, sel_top = 0;
	if (!cg.left) {
		CarGlide_to(&car_glide, CarDraw_captionH(&cap.spec), car_snap);
		if (cg.cut)
			sel_top = Cut_selTop(cg.box, cg.slot.row_h, cg.slot.cap_gap, CarGlide_value(&car_glide));
		else
			shift = Car_shift(&cg.place, CarGlide_value(&car_glide));
	}
	int order[CAR_ORDER_MAX];
	Car_window(pos, car_n, cg.reach, first, last);
	if (!cg.cut) // the cut-outs ask only for those in view (carCutInView)
		Car_windowCap(pos, HOMEART_CARD_ROW_MAX, first, last);
	int count = Car_farToNear(pos, *first, *last, order, CAR_ORDER_MAX);
	for (int j = 0; j < count; j++) {
		int i = order[j];
		car_draw_sel = i == car_sel;
		if (cg.cut) {
			carDrawCut(dst, i, pos, sel_top);
		} else {
			SDL_Rect r;
			float alpha, dim;
			if (carCardPlace(dst, (float)i - pos, shift, &r, &alpha, &dim))
				carDrawCard(dst, i, r, alpha, carIsCard(i) ? dim : 0.0f);
		}
		car_draw_sel = false;
	}
	if (cg.cut) {
		carCutFades(dst, pos, sel_top);
		carDrawCaption(dst, &cap, sel_top + cg.slot.row_h + cg.slot.cap_gap, beside_left);
	} else {
		carCardFades(dst, pos, shift);
		carDrawCaption(dst, &cap, cg.place.caption_top + shift, beside_left);
	}
}

///////////////////////////////////////
// The Carousel stood on end (Orientation Vertical left / right)
//
// A game list's stack (stack_model.c, as stackview.c draws theirs) with Home's items: cards one size, placed as
// Stack_item steps them; cut-outs each fitted whole in the slot and spaced by their drawn heights (the gap between the
// edges the eye sees), Home's cards square (in a Wheel stack a Landscape card as wide as the slot). Clipped to the body
// between the rows, fading at its ends into the picture or black; the rows' grounds fade over those ends while an item
// lies past them.

#define CAR_STACK_ORDER_MAX (2 * (STACK_MAX_STEPS + 1) + 1) // the window: the reach is at most STACK_MAX_STEPS + 1

// Item i's centre from the selection's (dp), any index, with the stack at *(float*)at: a cut-out by the drawn heights,
// else (and past either end) by the slot.
static float carStackDy(int i, void* at) {
	float pos = *(const float*)at;
	if (cg.cut && i >= 0 && i < car_n) {
		CarGeom g = {cg.ss.item_h, cg.ss.item_w, cg.ss.scale, cg.ss.gap, 1.0f}; // the cut-out row's spacing on end
		return Cut_dx(&g, i, pos, cg.extent, car_n);
	}
	return Stack_item(&cg.ss, (float)i, pos).dy;
}

// The reach at pos (Stack_steps over the body) and the items within it with any of them in the body (last < first:
// none).
static void carStackRange(float pos, int* first, int* last) {
	float sel_y = Stack_selectionY(cg.body_h, 0);
	cg.reach = Stack_steps(&cg.ss, car_n, pos, sel_y, 0, cg.body_h, carStackDy, &pos);
	Car_window(pos, car_n, cg.reach, first, last);
	for (int end = 0; end < 2; end++) {
		while (*first <= *last) {
			int i = end == 0 ? *first : *last;
			float h = cg.cut ? cg.extent[i] : cg.ss.item_h;
			float cy = sel_y + carStackDy(i, &pos), half = h * Stack_item(&cg.ss, (float)i, pos).scale / 2;
			if (cy + half > 0 && cy - half < cg.body_h)
				break;
			if (end == 0)
				(*first)++;
			else
				(*last)--;
		}
	}
}

// Every cut-out's height at full size, as its shape is known now.
static void carStackHeights(void) {
	for (int i = 0; i < car_n; i++) {
		float w;
		carCutSize(i, &w, &cg.extent[i]);
	}
}

// The frame's places at pos: a cut-out stack's heights (the pictures in view asked for first, so a shape that became
// known places them this frame), the reach and the items in view.
static void carStackLayout(float pos, int* first, int* last) {
	if (cg.cut)
		carStackHeights();
	carStackRange(pos, first, last);
	if (!cg.cut)
		return;
	for (int i = *first; i <= *last; i++) {
		unsigned gen;
		int ox, oy, drawn;
		bool loading;
		if (!carIsCard(i))
			carBoxart(i, &gen, &ox, &oy, &drawn, &loading);
	}
	carStackHeights();
	carStackRange(pos, first, last);
}

// The rows' grounds over the stack's ends, rows [top, bottom) px: from the rows' ground (CarPicture_rowAlpha) to
// clear over STACK_EDGE_FADE_DP on a smoothstep under the top row while an item lies above the selection, and from
// clear to it over the bottom row's top while one follows. GPU sprites (a 1-px-wide strip per end stretched across
// the screen, made again as the ground eases) in sprite mode, else into the screen.
static void carStackGrounds(SDL_Surface* dst, int top, int bottom) {
	static SDL_Surface* strips[2]; // top, bottom
	static int strip_band = -1, strip_ground = -1;
	int band = dpPx(STACK_EDGE_FADE_DP);
	if (band > (bottom - top) / 2)
		band = (bottom - top) / 2;
	if (band <= 0)
		return;
	Uint8 rows[2][256]; // each band row's alpha, the top band's dark at its top
	if (band > 256)
		band = 256;
	Uint8 ground = CarPicture_rowAlpha();
	float span = (float)(band > 1 ? band - 1 : 1);
	for (int r = 0; r < band; r++) {
		rows[0][r] = (Uint8)(UI_smoothFadeAlpha(ground / 255.0f, (band - 1 - r) / span) * 255.0f + 0.5f);
		rows[1][r] = (Uint8)(UI_smoothFadeAlpha(ground / 255.0f, r / span) * 255.0f + 0.5f);
	}
	if (car_sprites && (band != strip_band || ground != strip_ground)) {
		strip_band = strip_ground = -1;
		for (int k = 0; k < 2; k++) {
			GFX_freeSurfaceAndTexture(strips[k]);
			strips[k] = SDL_CreateRGBSurfaceWithFormat(0, 1, band, 32, SDL_PIXELFORMAT_ARGB8888);
			if (!strips[k])
				continue;
			SDL_SetSurfaceBlendMode(strips[k], SDL_BLENDMODE_BLEND);
			for (int r = 0; r < band; r++)
				*(Uint32*)((Uint8*)strips[k]->pixels + r * strips[k]->pitch) = (Uint32)rows[k][r] << 24;
		}
		if (strips[0] && strips[1])
			strip_band = band, strip_ground = ground;
	}
	bool past[2] = {car_sel > 0, car_sel < car_n - 1};
	int y[2] = {top, bottom - band};
	SDL_Rect clip = {0, top, dst->w, bottom - top};
	for (int k = 0; k < 2; k++) {
		if (!past[k])
			continue;
		if (!car_sprites) {
			for (int r = 0; r < band; r++)
				if (rows[k][r])
					UI_dimRect(dst, &(SDL_Rect){0, y[k] + r, dst->w, 1}, rows[k][r]);
			continue;
		}
		SDL_Texture* t = strip_band == band && strips[k] ? PLAT_textureForSurface(strips[k]) : NULL;
		if (t)
			PLAT_spriteAdd(t, NULL, &(SDL_Rect){0, y[k], dst->w, band}, 255, &clip);
	}
}

// Stood on end: the items far to near (the selection lands on top) and the caption beside the selection, centred on
// it in the body, fading at the body's ends, then the rows' grounds over them; first..last: the items within reach.
static void carStackRender(SDL_Surface* dst, float pos, int* first, int* last) {
	float pd = pxPerDp();
	int top = barPx(), h = carBodyH(dst);
	carStackLayout(pos, first, last);
	StackView_edgeFadeBegin(dst, top, h, pic_shown, car_sprites);
	int order[CAR_STACK_ORDER_MAX];
	int count = Car_farToNear(pos, *first, *last, order, CAR_STACK_ORDER_MAX);
	float sel_y = cg.body_top + Stack_selectionY(cg.body_h, 0); // dp from the screen's top
	for (int j = 0; j < count; j++) {
		int i = order[j];
		float d = (float)i - pos, scale = Stack_item(&cg.ss, (float)i, pos).scale;
		float cy = sel_y + carStackDy(i, &pos);
		car_draw_sel = i == car_sel;
		if (cg.cut) {
			float a = Cut_alpha(d, cg.reach), w, ih;
			carCutSize(i, &w, &ih);
			if (a > 0)
				carCutAt(dst, i, w, ih, 0, cg.sg.cx, cy, scale, a, carStackWheelCard(i) ? 1.0f : carCutColour(d));
		} else {
			float a = Stack_cardAlpha(d, cg.reach);
			float w = cg.sg.w * scale * pd, ih = cg.sg.h * scale * pd;
			SDL_Rect r = {Stack_round(cg.sg.cx * pd - w / 2), Stack_round(cy * pd - ih / 2), (int)(w + 0.5f),
						  (int)(ih + 0.5f)};
			if (a > 0) // no black layer: the unlit ones grey instead (Appearance > Unselected art)
				carDrawCard(dst, i, r, a, 0.0f);
		}
		car_draw_sel = false;
	}
	CarCaption cap;
	carCaption(car_sel, 0, dst->w, false, &cap);
	int ch = 0;
	SDL_Surface* s = CarDraw_captionOrStandIn(&cap.spec, &ch, car_sprites, &car_cap_wait);
	if (s) {
		int y = Stack_round(sel_y * pd) - ch / 2; // centred on the selection, kept in the body
		if (y + ch > top + h)
			y = top + h - ch;
		if (y < top)
			y = top;
		car_draw_sel = true;
		carLayer(dst, s, (SDL_Rect){Stack_round(cg.sg.cap_x * pd), y, s->w, s->h}, 255, 0);
		car_draw_sel = false;
	}
	StackView_edgeFadeEnd(dst);
	carStackGrounds(dst, top, top + h);
}

// Prefetch (Home_prefetchStep) works for the last sprite frame's row: its selection and the items it drew, armed by
// each render and disarmed once everything ahead is built (or the row it was for is gone).
typedef struct {
	bool armed;
	int sel, n, screen_w;
	int first, last; // the items the frame drew within reach
} CarPrefetch;
static CarPrefetch car_pf;

// The Carousel, across or stood on end; what a step shows next is made between frames (Home_prefetchStep).
static void carRender(SDL_Surface* dst) {
	if (car_n <= 0)
		return;
	carGeo(dst);
	float pos = currentPos();
	CarLit_select(&car_lit, car_sel, car_snap);
	int first, last;
	if (cg.vert)
		carStackRender(dst, pos, &first, &last);
	else
		carRowRender(dst, pos, &first, &last);
	car_snap = false;
	// sprite frames only: what it builds is their textures, and a frame on the CPU draws under a context menu
	car_pf = (CarPrefetch){car_sprites, car_sel, car_n, dst->w, first, last};
}

// s's texture made ahead, a job of its own; false when it didn't fit before the deadline. One the GPU refuses is
// remembered (warmFailed) and not tried again until the selection moves.
static bool carPrefetchTexture(SDL_Surface* s, Uint32 deadline) {
	if (!s || s->userdata || warm_nfailed >= WARM_FAILED_MAX || warmFailed(s))
		return true;
	if (!RowView_jobFits(deadline, PF_JOB_ITEM))
		return false;
	Uint32 t0 = SDL_GetTicks();
	if (!PLAT_textureForSurface(s))
		warm_failed[warm_nfailed++] = s;
	RowView_jobDone(PF_JOB_ITEM, t0);
	return true;
}

// Item i's caption made ahead (ahead: a neighbour's, its game info asked behind the selection's), then its texture;
// false when it stopped at the deadline.
static bool carPrefetchCaption(int i, bool ahead, Uint32 deadline) {
	CarCaption cc;
	carCaption(i, carBesideLeft(i), car_pf.screen_w, ahead, &cc);
	SDL_Surface* s = NULL;
	int h;
	Uint32 look;
	if (!CarDraw_captionKept(&cc.spec, &s, &h, &look)) {
		if (!RowView_jobFits(deadline, PF_JOB_CAPTION))
			return false;
		Uint32 t0 = SDL_GetTicks();
		s = CarDraw_caption(&cc.spec, &h);
		RowView_jobDone(PF_JOB_CAPTION, t0);
	}
	return carPrefetchTexture(s, deadline);
}

// Item i's looks made ahead (carItemLooks: its pictures asked for, its grey copy and Home's cards composed), then their
// textures; false when it stopped at the deadline.
static bool carPrefetchItem(int i, Uint32 deadline) {
	if (!RowView_jobFits(deadline, PF_JOB_ITEM))
		return false;
	Uint32 t0 = SDL_GetTicks();
	SDL_Surface* looks[4];
	int n = carItemLooks(i, looks);
	RowView_jobDone(PF_JOB_ITEM, t0);
	for (int k = 0; k < n; k++)
		if (!carPrefetchTexture(looks[k], deadline))
			return false;
	return true;
}

// Whether a step either way can show item i: within the stack's drawn items or one past them; a cut-out in view with
// the row at the selection or a step from it; a card within the selection's window (capped to the picture pool) or
// one past it.
static bool carPrefetchWanted(int i) {
	if (i < 0 || i >= car_n)
		return false;
	if (cg.vert)
		return i >= car_pf.first - 1 && i <= car_pf.last + 1;
	int sel = car_pf.sel;
	if (cg.cut) {
		for (int at = sel - 1; at <= sel + 1; at++)
			if (at >= 0 && at < car_n && carCutInView(i, (float)at))
				return true;
		return false;
	}
	int first, last;
	Car_window((float)sel, car_n, cg.reach, &first, &last);
	Car_windowCap((float)sel, HOMEART_CARD_ROW_MAX, &first, &last);
	return i >= first - 1 && i <= last + 1;
}

bool Home_prefetchStep(Uint32 deadline) {
	if (!car_pf.armed)
		return false;
	// the row it was armed for is gone (another tab or layout, a rebuild, a new size, a moved selection): nothing until
	// the next render arms it again
	if (!Home_active() || !carousel() || !screen || screen->w != car_pf.screen_w || car_n != car_pf.n ||
		car_sel != car_pf.sel) {
		car_pf.armed = false;
		return false;
	}
	// not through the first part of a single step's slide (a held D-pad's retargets build the target's neighbours)
	if (slide_tw.active && !car_retargeted && tweenProgress(&slide_tw, slide_ms) < PREFETCH_SLIDE_SHARE)
		return true;
	int sel = car_pf.sel;
	// the selection's own caption first when the frame showed an older one of it
	if (car_cap_wait.refresh) {
		if (!carPrefetchCaption(sel, false, deadline))
			return true;
		CarDraw_captionRefreshed(&car_cap_wait);
	}
	for (int di = 1; di >= -1; di -= 2)
		if (sel + di >= 0 && sel + di < car_n && !carPrefetchCaption(sel + di, true, deadline))
			return true;
	// the items nearest first, out to those a step brings into view
	for (int d = 0; d < car_n; d++) {
		bool any = false;
		for (int sign = 1; sign >= (d ? -1 : 1); sign -= 2) {
			int i = sel + sign * d;
			if (!carPrefetchWanted(i))
				continue;
			any = true;
			if (!carPrefetchItem(i, deadline))
				return true;
		}
		if (!any && d > 1)
			break; // past both ends of what a step shows
	}
	car_pf.armed = false;
	return false;
}

// "+N" on the bar: A opens the Tools tab, or with it hidden the Tools list pushed over Home (as THIS PAGE's Tools).
static bool moreOpens(void) {
	return MenuTabs_isVisible(MENU_TAB_TOOLS) || MenuTabs_pushable(MENU_TAB_TOOLS);
}

// All games: A opens the Games tab, or with it hidden the Games list pushed over Home.
static bool allOpens(void) {
	return MenuTabs_isVisible(MENU_TAB_GAMES) || MenuTabs_pushable(MENU_TAB_GAMES);
}

// What the bar draws (the cached row's key): its places, their tools' icons, "+N", the focused place and the accent.
static Uint32 barStamp(void) {
	Uint32 h = 2166136261u;
	int v[6] = {bar.n, bar.more, bar_focus, bar_place, bar.sq, (int)accentRgb()};
	h = View_fnv(h, v, sizeof(v));
	for (int i = 0; i < bar.n; i++) {
		int t = HomeBar_tool(&bar, i);
		h = fnvStr(h, t >= 0 && t < ntools ? toolIcon(tools[t]) : "+");
	}
	return h;
}

// The bar's places into s, the screen's y moved by dy: a tool's icon white at full strength, fitted into HOMEBAR_ICON
// of its square either way and centred; "+N" in the hint labels' font, white at 70%. The focused place ringed outside
// its square: black, then the accent.
static void drawBar(SDL_Surface* s, int dy) {
	int box = (int)(bar.sq * HOMEBAR_ICON + 0.5f);
	for (int i = 0; i < bar.n; i++) {
		int x = bar.x[i], y = bar.y + dy;
		int t = HomeBar_tool(&bar, i);
		if (t >= 0 && t < ntools) {
			const char* file = toolIcon(tools[t]);
			SDL_Rect ink;
			SDL_Surface* icon = Tiles_toolIconSized(file, box, &ink);
			if (icon && ink.w > box) // a wide one: its width to the box instead
				icon = Tiles_toolIconSized(file, box * box / ink.w, &ink);
			if (icon && ink.w > 0 && ink.h > 0)
				SDL_BlitSurface(icon, &ink, s, &(SDL_Rect){x + (bar.sq - ink.w) / 2, y + (bar.sq - ink.h) / 2, ink.w, ink.h});
		} else if (bar.more > 0) {
			char more[16];
			snprintf(more, sizeof(more), "+%d", bar.more);
			SDL_Surface* text = GFX_getCachedText(font.tiny, more, C_WHITE);
			if (text) { // the text cache's surface: its alpha put back after
				SDL_SetSurfaceAlphaMod(text, 179);
				SDL_BlitSurface(text, NULL, s, &(SDL_Rect){x + (bar.sq - text->w) / 2, y + (bar.sq - text->h) / 2});
				SDL_SetSurfaceAlphaMod(text, 255);
			}
		}
		if (bar_focus && i == bar_place) {
			int g = bar.ring_gap, w = bar.ring, o = g + w;
			strokeRounded(s, x - o, y - o, bar.sq + 2 * o, bar.sq + 2 * o, bar.radius + o, w, cardBg(true), 255);
			strokeRounded(s, x - g, y - g, bar.sq + 2 * g, bar.sq + 2 * g, bar.radius + g, g, C_BLACK, 255);
		}
	}
}

// The bottom row with tools into s (its top at `top`, the screen's y moved by dy there): the hint bar's scrim at
// ground (0: none, the Grid lays its own ground under the row), the tools from the left margin and, with pairs, the
// hints ending at the right margin: at most two, in the room the bar leaves them.
static void drawToolsRow(SDL_Surface* s, int top, int dy, char** pairs, Uint8 ground) {
	static SDL_Surface* scrim = NULL;
	static Uint8 scrim_a = 0;
	if (scrim && scrim_a != ground) { // the Carousel's eases with its Backdrop picture
		SDL_FreeSurface(scrim);
		scrim = NULL;
	}
	scrim_a = ground;
	SDL_Surface* sc = ground ? UI_getScrimAlpha(&scrim, s->w, barPx(), ground) : NULL;
	if (sc)
		SDL_BlitSurface(sc, NULL, s, &(SDL_Rect){0, top});
	drawBar(s, dy);
	if (pairs)
		UI_renderButtonHintsEnd(s, pairs, s->w - Home_edgePx(), bar.room, 2);
}

static void renderHints(SDL_Surface* dst) {
	// no bottom row (Layouts > Button hints hidden and no tools pinned): nothing, a volume or brightness change included
	if (!bottomRow())
		return;
	bool hints = CFG_getButtonHints(), tools_row = bar.n > 0;
	char* pairs[16] = {NULL};
	int p = 0;
	if (CFG_getShowRecentHint()) { // Layouts > Button hints > Recent hint (SELECT still opens the Game Switcher)
		pairs[p++] = "SELECT";
		pairs[p++] = "RECENT";
	}
	if (CFG_getShowSearchHint() && !GetHDMI()) { // Search hint (START still searches when it is hidden)
		pairs[p++] = "START";
		pairs[p++] = "SEARCH";
	}
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	static char tool_name[64]; // the A label on a tool: its name in capitals
	// "+N": A opens the Tools tab; This month (and the Most played card with its game gone): Game Tracker; Pick a
	// game: the Consoles tab, else the Games tab; All games: the Games tab; each when there is one. The Most played
	// card while the stats are pending: nothing yet
	if (!e) {
		bool opens = bar_focus							  ? moreOpens()
					 : opensTracker(t)					  ? gameTracker() != NULL
					 : t && t->kind == HOME_TILE_CONTINUE ? pickGameTab() != MENU_TAB_COUNT
					 : t && t->kind == HOME_TILE_ALL	  ? allOpens()
														  : false;
		if (opens) {
			pairs[p++] = "A";
			pairs[p++] = "OPEN";
		}
	} else {
		pairs[p++] = "MENU";
		pairs[p++] = "OPTIONS";
		// Y still starts netplay when the hint is hidden (Appearance > Show netplay hint)
		if (t->kind != HOME_TILE_TOOL && CFG_getShowNetplayHint() && GameList_entryNetplayCapable(e)) {
			pairs[p++] = "Y";
			pairs[p++] = "NETPLAY";
		}
		if (xResumes(t)) { // A starts fresh: X keeps the save state's resume (as the Game Switcher)
			pairs[p++] = "X";
			pairs[p++] = "RESUME";
		}
		pairs[p++] = "A";
		if (t->kind == HOME_TILE_TOOL) {
			size_t i = 0;
			for (const char* c = View_displayName(e); *c && i + 1 < sizeof(tool_name); c++)
				tool_name[i++] = (char)toupper((unsigned char)*c);
			tool_name[i] = '\0';
			pairs[p++] = tool_name;
		} else {
			bool resumes = focus_can_resume && CFG_getAResumes(); // A resumes (Settings > System), as launchGame
			pairs[p++] = plainDir(t) ? "OPEN" : resumes ? "RESUME"
														: "PLAY";
		}
	}
	char** shown = hints ? pairs : NULL; // the tools alone with the hints hidden
	// The row changes only with the focus: render it once into its own surface and copy it (the scrim alone blends
	// ~100k pixels a frame). A hardware hint (volume, brightness) is drawn straight, uncached. The Grid's tiles run on
	// under the row: its ground is black at 90% over them (as the top row's), and the row's words and icons are laid over
	// that instead of copied.
	int bar_h = barPx();
	bool grid_row = gridMode();
	// the row's ground: none on the Grid (its own, laid under the row), the Carousel's the rows' ground over its
	// Backdrop picture as it eases (CarPicture_rowAlpha)
	Uint8 ground = grid_row ? 0 : carousel() ? CarPicture_rowAlpha()
											 : UI_MENU_BAR_ALPHA;
	if (grid_row && bar_h > 0 && bar_h <= dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, dst->h - bar_h, dst->w, bar_h}, UI_MENU_BAR_ALPHA);
	if (PWR_getShowSetting() || bar_h <= 0 || bar_h > dst->h) {
		if (tools_row)
			drawToolsRow(dst, dst->h - bar_h, 0, shown, ground);
		else
			UI_renderButtonHintBarEx(dst, pairs, ground);
		return;
	}
	char key[sizeof(hint_key)];
	int n = snprintf(key, sizeof(key), "%dx%d@%g%s|%d", dst->w, bar_h, FIXED_SCALE, grid_row ? "|g" : "", ground);
	if (tools_row)
		n += snprintf(key + n, sizeof(key) - n, "|bar %08x%s", (unsigned)barStamp(), hints ? "" : " alone");
	for (int i = 0; shown && shown[i] && n < (int)sizeof(key); i++)
		n += snprintf(key + n, sizeof(key) - n, "|%s", shown[i]);
	if (!hint_bar || hint_bar->w != dst->w || hint_bar->h != bar_h || strcmp(key, hint_key) != 0) {
		if (hint_bar && (hint_bar->w != dst->w || hint_bar->h != bar_h)) {
			SDL_FreeSurface(hint_bar);
			hint_bar = NULL;
		}
		if (!hint_bar)
			hint_bar = SDL_CreateRGBSurfaceWithFormat(0, dst->w, bar_h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!hint_bar) {
			if (tools_row)
				drawToolsRow(dst, dst->h - bar_h, 0, shown, ground);
			else
				UI_renderButtonHintBarEx(dst, pairs, ground);
			return;
		}
		SDL_FillRect(hint_bar, NULL, 0);
		if (tools_row) // the surface is the row: the screen's y moved up by the row's top
			drawToolsRow(hint_bar, 0, -(dst->h - bar_h), shown, ground);
		else // its bar is the whole surface (bottom-aligned, bar_h tall)
			UI_renderButtonHintBarEx(hint_bar, pairs, ground);
		snprintf(hint_key, sizeof(hint_key), "%s", key);
	}
	if (grid_row) {
		overPremul(hint_bar, dst, 0, dst->h - bar_h);
		return;
	}
	// copied (the screen is clear under it), but blended over a Backdrop picture drawn into the screen
	bool over = pic_shown && !car_sprites;
	SDL_SetSurfaceBlendMode(hint_bar, over ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
	SDL_BlitSurface(hint_bar, NULL, dst, &(SDL_Rect){0, dst->h - bar_h});
}
///////////////////////////////////////
// The Minimal

static void listTagText(int row, char* out, size_t size);
static SDL_Surface* tagSurface(const char* text, bool lit, bool minimal);

static int minCount(void) {
	return HomeList_count(ngames, nshelf);
}

// Row i's name: Continue's game (Pick a game with none), a pinned game or a shelf game.
static const char* minLabel(int i) {
	HomeListItem it = HomeList_item(i, ngames, nshelf);
	Entry* e = it.kind == HOMELIST_GAME ? games[it.ref] : it.kind == HOMELIST_SHELF ? shelf_games[it.ref]
																					: cont;
	if (e)
		return View_displayName(e);
	return it.kind == HOMELIST_CONTINUE ? "Pick a game" : "";
}

// Row i's tag at the Minimal's size (NULL: none) and its box.
static SDL_Surface* minTag(int i, MinBodyTag* t) {
	char text[32];
	listTagText(i, text, sizeof(text));
	SDL_Surface* s = text[0] ? tagSurface(text, false, true) : NULL;
	*t = MinBody_tag(pxPerDp(), 0);
	t->w = s ? s->w : 0;
	return s;
}

// Row i's name, fitted to its row less its tag (the name ellipsizes first so the tag always shows after it), and the
// tag.
static MinName* minName(int i, SDL_Surface** tag, MinBodyTag* t) {
	*tag = minTag(i, t);
	int room = MinBody_nameRoom(&min_body, *tag ? t->gap + t->w : 0);
	return MinNames_get(&min_names, &min_m, i, min_sel, minLabel(i), room);
}

// The names hold still on the selection, lit, as sprites: the selected one's marquee may run.
static bool minStill(void) {
	return min_sprites && !bar_focus && !slide_tw.active && !min_glide.dir && !min_open.active;
}

// Row i's name went to the marquee: selected, still and cut (a name that fits never scrolls: the grown font measures
// a little wider than the grow, which would scroll it by a pixel or two; a room too small for any text has none).
static bool minOnMarquee(int i, const MinName* s) {
	return i == min_sel && minStill() && s->solid && s->text[0] && strcmp(s->text, minLabel(i)) != 0;
}

// The names near the selection on the body, each with its tag at its row's alpha (the tag keeps its size and its grey
// while the selected name grows in the accent); with the bottom row holding the focus none is lit, the name last
// selected keeping its place. The overlay fades show at an edge only while a name lies past it.
static void minDraw(SDL_Surface* dst) {
	int n = minCount();
	if (!min_have_m || n <= 0 || min_body.bottom <= min_body.top)
		return;
	bool lit = !bar_focus;
	float p = currentPos();
	SDL_Rect clip = {0, min_body.top, dst->w, min_body.bottom - min_body.top}, prev;
	SDL_GetClipRect(dst, &prev);
	SDL_SetClipRect(dst, &clip);
	int first, end;
	MinBody_window(&min_body, p, n, &first, &end);
	for (int i = first; i < end; i++) {
		SDL_Surface* tag;
		MinBodyTag t;
		MinName* s = minName(i, &tag, &t);
		float y = MinBody_nameY(&min_body, i, p, lit);
		float a = MinBody_alpha(&min_body, i, p, lit);
		if (i != min_sel) // A: the others fade out before the band
			a *= MinOpen_othersAlpha(&min_open);
		float scale = MinBody_scale(i, p, lit);
		MinDraw_nameAt(s, &min_m, min_body.x, (int)lroundf(y), a, MinBody_fill(i, p, lit), scale, &clip, min_sprites,
					   dst);
		if (tag) {
			// at the room's end once the name is on the marquee (as the List's tag): the whole name runs up to it
			int tx, ty, name_w = minOnMarquee(i, s) ? s->room : s->text_w;
			MinBody_tagAt(min_body.x, y, scale, name_w, min_m.ascent, min_body.name_px, &t, &tx, &ty);
			MinDraw_blit(tag, (SDL_Rect){tx, ty, 0, 0}, a, &clip, 255, min_sprites, dst);
		}
	}
	SDL_SetClipRect(dst, &prev);
	// unclipped: a dropped bottom row's dim lies below the band
	GameList_bodyFades(dst, min_body.top, min_body.bottom, min_body.fade, MinBody_moreAbove(&min_body, p, lit),
					   MinBody_moreBelow(&min_body, n, p, lit), min_sprites);
}

static void minRender(SDL_Surface* dst) {
	min_sprites = !ContextMenu_isOpen(); // a context menu draws on the screen, which sprites would cover
	minFonts();
	minDraw(dst);
}

// The selected cut name's whole text on the List's marquee while the names hold still; else none. Last in the frame: a
// scrolling strip presents the frame itself.
static void minMarquee(void) {
	MinName* s = NULL;
	if (minFonts() && min_sel >= 0 && min_sel < minCount() && minStill()) {
		SDL_Surface* tag;
		MinBodyTag t;
		s = minName(min_sel, &tag, &t);
	}
	if (!s || !minOnMarquee(min_sel, s)) {
		GameList_minimalMarquee(NULL, NULL, 0, 0, 0, (SDL_Color){0}, NULL);
		return;
	}
	SDL_Color acc = UI_accent();
	acc.a = 255;
	int y = (int)lroundf(MinBody_nameY(&min_body, min_sel, currentPos(), true));
	GameList_minimalMarquee(minLabel(min_sel), min_m.grown, min_body.x, y, (int)(s->room * MINBODY_GROW), acc,
							PLAT_textureForSurface(s->solid));
}

// A on a name: its band starts on its row, the name as it was drawn (at the grow); false with Menu animations off
// (the item opens straight away).
static bool minOpenStart(void) {
	if (!minFonts() || min_sel < 0 || min_sel >= minCount())
		return false;
	SDL_Surface* tag;
	MinBodyTag t;
	MinName* s = minName(min_sel, &tag, &t);
	float p = currentPos();
	SDL_Rect from = {min_body.x, (int)lroundf(MinBody_nameY(&min_body, min_sel, p, true)), s->text_w,
					 min_body.pitch};
	return MinOpen_startName(&min_open, &min_m, s->text, from, MinBody_scale(min_sel, p, true));
}

// A new selection: the names slide there from wherever they are (a held D-pad retargets the slide).
static void minSetSel(int sel) {
	pos_from = currentPos();
	pos_to = (float)sel;
	slide_ms = SLIDE_MS;
	slide_decel = false;
	tweenStart(&slide_tw);
	if (!slide_tw.active)
		pos_from = pos_to;
	min_sel = sel;
	readyFocus();
}

// The held glide begins (on UP/DOWN's first repeat), from wherever the names are.
static void minGlideStart(int dir) {
	HomeMin_glideStart(&min_glide, dir, currentPos(), SDL_GetTicks());
	slide_tw.active = false;
}

// Let go: the names ease out into the next name the glide was heading for, from its speed.
static void minGlideRelease(void) {
	pos_from = min_glide.pos;
	pos_to = (float)HomeMin_glideSettle(&min_glide, minCount(), &slide_ms);
	slide_decel = true;
	tweenStart(&slide_tw);
	if (!slide_tw.active || pos_from == pos_to)
		slide_tw.active = false, pos_from = pos_to;
	if ((int)pos_to != min_sel) {
		min_sel = (int)pos_to;
		readyFocus();
	}
}

// A frame of the held glide; the selection the name nearest. Let go (or the other way pressed), minGlideRelease.
static void minGlideStep(bool* dirty) {
	if (!min_glide.dir)
		return;
	if (min_open.active || PAD_justPressed(BTN_A) || !PAD_isPressed(min_glide.dir > 0 ? BTN_DOWN : BTN_UP) || PAD_isPressed(min_glide.dir > 0 ? BTN_UP : BTN_DOWN)) {
		minGlideRelease();
		*dirty = true;
		return;
	}
	HomeMin_glideStep(&min_glide, SDL_GetTicks(), minCount());
	int sel = (int)roundf(min_glide.pos);
	if (sel != min_sel) {
		min_sel = sel;
		readyFocus();
	}
	*dirty = true;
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
		gridRender(dst);
		renderHints(dst);
		return;
	}
	int bar_h = barPx(), body_h = carBodyH(dst);
	// sprites: not under a context menu (it draws on the screen, which they would cover)
	car_sprites = !ContextMenu_isOpen();
	car_uploads = 0;
	car_upload_waiting = false;
	car_pf.armed = false; // armed again by a row drawn this frame
	if (body_h > 0) {
		// the screen under the band is still clear here (nextui.c drew only the bars, and the Backdrop picture under
		// them), so the items go straight on
		SDL_SetClipRect(dst, &(SDL_Rect){0, bar_h, dst->w, body_h});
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

void Home_renderListHints(SDL_Surface* dst) {
	if (Home_isList())
		renderHints(dst);
}

// Row's reason tag on the List and the Minimal ("" none): Continue's (none for Pick a game), none for a pin, a shelf
// game's why (its play time or when last played while Layouts > Home > Info > Play time shows them).
static void listTagText(int row, char* out, size_t size) {
	HomeListItem it = HomeList_item(row, ngames, nshelf);
	HomeNameIn in = {0};
	in.kind = it.kind != HOMELIST_CONTINUE ? HOMENAME_PIN : cont ? HOMENAME_CONTINUE
																 : HOMENAME_PICK;
	if (it.kind == HOMELIST_SHELF && it.ref < nshelf)
		shelfNameIn(it.ref, &in);
	in.time_shown = CFG_getInfoTime(INFO_PAGE_HOME);
	HomeName_tag(&in, time(NULL), out, size);
}

// The tag's font (TEXT_LIST_TAG, the List's own face: the handheld has no medium one) and its px; NULL with none.
static TTF_Font* listTagFont(int* px_out) {
	int tag_px = (int)TextPx_for(TEXT_LIST_TAG, UIScale_deviceIndex(UI_DEVICE_NAME));
	*px_out = tag_px;
	return tag_px > 0 ? UIFont_getPx(tag_px, false) : NULL;
}

// A reason tag: the word inside a fully round outline, no fill, both in one ink (unlit the list's text colour at 38%,
// lit the on-accent ink at 70%, so it sits under the name's weight). One surface in straight alpha (a sprite's): every
// pixel the ink's colour, its alpha the larger of the ring's and the glyphs' coverage times the ink's, so the word and
// the ring blend over the row as one layer. The List's at its tag size (HomeList_outlineTag); the Minimal's (minimal)
// at the Minimal body's, the word centred in the box, never lit. Cached by word, look and key (list_tags), remade when
// the size or ink moves.
static SDL_Surface* tagSurface(const char* text, bool lit, bool minimal) {
	int tag_px;
	TTF_Font* f;
	if (minimal) {
		tag_px = MinBody_tag(pxPerDp(), 0).text_px;
		f = tag_px > 0 ? UIFont_getPx(tag_px, false) : NULL;
		lit = false;
	} else {
		f = listTagFont(&tag_px);
	}
	if (!f || !text || !text[0])
		return NULL;
	SDL_Color ink = lit ? UI_onAccent() : UI_getListTextColor(false);
	int ink_a = lit ? 179 : 97;
	Uint32 key = 2166136261u;
	key = View_fnv(key, &tag_px, sizeof(tag_px));
	key = View_fnv(key, &ink.r, 3);
	int slot = 0;
	for (int i = 0; i < LIST_TAGS; i++) {
		if (list_tags[i].s && list_tags[i].lit == lit && list_tags[i].minimal == minimal && list_tags[i].key == key &&
			!strcmp(list_tags[i].text, text)) {
			list_tags[i].lru = ++list_tags_tick;
			return list_tags[i].s;
		}
		if (!list_tags[i].s || (list_tags[slot].s && list_tags[i].lru < list_tags[slot].lru))
			slot = i;
	}

	int w, h, pad_x, glyph_y, line;
	if (minimal) {
		MinBodyTag t = MinBody_tag(pxPerDp(), textW(f, text));
		w = t.w, h = t.h, pad_x = t.pad_x, line = t.ring;
		glyph_y = (h - TTF_FontHeight(f)) / 2;
	} else {
		HomeListOutlineTag t = HomeList_outlineTag(pxPerDp(), TTF_FontHeight(f), textW(f, text));
		w = t.w, h = t.h, pad_x = t.pad_x, line = t.line;
		glyph_y = t.pad_y;
	}
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_Color solid = {ink.r, ink.g, ink.b, 255};
	SDL_Surface* glyphs = GFX_renderText(f, text, solid);
	SDL_Surface* g = glyphs ? SDL_ConvertSurfaceFormat(glyphs, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
	if (glyphs)
		SDL_FreeSurface(glyphs);
	// the ring: the stadium's coverage less the one inset by the line, each anti-aliased as a half-px edge
	float r = h / 2.0f, r_in = r - line;
	Uint32 rgb = (Uint32)ink.r << 16 | (Uint32)ink.g << 8 | ink.b;
	for (int y = 0; y < h; y++) {
		Uint32* row = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		int gy = y - glyph_y;
		const Uint32* grow = g && gy >= 0 && gy < g->h ? (const Uint32*)((const Uint8*)g->pixels + gy * g->pitch) : NULL;
		for (int x = 0; x < w; x++) {
			float cx = x + 0.5f < r ? r : x + 0.5f > w - r ? w - r
														   : x + 0.5f;
			float dx = x + 0.5f - cx, dy = y + 0.5f - r;
			float d = sqrtf(dx * dx + dy * dy);
			float cov = clamp01(r - d + 0.5f) - clamp01(r_in - d + 0.5f);
			int gx = x - pad_x;
			if (grow && gx >= 0 && gx < g->w) {
				float ga = (grow[gx] >> 24) / 255.0f;
				if (ga > cov)
					cov = ga;
			}
			row[x] = (Uint32)(cov * ink_a + 0.5f) << 24 | rgb;
		}
	}
	if (g)
		SDL_FreeSurface(g);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);

	GFX_freeSurfaceAndTexture(list_tags[slot].s);
	snprintf(list_tags[slot].text, sizeof(list_tags[slot].text), "%s", text);
	list_tags[slot].lit = lit;
	list_tags[slot].minimal = minimal;
	list_tags[slot].key = key;
	list_tags[slot].s = s;
	list_tags[slot].lru = ++list_tags_tick;
	return s;
}

// The gap between the name and the tag (px), 0 with no tag font.
static int listTagGap(void) {
	int tag_px;
	TTF_Font* f = listTagFont(&tag_px);
	return f ? HomeList_outlineTag(pxPerDp(), TTF_FontHeight(f), 0).gap : 0;
}

int Home_listTagWidth(int row) {
	char text[32];
	listTagText(row, text, sizeof(text));
	SDL_Surface* s = text[0] ? tagSurface(text, false, false) : NULL;
	return s ? listTagGap() + s->w : 0;
}

void Home_listDrawTag(SDL_Surface* dst, int row, int x, int text_y, int text_h, bool lit, bool sprite,
					  const SDL_Rect* clip) {
	char text[32];
	listTagText(row, text, sizeof(text));
	SDL_Surface* s = text[0] ? tagSurface(text, lit, false) : NULL;
	if (!s)
		return;
	SDL_Rect r = {x + listTagGap(), text_y + (text_h - s->h) / 2, s->w, s->h};
	SDL_Texture* tex = sprite ? PLAT_textureForSurface(s) : NULL;
	if (tex)
		PLAT_spriteAdd(tex, NULL, &r, 255, clip);
	else // dst's clip rect is the caller's (the rows' body)
		SDL_BlitSurface(s, NULL, dst, &r);
}

bool Home_animating(void) {
	if (!Home_active()) {
		scroll_tw.active = sel_tw.active = slide_tw.active = false;
		scroll_from = scroll_to;
		if (min_glide.dir) // left Home mid-glide: settled on its name
			pos_to = (float)min_sel, min_glide.dir = 0;
		pos_from = pos_to;
		return false;
	}
	bool a = tweenTick(&scroll_tw, SCROLL_MS);
	bool b = tweenTick(&sel_tw, SEL_MS);
	bool c = tweenTick(&slide_tw, slide_ms);
	if (a && !scroll_tw.active)
		scroll_from = scroll_to;
	if (c && !slide_tw.active)
		pos_from = pos_to;
	// the Carousel: an item lighting up, the row following its caption's height, the row greying as the bottom row
	// takes the focus, the Backdrop picture's crossfade and the rows' ground easing
	bool car = false;
	if (carousel()) {
		bool lit = tweenTick(&car_lit.tw, CAR_LIT_MS);
		bool glide = tweenTick(&car_glide.tw, CAR_GLIDE_MS);
		bool focus = tweenTick(&focus_tw, CAR_LIT_MS);
		bool pic = pic_mine && CarPicture_animating();
		bool cap = CarDraw_captionOwed(&car_cap_wait); // the selection's caption being made between frames
		car = lit || glide || focus || pic || cap || car_upload_waiting;
	}
	return a || b || c || car || min_open.active || min_glide.dir;
}

///////////////////////////////////////
// Input

// The Grid's focus on item i: every tile whose look changes crossfades from the look it had (from_bar: the bar held
// the focus), and the page scrolls to the item's row (the only thing that scrolls it).
static void gridSetFocus(int i, bool from_bar) {
	grid_prev = grid_sel;
	grid_prev_bar = from_bar;
	grid_sel = i;
	tweenStart(&sel_tw);
	float target = HomeGrid_scrollFor(&grid, grid_sel);
	if (fabsf(target - scroll_to) > 0.001f) {
		scroll_from = currentScroll();
		scroll_to = target;
		tweenStart(&scroll_tw);
		if (!scroll_tw.active)
			scroll_from = scroll_to;
	}
	readyFocus();
}

// The Carousel's selection on item i: the row slides there from wherever it is (a held D-pad retargets the slide, as
// the game lists' Carousel).
static void setCarFocus(int i) {
	if (i != car_sel) {
		car_retargeted = slide_tw.active && tweenProgress(&slide_tw, slide_ms) < 1.0f;
		warm_nfailed = 0; // moved: a texture that failed may be made now
		pos_from = currentPos();
		pos_to = (float)i;
		slide_ms = SLIDE_MS;
		slide_decel = false;
		tweenStart(&slide_tw);
		if (!slide_tw.active)
			pos_from = pos_to;
	}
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
	sel_tw.active = false;
	if (gridMode()) {
		grid_prev = grid_sel;
		grid_prev_bar = false;
		tweenStart(&sel_tw);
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
