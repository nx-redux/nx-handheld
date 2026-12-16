// The Home tab (home.h). Grid: one unit grid (home_grid.c: units, packing, scroll, D-pad in screen px) holding
// Continue (or Pick a game), the This month and Most played cards, the pinned games and the shelves' games
// (home_shelves.c), named by the name line under the top row (home_name.c); tiles run on under the top and bottom
// rows' 90% grounds as far as the screen's edges. The pinned tools are on the bottom row (home_bar.c). With Layouts >
// Home layout on Carousel, home_carousel_layout.c's row (Continue and the pinned games) and the stats strip
// (home_strip.c) take the grid's place; the cards' cache, the bottom row, A, X and MENU are shared. On List
// (home_list_layout.c), gamelist.c draws the rows as the frame's List over a list of Home's own (Home_listDir:
// Continue, the pinned games, then the shown shelves' games; no strip); this file keeps the rows, their reason tags,
// the art, the hints and the input. A List with no Continue (a fresh install) draws the Carousel's Pick a game instead.
//
// Drawing: the page is painted straight onto the screen. Each tile is composed once into its own surface (base,
// picture, fade, text, edge, anti-aliased corners) and cached under a key of its kind, size, look and a stamp of what
// it shows; a tile is recomposed only when its key changes. A look change crossfades the cached new look over the old
// one. The Grid's look is a grey level per game picture (Appearance > Unselected art, HomeGrid_artLevel) with a ring
// on the selection; the Carousel's is plain (picture in grey at 25%, text dimmed) or lit (in colour). The strip, the
// name line and the bottom row are each rendered whole into a surface of their own when their text changes.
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

#include "content.h"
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
#include "infoband.h"
#include "launcher.h"
#include "list_window.h"
#include "scroll_fade.h"
#include "menuart.h"
#include "menutabs.h"
#include "ui_menubar.h" // UI_statusWidth
#include "minimal_draw.h"
#include "placeholder_art.h"
#include "recents.h"
#include "row_model.h"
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

#define BORDER_ALPHA 36 // white at 14%: a subtle grey edge on every card (as the Grid's tiles)
#define SEL_MS 120		// selection crossfade
#define SCROLL_MS 320	// page scroll, UI_easeStandard
#define SLIDE_MS 300	// the Carousel row's slide, UI_easeStandard (as the game lists' Carousel)
#define LINE_MAX MIN_LINE_MAX
#define PENDING "\xE2\x80\xA6" // U+2026: a card's or the name line's value before the stats arrive

// The Carousel's caption and the stats strip's type (Brick px at Home's scale)
#define STRIP_PX 27.0f
#define CONT_TITLE_PX 44.0f
#define CONT_SUB_PX 31.0f
#define CONT_INSET 29.0f
#define CONT_TITLE_UP 74.0f // the title's baseline above the card's bottom
#define CONT_SUB_UP 31.0f

static const SDL_Color C_WHITE = {255, 255, 255, 255};
static const SDL_Color C_BLACK = {0, 0, 0, 255};
static const SDL_Color C_GREY = {0x99, 0x99, 0x99, 255}; // COLOR_GRAY, the hint grey
static const SDL_Color C_DOT = {0x55, 0x55, 0x55, 255};	 // the strip's middle dot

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
// A count due, asked for once Home shows a layout that draws one (the List shows neither the strip nor the cards: a
// count meanwhile would be a worker pass for nothing; a switch to another layout asks then).
static bool stats_wanted = false;
// GameList_render's frame (Home_frameHold): Home brought up to date at its start, then left as built until it ends.
static bool frame_held = false;
static unsigned card_epoch = 0; // bumped when what the cards show may have changed (see stampEpoch)
// The stats are asked for again when the local day changes while Home stays shown (a midnight rollover, a wake from
// sleep the next day): checked once a wall-clock minute (ensureBuilt), the worker's key check keeps it cheap.
static int stats_day = 0;			// HomeStats_localDay of the last request
static long long stats_minute = -1; // time(NULL) / 60 at the last check
static unsigned built_root = 0;		// the root Directory's serial (0 = none)
static int built_w = 0, built_h = 0, built_lines = -1;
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
// shown or no Continue, or on List with a shelf shown (shelvesRequestIfDue): held until then, so a switch to either
// within the same show still asks.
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

// The Carousel (Layouts > Home layout): built instead of `layout` while it is the stored style (read on each use; the
// settings pak restarts nextui anyway)
static int built_style = -1;
static int built_bottom = -1; // bottomRow() as the layout was built (it sizes the page)
static HomeCarLayout car;
static HomeCarFocus car_focus = {0};
static HomeTile car_tile;												   // the focused item as a tile (focusedTile)
static int car_full_w = 0, car_full_h = 0, car_side_w = 0, car_side_h = 0; // the centre tile and a neighbour (px)
static float pos_from = 0, pos_to = 0;									   // the row's position: the selection's index, tweened between
static Tween slide_tw;
static unsigned slide_ms = SLIDE_MS; // the slide's length: SLIDE_MS, or the Minimal's settle (minGlideRelease)
static bool slide_decel = false;	 // the slide eases out (the Minimal's settle) rather than UI_easeStandard
static HomeMinGlide min_glide;		 // the Minimal's held glide (minGlideStep)
static bool focus_can_resume = false;

// The List (Layouts > Home layout: List, with a Continue): its rows as a Directory of Home's own for gamelist.c's List
// (the entries borrowed: Continue's, stack[0]'s and the shelves' picks), its serial apart from every Directory_new's
// (they count up from 1), so the pill snaps on a rebuild as on a new list
static Directory hl_dir;
static Array* hl_entries = NULL;
static unsigned hl_gen = 0;
static HomeListGeom hl_geom;
static HomeTile hl_tile; // the selected row as a tile (focusedTile)
// The List's reason tags, each word in each ink made once (listTagSurface): a screen shows a handful of words at a
// time, and a shelf's times recur across rows
#define LIST_TAGS 24
static struct {
	char text[32];
	bool lit;
	Uint32 key; // the tag's px and its ink
	SDL_Surface* s;
	unsigned lru;
} list_tags[LIST_TAGS];
static unsigned list_tags_tick = 0;

// The Minimal (Layouts > Home layout: Minimal): the List's rows (Continue or Pick a game, the pinned games) as big
// names, the selection one row under the strip, solid in the accent, the others its outline fading with their distance
// (HomeMin_alpha). Each name is rendered once, solid and outlined, into its own surface (minBuild); a frame only blits
// them. The row's slide is the Carousel's (pos_from / pos_to). The look itself (the font, the outline, the fade steps,
// the open band) is minimal_draw's, shared with the tabs' and game lists' Minimal (minview.c).
#define MIN_UNDER_STRIP 0.3f // a name above the body's top (behind the strip) keeps this share of its fade
#define MIN_TAG_K 1.25f		 // the tag pill's text: a step (x 1.25) over the Continue badge's (TEXT_HOME_CONT_BADGE)
#define MIN_ROWS (1 + HOME_MAX_PINS)
typedef struct {
	SDL_Surface* solid;	  // the name's lines in the accent (straight alpha), its outline offset included
	SDL_Surface* outline; // the same lines as outlines
	int h;				  // its rows' height: lines x the pitch, and the gap to the next name
	int tag;			  // its tag (0 none, 1 Continue) at the end of its name
	int tag_x, tag_line;  // where the tag sits: px from the name's left, on which line
} MinRow;
static int min_sel = 0; // the selected row, in HomeList order
static int min_n = 0;	// rows built (0: build on the next draw)
static MinRow min_rows[MIN_ROWS];
static int min_tops[MIN_ROWS]; // each row's top in the stacked names (px from the first's)
static MinMetrics min_m;
static int min_area_top = 0;
static SDL_Surface* min_tags[2] = {NULL, NULL}; // the tag pills by kind (minTag: Continue's, 1)
static MinOpen min_open;
static bool min_sprites = false; // this frame draws the names as GPU sprites (not under a context menu: as the Carousel)
// With Page title or Button hints hidden the names run on to the screen's top or bottom edge under a fade to black
// (MinFade), instead of stopping at the bar's room.
static MinFade min_fade[2]; // top, bottom
// The top bar's own pixels (the status icons nextui drew there), copied for a sprite over the top fade
static SDL_Surface* min_bar = NULL;
static Uint32 min_bar_key = 0;
static void minFree(void);

static Tween sel_tw;
static float scroll_from = 0, scroll_to = 0; // the Grid's page scroll, screen px (the other layouts don't scroll)
static Tween scroll_tw;

static SDL_Surface* hint_bar = NULL; // the rendered hint bar (see renderHints)
static char hint_key[256];
static SDL_Surface* strip_surf = NULL; // the strip, rendered whole (see drawStrip)
static Uint32 strip_key = 0;
static int strip_top = 0; // the surface's top on the unscrolled page (px)

static void cardCacheClear(void);
static void gridSurfacesFree(void);
static void stretchFree(void);
static void pickArtFree(void);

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

// The stats strip is drawn at the UI scale, not Home's: its Brick px at FIXED_SCALE / 3 (× this in px()), 1:1 on the Brick.
static float stripK(void) {
	return FIXED_SCALE / homeScale();
}

// The stats strip's text size in px (ui_text_sizes.h: set per device), and that over the size the UI scale alone gives
// it (STRIP_PX at Home's scale), for the strip's spacing to grow with it.
static int statsPx(void) {
	return (int)TextPx_for(TEXT_HOME_STATS, UIScale_deviceIndex(UI_DEVICE_NAME));
}
static float statsTextK(void) {
	int base = px(STRIP_PX * stripK());
	return base > 0 ? (float)statsPx() / base : 1.0f;
}

// The List with no Continue (a fresh install) draws the Carousel's Pick a game instead.
static bool carousel(void) {
	return built_style == HOME_STYLE_CAROUSEL || (built_style == HOME_STYLE_LIST && !cont);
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

static int radiusPx(void) {
	return px(HOME_RADIUS);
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

static void drawTextBaseline(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int baseline,
							 int alpha) {
	if (f)
		drawText(dst, f, text, c, x, baseline - TTF_FontAscent(f), alpha);
}

// `in` cut to max_w with "..." (out: LINE_MAX); empty when nothing fits (MinDraw_ellipsize)
static void ellipsize(TTF_Font* f, const char* in, char* out, int max_w) {
	MinDraw_ellipsize(f, in, out, max_w);
}

// Greedy word wrap into at most max_lines lines, the last ellipsized (MinDraw_wrap). Returns the count.
static int wrapLines(TTF_Font* f, const char* text, int max_w, int max_lines, char lines[][LINE_MAX]) {
	return MinDraw_wrap(f, text, max_w, max_lines, lines);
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
	if (listMode() || minimalMode()) { // the selected row: Continue (or Pick a game), a pin or (List) a shelf game
		HomeListItem it = minimalMode() ? HomeList_item(min_sel, ngames, 0)
										: HomeList_item(hl_dir.selected, ngames, nshelf);
		HomeTileKind kind = it.kind == HOMELIST_GAME	? HOME_TILE_GAME
							: it.kind == HOMELIST_SHELF ? HOME_TILE_SHELF
														: HOME_TILE_CONTINUE;
		hl_tile = (HomeTile){kind, it.ref, {0, 0, 0, 0}};
		return &hl_tile;
	}
	if (carousel()) { // the row's item: Continue (or Pick a game) first, then the games
		if (car_focus.sel > 0 && car_focus.sel <= ngames)
			car_tile = (HomeTile){HOME_TILE_GAME, car_focus.sel - 1, {0, 0, 0, 0}};
		else
			car_tile = (HomeTile){HOME_TILE_CONTINUE, 0, {0, 0, 0, 0}};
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
		return NULL;
	}
	return NULL;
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

// The List's and the Minimal's row of a tile: Continue (or Pick a game) 0, the pinned game's row, on List a shelf
// game's by its path (as gridFind); -1 when it isn't on the rows.
static int listRowOf(HomeTileKind kind, int ref, const char* path) {
	if (kind == HOME_TILE_CONTINUE)
		return 0;
	int ns = minimalMode() ? 0 : nshelf;
	int n = HomeList_count(ngames, ns);
	for (int i = 1; i < n; i++) {
		HomeListItem it = HomeList_item(i, ngames, ns);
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

// The strip's input from the latest stats (not ready before the first result).
static StripInput stripInput(const HomeStats* st) {
	StripInput in = {0};
	in.fresh = !cont && ngames == 0 && ntools == 0;
	in.ready = st->ready;
	in.signed_in = CFG_getRAEnable() && CFG_getRAAuthenticated();
	in.total = st->total;
	in.unlocks = st->unlocks < 0 ? 0 : st->unlocks;
	if (st->ready && st->ntop > 0) {
		in.top_title = st->top[0].title;
		in.top_seconds = st->top[0].seconds;
	}
	return in;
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

// Home's top bar row is kept for the page: the tab row or a title shows there (Layouts > Top row), or the stats strip
// does (Home > INFO Stats; with nothing else in the row its first line sits there beside the status icons). All hidden,
// Minimal's names and their top fade reach up to the screen's top edge. The settings alone decide it, not whether
// stats are in yet.
static bool topRowKept(void) {
	return CFG_getPageTitle() || CFG_getHomeStats() || MenuTabs_rowShown();
}

// None with Layouts > Home > INFO Stats hidden (homeStats): the page lays out as a fresh install's, without the strip.
static int stripLines(void) {
	if (!CFG_getHomeStats())
		return 0;
	HomeStats st;
	currentStats(&st);
	StripInput in = stripInput(&st);
	return HomeStrip_lineCount(&in);
}

// The strip's ink above and below a baseline (px): its tallest letters ("This", "Most") and its descenders ("played"),
// not the font's ascent and descent, so the spaces the Carousel makes equal around the strip read equal.
static void stripInk(int* up, int* down) {
	*up = *down = 0;
	TTF_Font* f = UIFont_getPx(statsPx(), false);
	if (!f)
		return;
	const char* tall = "ThMdl";
	const char* low = "ypg";
	for (const char* c = tall; *c; c++) {
		int miny, maxy;
		if (TTF_GlyphMetrics(f, (Uint16)*c, NULL, NULL, &miny, &maxy, NULL) == 0 && maxy > *up)
			*up = maxy;
	}
	for (const char* c = low; *c; c++) {
		int miny, maxy;
		if (TTF_GlyphMetrics(f, (Uint16)*c, NULL, NULL, &miny, &maxy, NULL) == 0 && -miny > *down)
			*down = -miny;
	}
	if (*up <= 0) // no metrics: the font's own
		*up = TTF_FontAscent(f);
	if (*down <= 0)
		*down = -TTF_FontDescent(f);
}

// The stats strip in the top bar's row (Layouts > Home > INFO Stats shows or hides it) when the row holds nothing else,
// beside the status icons, its first line centred on the bar (its cap height's middle on the bar's middle). Its first
// baseline in px; 0 with the strip hidden or under the bar.
static int stripBarBase0(void) {
	// the tab row or the lone tab's name has the bar's row: the strip goes under it
	if (!CFG_getHomeStats() || MenuTabs_rowShown() || CFG_getPageTitle())
		return 0;
	return (int)(barPx() / 2.0f + 0.36f * statsPx() + 0.5f);
}

// The Minimal's strip and first row (home_list_layout.c): the strip's lines strip_gap under `bar` (the
// top bar's bottom, or with the strip in the bar's row the height that puts its first baseline there).
static HomeListOpts listOpts(TTF_Font* f) {
	int asc = f ? TTF_FontAscent(f) : 0, gap = NX_DP(8);
	int b0 = stripBarBase0();
	return (HomeListOpts){b0 > 0 ? b0 - gap - asc : barPx(), gap, NX_DP(12), barPx() + NX_DP(12), asc,
						  f ? -TTF_FontDescent(f) : 0, px(36.0f * stripK() * statsTextK())};
}

// The screen's height as Home's layouts take it (Home's units): with no bottom row (bottomRow) its room is the
// page's too, less the empty-row edge (the layouts keep a bar's height and NX_BOTTOM_GAP_DP off the bottom:
// NX_EMPTY_ROW_EDGE_DP in all, as the List body and Home's Grid end).
static float layoutH(void) {
	int bottom = bottomRow() ? 0 : barPx() - NX_DP(NX_EMPTY_ROW_EDGE_DP - NX_BOTTOM_GAP_DP);
	return (screen->h + bottom) / unitPx();
}

// The Carousel's geometry: its centre tile capped at, and its gap the same as, the game lists' Carousel on this screen
// (rowview.c computeGeo: Row_sizes at the UI scale, the selection CAROUSEL_GAME_SEL_K bigger), in Home's units. The row
// snaps to its selection (no slide across a rebuild).
static void carRelayout(int lines) {
	float u = unitPx(), pd = pxPerDp();
	UIDevice dev = UIScale_deviceIndex(UI_DEVICE_NAME);
	int ink_up = 0, ink_down = 0;
	stripInk(&ink_up, &ink_down);
	RowSizes sz = Row_sizes(ROW_CAROUSEL, screen->w / pd, screen->h / pd - 2 * BAR_DP);
	float sel_k = TextPx_for(CAROUSEL_GAME_SEL_K, dev);
	HomeCarOpts o = {stripK(), statsTextK(), ink_up / u, ink_down / u,
					 sz.item_h * (sel_k > 0 ? sel_k : 1.0f) * pd / u, sz.gap * pd / u,
					 barPx() / u, // the top bar's bottom
					 !cont, stripBarBase0() / u};
	HomeCar_compute(screen->w / u, layoutH(), barPx() / u, lines, &o, ngames, &car);
	car_focus = HomeCar_clampFocus(&car, car_focus);
	car_full_w = px(car.tile_w);
	car_full_h = px(car.tile_h);
	car_side_w = (int)(car_full_w * car.side_scale + 0.5f);
	car_side_h = (int)(car_full_h * car.side_scale + 0.5f);
	pos_from = pos_to = (float)car_focus.sel;
	slide_tw.active = false;
	sel_tw.active = false;
	scroll_from = scroll_to = 0;
	scroll_tw.active = false;
}

// The List's rows on the frame's body under the top row (gamelist.c draws them; no strip): the window kept on the
// selection for the rows that now fit.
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

// The geometry for this screen and strip; the focus kept in range, the scroll kept, clamped (no tween across it).
static void relayout(int lines) {
	built_lines = lines;
	card_epoch++;
	HomeBar_compute(screen->w, screen->h, BAR_HEIGHT, pxPerDp(), Home_edgePx(), ntools, &bar);
	if (bar.n == 0)
		bar_focus = false;
	else if (bar_place > bar.n - 1)
		bar_place = bar.n - 1;
	if (minimalMode()) { // the strip; the names under it (built again on the next draw)
		TTF_Font* f = UIFont_getPx(statsPx(), false);
		HomeListOpts o = listOpts(f);
		HomeList_compute(lines, &o, &hl_geom);
		min_area_top = hl_geom.list_top;
		min_sel = HomeList_clampSel(min_sel, ngames, 0);
		pos_from = pos_to = (float)min_sel;
		min_glide.dir = 0;
		slide_tw.active = false;
		scroll_from = scroll_to = 0; // the Grid's scroll stays with it: the Minimal doesn't scroll
		scroll_tw.active = false;
		minFree();
		return;
	}
	if (listMode()) {
		listRelayout();
		return;
	}
	if (carousel()) {
		carRelayout(lines);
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
	if (minimalMode()) // Home_reset puts the selection back on Continue; any other rebuild keeps it on its row
		min_sel = reset ? 0 : HomeList_clampSel(min_sel, ngames, 0);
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
		car_focus.sel = held.kind == HOME_TILE_GAME ? held.ref + 1 : 0;
	}
	relayout(gridMode() || listMode() ? 0 : stripLines());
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

// New shelves on List: the rows again, the focus kept on its item (a shelf game by its path, else its row clamped).
// The shelves only ever append after the pins, so Continue and the pins never move.
static void listDataRelayout(void) {
	held_valid = false; // spent, as the Grid's: a later rebuild doesn't land on it
	Uint32 was = focusIdent();
	HomeListItem it = HomeList_item(hl_dir.selected, ngames, nshelf);
	HomeTileKind kind = it.kind == HOMELIST_GAME	? HOME_TILE_GAME
						: it.kind == HOMELIST_SHELF ? HOME_TILE_SHELF
													: HOME_TILE_CONTINUE;
	char path[MAX_PATH] = "";
	if (it.kind == HOMELIST_SHELF && it.ref < nshelf && shelf_games[it.ref])
		snprintf(path, sizeof(path), "%s", shelf_games[it.ref]->path);
	int old = hl_dir.selected;
	listBuild(false);
	int row = listRowOf(kind, it.ref, path);
	hl_dir.selected = row >= 0 ? row : HomeList_clampSel(old, ngames, nshelf);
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

// The shelves asked for once due, on Grid with a shelf shown or no Continue (Pick a game's "N games ready" counts the
// library from their result; the pick then takes nothing from a hidden shelf), or on List with a shelf shown. Before
// a rebuild (Continue as last built: the result's cached copy is there for the build) and after it (Continue as built
// now).
static void shelvesRequestIfDue(void) {
	int style = CFG_getHomeStyle();
	bool wanted = style == HOME_STYLE_GRID ? anyShelfShown() || !cont : style == HOME_STYLE_LIST && anyShelfShown();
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
	if (stats_wanted && !(CFG_getHomeStyle() == HOME_STYLE_LIST && cont)) {
		stats_wanted = false;
		if (CFG_getHomeStats()) // hidden, neither the strip nor the cards are drawn: nothing to count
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
			relayout(0);
			grid_data_relayout = false;
			if (focusIdent() != was) // the resume state is read again only for another item (a stat or two)
				readyFocus();
		}
		return;
	}
	if (listMode()) { // no strip; new shelves append their rows
		if (HomeShelves_gen() != shelf_gen)
			listDataRelayout();
		return;
	}
	// the stats' first result (or a month with no play) changes the strip's line count, and with it the layout
	int lines = stripLines();
	if (lines != built_lines)
		relayout(lines);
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
	minFree();
	for (int i = 0; i < 2; i++) {
		GFX_freeSurfaceAndTexture(min_tags[i]);
		min_tags[i] = NULL;
	}
	MinOpen_free(&min_open);
	MinFade_free(&min_fade[0]);
	MinFade_free(&min_fade[1]);
	GFX_freeSurfaceAndTexture(min_bar);
	min_bar = NULL;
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
	GFX_freeSurfaceAndTexture(strip_surf);
	strip_surf = NULL;
	strip_key = 0;
	gridSurfacesFree();
	pickArtFree();
	cardCacheClear();
	stretchFree();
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

///////////////////////////////////////
// Tiles (each composed at 0,0 into its cached surface)

typedef enum { CARD_CONTINUE, // the Grid's Continue, Pick a game (also the Carousel's), pins, shelf games and cards
			   CARD_PICK,
			   CARD_GAME,
			   CARD_SHELF,
			   CARD_MONTH,
			   CARD_MOST,
			   CARD_CAR_CONTINUE, // the Carousel's Continue and pinned games (composeCar)
			   CARD_CAR_GAME } CardKind;

#define GRID_RADIUS_DP 8.0f		  // the Grid's cards and games
#define GRID_WIDE_RADIUS_DP 12.0f // the Grid's Continue (or Pick a game in its place): rounder than the tiles beside it
#define GRID_EDGE_DP 1.0f

// The Grid's cards (Pick a game too while the Grid is shown) take the Grid's corners and edge, in dp; the Carousel's
// keep Home's.
static bool gridCard(CardKind kind) {
	return kind != CARD_CAR_CONTINUE && kind != CARD_CAR_GAME && (kind != CARD_PICK || gridMode());
}

static int cardRadius(CardKind kind) {
	if (!gridCard(kind))
		return radiusPx();
	float dp = kind == CARD_CONTINUE || kind == CARD_PICK ? GRID_WIDE_RADIUS_DP : GRID_RADIUS_DP;
	return (int)(dp * pxPerDp() + 0.5f);
}

static void tileBorder(SDL_Surface* s, int w, int h, CardKind kind) {
	int t = gridCard(kind) ? (int)(GRID_EDGE_DP * pxPerDp() + 0.5f) : px(HOME_EDGE_W);
	strokeRounded(s, 0, 0, w, h, cardRadius(kind), t > 0 ? t : 1, C_WHITE, BORDER_ALPHA);
}

// A plain (unselected) card's picture, already on s: grey at 25%, as over black, so the lit card stands out.
static void drainCard(SDL_Surface* s, int w, int h) {
	HomeArt_drain(s->pixels, w, h, s->pitch / 4, HOMEART_DRAIN_LEVEL);
}

// A card's text alpha: the lit look's own a, else the plain look's dimmed ink (white at 38%, so it reads under the lit
// card; the lines under a name at 70% of that, DRAIN_SUB_OF_NAME) and badge (30%, DRAIN_BADGE_ALPHA).
#define DIM_NAME_A 97
// A card's name: the Main color (Color 1) on the selected card, white (dimmed by its alpha) on the others.
static SDL_Color nameColour(bool lit) {
	return lit ? cardBg(true) : C_WHITE;
}
#define DIM_SUB_A 68
#define DIM_BADGE_K 0.3f

// The eased black gradient over the bottom 80%: 0.92 · (1 − t³)³, t = 0 at the bottom edge.
static void captionFade(SDL_Surface* s, int w, int h) {
	int fh = (int)(h * 0.8f + 0.5f);
	SDL_Surface* fade = UI_easedFadeSurface(w, fh, 0.92f, 3.0f, false);
	if (fade) // cached: blit right away
		UI_blitFade(fade, NULL, s, 0, h - fh);
}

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

// The "Continue" badge: a black pill at 62% top-left, the word in white (TEXT_HOME_CONT_BADGE), so the card reads apart
// from the pinned games. Its corner sits three quarters of the caption's inset in; padding 0.26 / 0.74 of the text's
// height (3 and 9 dp round 12 sp text). k: the card's size over its full size (a Carousel neighbour's 0.62).
// Returns the pill's bottom (0: none drawn).
static int drawContinueBadge(SDL_Surface* s, int inset, float k, bool lit) {
	int badge_px = (int)(TextPx_for(TEXT_HOME_CONT_BADGE, UIScale_deviceIndex(UI_DEVICE_NAME)) * k + 0.5f);
	TTF_Font* f = badge_px > 0 ? UIFont_getPx(badge_px, false) : NULL;
	if (!f)
		return 0;
	const char* word = "Continue";
	int th = TTF_FontHeight(f), pad_y = (int)(th * 0.26f + 0.5f), pad_x = (int)(th * 0.74f + 0.5f);
	int bw = textW(f, word) + 2 * pad_x, bh = th + 2 * pad_y, at = (int)(inset * 0.75f + 0.5f);
	float dim = lit ? 1.0f : DIM_BADGE_K;
	fillRounded(s, at, at, bw, bh, bh / 2, C_BLACK, (int)(158 * dim + 0.5f));
	drawText(s, f, word, C_WHITE, at + pad_x, at + pad_y, (int)(255 * dim + 0.5f));
	return at + bh;
}

// The accent as 0xRRGGBB (the theme's alpha dropped).
static Uint32 accentRgb(void) {
	SDL_Color a = UI_accent();
	return (Uint32)a.r << 16 | (Uint32)a.g << 8 | a.b;
}

// Pick a game's background: an abstract picture (placeholder_art.c) in the accent's hue, made once per size and accent
// and kept (the card itself is cached too, so this runs on a size or accent change only). Two sizes kept: the
// Carousel's card is composed at a neighbour's and at the centre's.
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

// A line of card text at sp, its top at y, cut with "..." to max_w.
static void cardText(SDL_Surface* s, float sp, const char* text, SDL_Color c, int x, int y, int max_w) {
	TTF_Font* f = UIFont_get(sp, false);
	if (!f || !text || !text[0])
		return;
	char line[LINE_MAX];
	ellipsize(f, text, line, max_w);
	drawText(s, f, line, c, x, y, 255);
}

static int spHeight(float sp) {
	TTF_Font* f = UIFont_get(sp, false);
	return f ? TTF_FontHeight(f) : 0;
}

// This month: its title, the month's days 7 a row from the 1st (across under the title on a square card, its bottom
// fading under the text; on a landscape card on the right, centred top to bottom), the month's time and the
// achievements bottom-left. Selected (lit), the played days and today in the accent. Never greyed.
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
		bottom -= spHeight(11);
		cardText(s, 11, ach, C_GREY, x, bottom, room);
	}
	cardText(s, value_sp, value, played || !st.ready ? C_WHITE : C_GREY, x, bottom - spHeight(value_sp), room);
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
		HomeArt_tile(most_entry->path, gridArtKind(), w, h - art_top, &pic);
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
		bottom -= spHeight(11);
		cardText(s, 11, when, C_GREY, pad, bottom, room);
	}
	float name_sp = small ? 14 : 16;
	int lh = NX_SP(small ? 17 : 19);
	TTF_Font* f = UIFont_get(name_sp, false);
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
// The Carousel's cards (Continue and the pinned games; Pick a game is Grid's)

// The picture at the centre tile's size whatever size the card is (a neighbour's is stretched down from it), so each
// game is decoded once.
static HomeArtState carArt(bool is_cont, Entry* e, SDL_Surface** pic) {
	if (is_cont)
		return HomeArt_continue(cont->path, cont_preview[0] ? cont_preview : NULL, car_full_w, car_full_h, 0, pic);
	return HomeArt_pin(e->path, car_full_w, car_full_h, 0, pic);
}

// The game's info segments in order (time, "n of m", "Next: …"; the game-list Carousel caption's, rowview.c
// gameSegments); *row0: those on the first info line (all but Next). 0 without data yet (GameInfo is async: the
// card's stamp carries the text, so the card recomposes when it arrives), and with both of Layouts > Home > INFO
// hidden; each part follows its own toggle.
static int carInfo(const char* path, InfoSeg segs[3], int* row0) {
	GameInfo info;
	*row0 = 0;
	if (!infoFor(path, &info) || !(info.has_time || info.has_ra))
		return 0;
	int n = GameInfo_segments(time(NULL), info.has_time ? info.last_played : 0, info.has_time ? info.seconds : -1,
							  info.has_ra ? info.unlocked : 0, info.has_ra ? info.total : 0,
							  info.has_ra ? info.next : NULL, true, segs);
	for (int i = 0; i < n; i++)
		if (segs[i].kind != INFO_SEG_NEXT)
			(*row0)++;
	return n;
}

// The selected card's caption, bottom-left as the Continue card's (its inset and baselines at the Continue card's sizes):
// the name on one line ("..."), then the time with the achievements (the trophy, InfoBand's segments), then Next on a
// line of its own while the name still clears `top` (the badge). No info yet: the name alone where the time would sit.
static void drawCarCaption(SDL_Surface* s, int w, int h, Entry* e, int top) {
	int side = px(CONT_INSET);
	UIDevice dev = UIScale_deviceIndex(UI_DEVICE_NAME);
	int name_px = (int)TextPx_for(TEXT_HOME_CONT_TITLE, dev), info_px = (int)TextPx_for(TEXT_HOME_CONT_INFO, dev);
	float sub_up, title_up;
	HomeLayout_captionBaselines(px(CONT_SUB_UP), px(CONT_TITLE_UP), px(CONT_SUB_PX), info_px, &sub_up, &title_up);
	InfoSeg segs[3];
	int n0 = 0;
	int n = carInfo(e->path, segs, &n0);
	// heights first (a font is only good until the next UIFont_get)
	TTF_Font* f = UIFont_getPx(info_px, false);
	int info_h = f ? TTF_FontHeight(f) : 0, info_asc = f ? TTF_FontAscent(f) : 0;
	f = UIFont_getPx(name_px, false);
	int name_asc = f ? TTF_FontAscent(f) : 0;
	int bottom = h - (int)(sub_up + 0.5f), name_gap = (int)(title_up - sub_up + 0.5f);
	bool next = n > n0 && n0 > 0 && bottom - info_h - name_gap - name_asc >= top;
	int row0_base = next ? bottom - info_h : bottom;
	int name_base = n0 > 0 || n > 0 ? row0_base - name_gap : bottom;
	f = UIFont_getPx(info_px, false);
	if (f && n0 > 0)
		InfoBand_drawSegments(s, segs, n0, side, false, row0_base - info_asc, w - 2 * side, f);
	else if (f && n > 0) // Next alone (no time): on the first info line
		InfoBand_drawSegments(s, segs, n, side, false, row0_base - info_asc, w - 2 * side, f);
	if (f && next)
		InfoBand_drawSegments(s, segs + n0, n - n0, side, false, bottom - info_asc, w - 2 * side, f);
	f = UIFont_getPx(name_px, false);
	if (f) {
		char name[LINE_MAX];
		ellipsize(f, View_displayName(e), name, w - 2 * side);
		drawTextBaseline(s, f, name, nameColour(true), side, name_base, 255); // drawn on the lit look only
	}
}

// Continue or a pinned game in the row, at the centre's size or a neighbour's (k of it): the picture full-bleed; lit
// (the selection), the caption fade and the caption over it; plain, nothing over the picture (no picture: the name
// centred). Continue wears its badge in both looks.
static void composeCar(SDL_Surface* s, int w, int h, bool lit, bool is_cont, int g) {
	Entry* e = is_cont ? cont : games[g];
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	SDL_Surface* pic = NULL;
	HomeArtState st = carArt(is_cont, e, &pic);
	if (pic) {
		if (pic->w == w && pic->h == h)
			SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){0, 0});
		else
			SDL_BlitScaled(pic, NULL, s, &(SDL_Rect){0, 0, w, h});
		if (!lit)
			drainCard(s, w, h);
	}
	float k = car_full_w > 0 ? (float)w / car_full_w : 1.0f;
	int inset = (int)(px(CONT_INSET) * k + 0.5f);
	if (lit)
		captionFade(s, w, h);
	int badge_bottom = is_cont ? drawContinueBadge(s, inset, k, lit) : 0;
	if (lit) {
		drawCarCaption(s, w, h, e, badge_bottom > 0 ? badge_bottom + inset / 2 : inset);
	} else if (st == HOMEART_NONE) { // a title card: the name centred, up to 3 lines, at the card's scale
		int name_px = (int)(TextPx_for(TEXT_HOME_CONT_TITLE, UIScale_deviceIndex(UI_DEVICE_NAME)) * k + 0.5f);
		TTF_Font* f = name_px > 0 ? UIFont_getPx(name_px, false) : NULL;
		if (f) {
			char lines[3][LINE_MAX];
			int nl = wrapLines(f, View_displayName(e), w - 2 * inset, 3, lines);
			drawCentredLines(s, f, lines, nl, (int)(TTF_FontHeight(f) * 1.1f + 0.5f), C_WHITE, DIM_NAME_A, w,
							 badge_bottom, h - badge_bottom);
		}
	}
}

///////////////////////////////////////
// The stats strip

static SDL_Color runColour(StripTone t) {
	return t == STRIP_WHITE ? C_WHITE : t == STRIP_DOT ? C_DOT
													   : C_GREY;
}

// One line's runs from x on baseline y; the run that gives way is cut with "..." so the line ends by right. centre: the
// line centred between x and right instead (the Carousel's).
static void drawStripLine(SDL_Surface* s, TTF_Font* f, StripLine* l, int x, int right, int baseline, bool centre) {
	float em = (float)statsPx();
	int fixed = 0, give = -1;
	for (int i = 0; i < l->n; i++) {
		StripRun* r = &l->runs[i];
		fixed += (int)(em * (r->pad_l + r->pad_r) + 0.5f);
		if (r->gives_way)
			give = i;
		else
			fixed += textW(f, r->text);
	}
	if (give >= 0) {
		char cut[LINE_MAX];
		ellipsize(f, l->runs[give].text, cut, right - x - fixed);
		snprintf(l->runs[give].text, sizeof(l->runs[give].text), "%s", cut);
	}
	if (centre) {
		int total = fixed + (give >= 0 ? textW(f, l->runs[give].text) : 0);
		x += (right - x - total) / 2;
	}
	for (int i = 0; i < l->n; i++) {
		StripRun* r = &l->runs[i];
		x += (int)(em * r->pad_l + 0.5f);
		drawTextBaseline(s, f, r->text, runColour(r->tone), x, baseline, 255);
		x += textW(f, r->text) + (int)(em * r->pad_r + 0.5f);
	}
}

// The strip under the tab row (not selectable), rendered whole into its own surface when its text changes. The
// Carousel's: its own baselines (lower), each line centred. Minimal's: its own baselines, left-aligned at the names'
// gutter. (The Grid's cards and the List's rows say it: no strip.)
static void drawStrip(SDL_Surface* dst, const HomeStats* st) {
	int mode = minimalMode() ? 2 : 1;
	bool centre = mode == 1 && stripBarBase0() == 0; // the Carousel's under the bar; in the bar's row, left-aligned
	int lines, base[2], x, right;
	if (mode == 2) {
		lines = hl_geom.strip_lines;
		base[0] = hl_geom.strip_base[0];
		base[1] = hl_geom.strip_base[1];
		x = NX_DP(NX_MENU_GUTTER_DP); // Minimal's names
		right = dst->w - x;
	} else { // the Carousel's own geometry (centred under the bar, left-aligned in it)
		lines = car.strip_lines;
		base[0] = px(car.strip_base[0]);
		base[1] = px(car.strip_base[1]);
		x = px(car.strip_left);
		right = px(car.strip_right);
	}
	if (lines <= 0)
		return;
	bool in_bar = stripBarBase0() > 0;
	if (in_bar) { // beside the status icons: clear of them
		int cut = dst->w - UI_statusWidth() - NX_DP(16);
		if (right > cut)
			right = cut;
	}
	StripInput in = stripInput(st);
	StripLine l1, l2;
	HomeStrip_build(&in, &l1, &l2);
	TTF_Font* f = UIFont_getPx(statsPx(), false);
	if (!f)
		return;
	Uint32 key = 2166136261u;
	key = View_fnv(key, &dst->w, sizeof(dst->w));
	key = View_fnv(key, &lines, sizeof(lines));
	key = View_fnv(key, &mode, sizeof(mode));
	// where it sits: the Carousel's baselines move with its row (HomeCar_compute), and the surface's top with them
	key = View_fnv(key, base, sizeof(base));
	key = View_fnv(key, &x, sizeof(x));
	key = View_fnv(key, &right, sizeof(right));
	float scale = homeScale();
	key = View_fnv(key, &scale, sizeof(scale));
	for (int i = 0; i < l1.n; i++)
		key = View_fnvStr(key, l1.runs[i].text);
	for (int i = 0; i < l2.n; i++)
		key = View_fnvStr(key, l2.runs[i].text);
	int top = base[0] - TTF_FontAscent(f);
	int last = lines == 2 ? 1 : 0;
	int h = base[last] - TTF_FontDescent(f) - top + 1;
	if (!strip_surf || strip_key != key || strip_surf->w != dst->w || strip_surf->h != h) {
		if (strip_surf && (strip_surf->w != dst->w || strip_surf->h != h)) {
			GFX_freeSurfaceAndTexture(strip_surf);
			strip_surf = NULL;
		}
		if (!strip_surf)
			strip_surf = SDL_CreateRGBSurfaceWithFormat(0, dst->w, h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!strip_surf)
			return;
		SDL_FillRect(strip_surf, NULL, 0);
		drawStripLine(strip_surf, f, &l1, x, right, base[0] - top, centre);
		if (l2.n > 0)
			drawStripLine(strip_surf, f, &l2, x, right, base[1] - top, centre);
		SDL_SetSurfaceBlendMode(strip_surf, SDL_BLENDMODE_BLEND);
		strip_key = key;
		strip_top = top;
	}
	SDL_Rect clip;
	SDL_GetClipRect(dst, &clip);
	if (in_bar) // in the top bar's row, outside the page's clip
		SDL_SetClipRect(dst, NULL);
	SDL_BlitSurface(strip_surf, NULL, dst, &(SDL_Rect){0, strip_top});
	SDL_SetClipRect(dst, &clip);
}

///////////////////////////////////////
// Render

// How lit the Carousel's centre card is (0..1): it fades in with a new selection (its selection is its place in the
// row, so the bar's focus leaves it lit).
static float carRowLit(void) {
	return tweenProgress(&sel_tw, SEL_MS);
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

// Every tile in two looks (a crossfade's). The Carousel: the row's items within reach (Row_visibleRange: up to 4 each
// side) in three (the centre's two, a neighbour's).
static int cardCacheLimit(void) {
	int reach = car.nitems < 9 ? car.nitems : 9;
	int n = carousel() ? 3 * reach + 2 : 2 * grid.n + 2;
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
	// the accent, where a look draws in it: This month's lit days, the Carousel's lit caption (Pick a game's picture
	// stamps its own); the Grid's game levels never use it
	if (look && (kind == CARD_MONTH || kind == CARD_CAR_CONTINUE || kind == CARD_CAR_GAME)) {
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
		int v[5] = {st.ready, st.today, st.total, st.unlocks, CFG_getRAEnable() && CFG_getRAAuthenticated()};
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
			HomeArtTile art = gridArtKind();
			HomeArtState as = HomeArt_tile(most_entry->path, art, w, h - art_top, &pic);
			hs = artStamp(hs, as, pic, HomeArt_lastGen());
			hs = View_fnv(hs, &art, sizeof(art));
		}
		break;
	}
	case CARD_CAR_CONTINUE:
	case CARD_CAR_GAME: {
		bool is_cont = kind == CARD_CAR_CONTINUE;
		Entry* e = is_cont ? cont : games[ref];
		HomeArtState as = carArt(is_cont, e, &pic);
		hs = artStamp(hs, as, pic, HomeArt_lastGen());		// right after the lookup it describes
		hs = View_fnv(hs, &car_full_w, sizeof(car_full_w)); // the picture's size (a neighbour's is stretched from it)
		hs = View_fnv(hs, &car_full_h, sizeof(car_full_h));
		hs = fnvStr(hs, e->path);
		if (is_cont)
			hs = fnvStr(hs, cont_preview);
		hs = fnvStr(hs, View_displayName(e));
		if (look) {
			InfoSeg segs[3];
			int n0;
			int n = carInfo(e->path, segs, &n0);
			for (int i = 0; i < n; i++) {
				hs = View_fnv(hs, &segs[i].kind, sizeof(segs[i].kind));
				hs = fnvStr(hs, segs[i].text);
			}
		}
		break;
	}
	}
	return hs;
}

static void composeCardKind(SDL_Surface* s, CardKind kind, int w, int h, int look, int ref) {
	PLAT_freeSurfaceTexture(s); // a Carousel card's sprite texture holds the old look: made again on its next use
	SDL_SetClipRect(s, &(SDL_Rect){0, 0, w, h});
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
	case CARD_CAR_CONTINUE:
	case CARD_CAR_GAME:
		composeCar(s, w, h, look != 0, kind == CARD_CAR_CONTINUE, ref);
		break;
	}
	tileBorder(s, w, h, kind);
	maskCorners(s, w, h, cardRadius(kind));
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
}

// The game a card shows, hashed (0 for Pick a game).
static Uint32 cardIdent(CardKind kind, int ref) {
	const char* path = NULL;
	if (kind == CARD_CONTINUE || kind == CARD_CAR_CONTINUE)
		path = cont ? cont->path : NULL;
	else if (kind == CARD_GAME || kind == CARD_CAR_GAME)
		path = games[ref]->path;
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
	if (kind == CARD_PICK || kind == CARD_MONTH || kind == CARD_MOST)
		ref = -1;
	if (kind == CARD_CAR_CONTINUE)
		ref = 0;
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

// The name line's text, from the focused item (or the bar's tool, or "+N"): the name, the reason and, for a game, its
// console.
static void nameLineText(char* name, size_t nsize, char* reason, size_t rsize, char* console, size_t csize) {
	name[0] = reason[0] = console[0] = '\0';
	HomeNameIn in = {0};
	in.time_shown = CFG_getInfoTime(INFO_PAGE_HOME);
	const char* path = NULL;
	if (bar_focus) {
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
	if (!t)
		return;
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
	case HOME_TILE_TOOL:
		return;
	}
	HomeName_reason(&in, time(NULL), reason, rsize);
	if (path)
		HomeName_console(path, ROMS_PATH, console, csize);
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

// Two scratch surfaces over buffers kept between frames: a card stretched (nearest, its alpha copied) to a size between
// the centre's and a neighbour's while it slides (rowview.c's approach: nothing is composed at a tweened size).
static Uint32* stretch_buf[2] = {NULL, NULL};
static size_t stretch_cap[2] = {0, 0};
static SDL_Surface* stretch_view[2] = {NULL, NULL};

static void stretchFree(void) {
	for (int i = 0; i < 2; i++) {
		if (stretch_view[i])
			SDL_FreeSurface(stretch_view[i]);
		free(stretch_buf[i]);
		stretch_view[i] = NULL;
		stretch_buf[i] = NULL;
		stretch_cap[i] = 0;
	}
}

static SDL_Surface* stretched(int which, SDL_Surface* src, int w, int h) {
	if (!src || w <= 0 || h <= 0)
		return NULL;
	size_t need = (size_t)w * h;
	if (need > stretch_cap[which]) {
		Uint32* b = realloc(stretch_buf[which], need * 4);
		if (!b)
			return NULL;
		stretch_buf[which] = b;
		stretch_cap[which] = need;
	}
	if (stretch_view[which])
		SDL_FreeSurface(stretch_view[which]);
	stretch_view[which] =
		SDL_CreateRGBSurfaceWithFormatFrom(stretch_buf[which], w, h, 32, w * 4, SDL_PIXELFORMAT_ARGB8888);
	SDL_Surface* v = stretch_view[which];
	if (!v)
		return NULL;
	SDL_BlendMode bm;
	SDL_GetSurfaceBlendMode(src, &bm);
	SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE); // a plain copy: SDL's fast stretch
	SDL_BlitScaled(src, NULL, v, NULL);
	SDL_SetSurfaceBlendMode(src, bm);
	SDL_SetSurfaceBlendMode(v, SDL_BLENDMODE_BLEND);
	return v;
}

// GPU sprite mode (Home_render: the Carousel, not under a context menu): the row's cards and their rings go to the GPU
// as sprites instead of being stretched and blended into the screen (10-15 ms a frame on the Brick while the row
// slid), as the game lists' Carousel (rowview.c). The body under them stays clear; the strip stays software (it
// doesn't move with the row).
static bool car_sprites = false;
// a look of a card within reach still had no texture after this frame's one (carWarm): keep redrawing (Home_animating)
static bool car_warming = false;

// A sprite's alpha: a, clamped to 0..255
static Uint8 carSpriteAlpha(int a) {
	return (Uint8)(a <= 0 ? 0 : a > 255 ? 255
										: a);
}

// card's texture into r at alpha a, darkened by dim (a colour mod: its clear corners stay clear)
static void cardSprite(SDL_Surface* dst, SDL_Surface* card, SDL_Rect r, int a, Uint8 dim) {
	Uint8 sa = carSpriteAlpha(a);
	SDL_Texture* t = sa && card ? PLAT_textureForSurface(card) : NULL;
	if (t)
		PLAT_spriteAddShaded(t, NULL, &r, sa, (Uint8)(255 - dim), &dst->clip_rect);
}

// Row item i with the row at pos: 1:1 from its cached card at a rest size (the centre's, lit; a neighbour's, plain),
// else both looks with the lit one crossfading in (1 − d, as the game lists' Carousel; stretched from the centre's
// while the item changes size); the darkening (Row_item's) over it. row_lit: how lit the centre is (carRowLit).
static void drawCarItem(SDL_Surface* dst, int i, float pos, float row_lit) {
	HomeCarItem it = HomeCar_item(&car, i, pos);
	if (!it.visible || it.darken >= 1.0f)
		return;
	float d = fabsf(i - pos), lit = (1.0f - (d < 1.0f ? d : 1.0f)) * row_lit;
	CardKind kind = i > 0 ? CARD_CAR_GAME : cont ? CARD_CAR_CONTINUE
												 : CARD_PICK;
	int ref = i > 0 ? i - 1 : 0;
	bool rest = lit < 0.004f || lit > 0.996f; // one look at a rest size
	bool full = fabsf(it.scale - 1.0f) < 0.004f, side = fabsf(it.scale - car.side_scale) < 0.004f;
	int w = full ? car_full_w : side ? car_side_w
									 : (int)(car_full_w * it.scale + 0.5f);
	int h = full ? car_full_h : side ? car_side_h
									 : (int)(car_full_h * it.scale + 0.5f);
	// the row's centre from its top in whole px: the centre card's top lands on px(row_y), as Grid's tiles on theirs
	int cx = px(it.r.x + it.r.w / 2), cy = px(car.row_y) + car_full_h / 2;
	SDL_Rect r = {cx - w / 2, cy - h / 2, w, h};
	if (r.x + r.w <= 0 || r.x >= dst->w)
		return;
	Uint8 dim = (Uint8)(it.darken * 255.0f + 0.5f);
	if (car_sprites) { // the same looks as sprites, the GPU scaling the centre's while the item changes size
		if ((full || side) && rest) {
			cardSprite(dst, cachedCard(kind, ref, w, h, full && lit > 0.5f), r, 255, dim);
			return;
		}
		SDL_Surface* lit_s = lit > 0.004f ? cachedCard(kind, ref, car_full_w, car_full_h, true) : NULL;
		SDL_Surface* plain = !lit_s || lit < 0.996f ? cachedCard(kind, ref, car_full_w, car_full_h, false) : NULL;
		cardSprite(dst, plain, r, 255, dim);
		cardSprite(dst, lit_s, r, plain ? (int)(lit * 255 + 0.5f) : 255, dim);
		return;
	}
	if ((full || side) && rest) {
		blitCardOver(dst, cachedCard(kind, ref, w, h, full && lit > 0.5f), NULL, r, 255, dim, cardRadius(kind));
		return;
	}
	SDL_Surface* lit_s = lit > 0.004f ? cachedCard(kind, ref, car_full_w, car_full_h, true) : NULL;
	SDL_Surface* plain = !lit_s || lit < 0.996f ? cachedCard(kind, ref, car_full_w, car_full_h, false) : NULL;
	if (!full) { // changing size: stretched from the centre's
		lit_s = lit_s ? stretched(0, lit_s, w, h) : NULL;
		plain = plain ? stretched(1, plain, w, h) : NULL;
	}
	if (lit_s && plain)
		blitCardOver(dst, lit_s, plain, r, (int)(lit * 255 + 0.5f), dim, cardRadius(kind));
	else
		blitCardOver(dst, lit_s ? lit_s : plain, NULL, r, 255, dim, cardRadius(kind));
}

// Sprite mode, the row at rest: the textures of the looks a slide shows next (each item within reach at a neighbour's
// size, the centre's size plain and lit), one a frame, so a slide finds them made instead of making them
// (~3 ms each on the Brick) in its frames.
// The looks whose texture couldn't be made this time the row came to rest: skipped (they get theirs when drawn), so a
// texture that keeps failing doesn't keep the row redrawing; forgotten once the row moves again (drawCarousel).
#define WARM_FAILED_MAX 8
static SDL_Surface* warm_failed[WARM_FAILED_MAX];
static int warm_nfailed = 0;

static bool warmFailed(SDL_Surface* s) {
	for (int i = 0; i < warm_nfailed; i++)
		if (warm_failed[i] == s)
			return true;
	return false;
}

// s's texture made, true when one was (or there's none to make); a failure is remembered (warmFailed).
static bool warmOne(SDL_Surface* s) {
	if (!s || s->userdata || warmFailed(s))
		return false;
	if (!PLAT_textureForSurface(s) && warm_nfailed < WARM_FAILED_MAX)
		warm_failed[warm_nfailed++] = s;
	return true;
}

static void carWarm(int first, int last) {
	if (warm_nfailed >= WARM_FAILED_MAX)
		return; // the GPU keeps refusing: draw on use
	for (int i = first; i <= last; i++) {
		CardKind kind = i > 0 ? CARD_CAR_GAME : cont ? CARD_CAR_CONTINUE
													 : CARD_PICK;
		int ref = i > 0 ? i - 1 : 0;
		SDL_Surface* looks[3] = {cachedCard(kind, ref, car_side_w, car_side_h, false),
								 cachedCard(kind, ref, car_full_w, car_full_h, false),
								 cachedCard(kind, ref, car_full_w, car_full_h, true)};
		for (int k = 0; k < 3; k++)
			if (warmOne(looks[k])) {
				car_warming = true; // maybe more: the next frame looks again
				return;
			}
	}
}

// The row, farthest items first (a sliding item is never under a neighbour).
static void drawCarousel(SDL_Surface* dst) {
	float pos = currentPos();
	int first, last;
	Row_visibleRange(car.nitems, pos, &first, &last);
	int order[9], n = 0;
	for (int i = first; i <= last && n < 9; i++)
		order[n++] = i;
	for (int a = 1; a < n; a++) // insertion sort by distance, farthest first
		for (int b = a; b > 0 && fabsf(order[b] - pos) > fabsf(order[b - 1] - pos); b--) {
			int t = order[b];
			order[b] = order[b - 1];
			order[b - 1] = t;
		}
	float row_lit = carRowLit();
	for (int k = 0; k < n; k++)
		drawCarItem(dst, order[k], pos, row_lit);
	if (car_sprites && !slide_tw.active && !sel_tw.active)
		carWarm(first, last);
	else
		warm_nfailed = 0; // moving: a look that failed may get its texture now
}

// "+N" on the bar: A opens the Tools tab, or with it hidden the Tools list pushed over Home (as THIS PAGE's Tools).
static bool moreOpens(void) {
	return MenuTabs_isVisible(MENU_TAB_TOOLS) || MenuTabs_pushable(MENU_TAB_TOOLS);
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

// The bottom row with tools into s (its top at `top`, the screen's y moved by dy there): the hint bar's scrim (none:
// the Grid lays its own ground under the row), the tools from the left margin and, with pairs, the hints ending at
// the right margin: at most two, in the room the bar leaves them.
static void drawToolsRow(SDL_Surface* s, int top, int dy, char** pairs, bool scrim_on) {
	static SDL_Surface* scrim = NULL;
	SDL_Surface* sc = scrim_on ? UI_getScrimAlpha(&scrim, s->w, barPx(), UI_MENU_BAR_ALPHA) : NULL; // the hint bar's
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
	// game: the Consoles tab, else the Games tab; each when there is one. The Most played card while the stats are
	// pending: nothing yet
	if (!e) {
		bool opens = bar_focus							  ? moreOpens()
					 : opensTracker(t)					  ? gameTracker() != NULL
					 : t && t->kind == HOME_TILE_CONTINUE ? pickGameTab() != MENU_TAB_COUNT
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
	if (grid_row && bar_h > 0 && bar_h <= dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, dst->h - bar_h, dst->w, bar_h}, UI_MENU_BAR_ALPHA);
	if (PWR_getShowSetting() || bar_h <= 0 || bar_h > dst->h) {
		if (tools_row)
			drawToolsRow(dst, dst->h - bar_h, 0, shown, !grid_row);
		else
			UI_renderButtonHintBarEx(dst, pairs, grid_row ? 0 : UI_MENU_BAR_ALPHA);
		return;
	}
	char key[sizeof(hint_key)];
	int n = snprintf(key, sizeof(key), "%dx%d@%g%s", dst->w, bar_h, FIXED_SCALE, grid_row ? "|g" : "");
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
				drawToolsRow(dst, dst->h - bar_h, 0, shown, !grid_row);
			else
				UI_renderButtonHintBarEx(dst, pairs, grid_row ? 0 : UI_MENU_BAR_ALPHA);
			return;
		}
		SDL_FillRect(hint_bar, NULL, 0);
		if (tools_row) // the surface is the row: the screen's y moved up by the row's top
			drawToolsRow(hint_bar, 0, -(dst->h - bar_h), shown, !grid_row);
		else // its bar is the whole surface (bottom-aligned, bar_h tall)
			UI_renderButtonHintBarEx(hint_bar, pairs, grid_row ? 0 : UI_MENU_BAR_ALPHA);
		snprintf(hint_key, sizeof(hint_key), "%s", key);
	}
	if (grid_row) {
		overPremul(hint_bar, dst, 0, dst->h - bar_h);
		return;
	}
	SDL_SetSurfaceBlendMode(hint_bar, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(hint_bar, NULL, dst, &(SDL_Rect){0, dst->h - bar_h});
}
///////////////////////////////////////
// The Minimal

// The Continue tag's pill (filled, unlike the List's outlined reason tags), made once (kind 1; 0 is no tag).
static SDL_Surface* minTag(int kind) {
	if (kind != 1)
		return NULL;
	if (min_tags[kind])
		return min_tags[kind];
	// a step over the Continue badge's size (TEXT_HOME_CONT_BADGE), beside the Minimal's big names
	int tag_px = (int)(TextPx_for(TEXT_HOME_CONT_BADGE, UIScale_deviceIndex(UI_DEVICE_NAME)) * MIN_TAG_K + 0.5f);
	TTF_Font* f = tag_px > 0 ? UIFont_getPx(tag_px, false) : NULL;
	if (!f)
		return NULL;
	const char* word = "Continue";
	// solid in the accent with its ink, as a lit card (cardBg / cardInk)
	SDL_Color fill = cardBg(true), ink = cardInk(true);
	HomeListTag t = HomeList_tag(TTF_FontHeight(f), textW(f, word));
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, t.w, t.h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	float r = t.h / 2.0f;
	Uint32 rgb = (Uint32)fill.r << 16 | (Uint32)fill.g << 8 | fill.b;
	for (int y = 0; y < t.h; y++) {
		Uint32* row = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		for (int x = 0; x < t.w; x++) {
			float cx = x + 0.5f < r ? r : x + 0.5f > t.w - r ? t.w - r
															 : x + 0.5f;
			float dx = x + 0.5f - cx, dy = y + 0.5f - r;
			float cov = clamp01(r - sqrtf(dx * dx + dy * dy) + 0.5f);
			row[x] = (Uint32)(cov * 255.0f + 0.5f) << 24 | rgb;
		}
	}
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	drawText(s, f, word, ink, t.pad_x, t.pad_y, 255);
	min_tags[kind] = s;
	return s;
}

static void minFree(void) {
	for (int i = 0; i < min_n; i++) {
		GFX_freeSurfaceAndTexture(min_rows[i].solid);
		GFX_freeSurfaceAndTexture(min_rows[i].outline);
		min_rows[i] = (MinRow){0};
	}
	min_n = 0;
}

// Row i's name and tag kind (1: Continue's game, else 0): Continue's game (Pick a game with none), or a pinned game.
static const char* minLabel(int i, int* tag) {
	HomeListItem it = HomeList_item(i, ngames, 0);
	*tag = 0;
	if (it.kind == HOMELIST_GAME)
		return games[it.ref] ? View_displayName(games[it.ref]) : "";
	if (!cont)
		return "Pick a game";
	*tag = 1;
	return View_displayName(cont);
}

// Every row's surfaces and place: wrapped at the gutters onto up to MIN_MAX_LINES lines, the tag after the last word
// (on the last line when it fits there, else on the next line with the name's last word, else on a line of its own,
// else that line cut to make room).
static void minBuild(SDL_Surface* dst) {
	if (min_n > 0 || !MinDraw_metrics(&min_m))
		return;
	TTF_Font* f = min_m.font;
	int gutter = NX_DP(NX_MENU_GUTTER_DP), max_w = dst->w - 2 * gutter;
	int space = textW(f, "a a") - textW(f, "aa");
	SDL_Color acc = opaque(UI_accent());
	int n = HomeList_count(ngames, 0);
	if (n > MIN_ROWS)
		n = MIN_ROWS;
	for (int i = 0; i < n; i++) {
		MinRow* r = &min_rows[i];
		const char* label = minLabel(i, &r->tag);
		char lines[MIN_MAX_LINES + 1][LINE_MAX];
		int c = wrapLines(f, label, max_w, MIN_MAX_LINES, lines);
		if (c < 1) {
			lines[0][0] = '\0';
			c = 1;
		}
		SDL_Surface* ts = minTag(r->tag);
		if (ts) {
			int lw = textW(f, lines[c - 1]);
			char* last_sp = strrchr(lines[c - 1], ' ');
			if (lw + space + ts->w <= max_w) {
				r->tag_line = c - 1;
				r->tag_x = lw + space;
			} else if (c < MIN_MAX_LINES && last_sp && last_sp != lines[c - 1] &&
					   textW(f, last_sp + 1) + space + ts->w <= max_w) {
				// the tag keeps the name's last word: that word goes down with it ("Metroid - Zero" / "Mission [tag]")
				snprintf(lines[c], LINE_MAX, "%s", last_sp + 1);
				*last_sp = '\0';
				r->tag_line = c;
				r->tag_x = textW(f, lines[c]) + space;
				c++;
			} else if (c < MIN_MAX_LINES) { // a one-word line: the tag on a line of its own
				lines[c][0] = '\0';
				r->tag_line = c++;
				r->tag_x = 0;
			} else {
				ellipsize(f, lines[c - 1], lines[c - 1], max_w - space - ts->w);
				r->tag_line = c - 1;
				r->tag_x = textW(f, lines[c - 1]) + space;
			}
		}
		r->h = c * min_m.pitch + min_m.gap; // its lines, and the gap to the next name
		r->solid = MinDraw_lines(&min_m, lines, c, max_w, acc, false);
		r->outline = MinDraw_lines(&min_m, lines, c, max_w, acc, true);
		min_tops[i] = i == 0 ? 0 : min_tops[i - 1] + min_rows[i - 1].h;
	}
	min_n = n;
}

// The stacked names' offset at the shown position p (between two rows' tops; past the ends, a pitch a step).
static float minTopAt(float p) {
	int f = (int)floorf(p);
	if (f < 0)
		return min_tops[0] + p * min_m.pitch;
	if (f >= min_n - 1)
		return min_tops[min_n - 1] + (p - (min_n - 1)) * min_m.pitch;
	return min_tops[f] + (min_tops[f + 1] - min_tops[f]) * (p - f);
}

// Row i's top on the screen: the shown position one row under the body's top.
static int minRowY(int i, float p) {
	return (int)lroundf(min_area_top + min_m.pitch + min_tops[i] - minTopAt(p));
}

// s into r at alpha and shade: a GPU sprite in sprite mode (MinDraw_blit)
static void minBlitAt(SDL_Surface* s, SDL_Rect r, float alpha, const SDL_Rect* clip, Uint8 shade, SDL_Surface* dst) {
	MinDraw_blit(s, r, alpha, clip, shade, min_sprites, dst);
}

static void minBlit(SDL_Surface* s, int x, int y, float alpha, const SDL_Rect* clip, SDL_Surface* dst) {
	minBlitAt(s, (SDL_Rect){x, y, 0, 0}, alpha, clip, 255, dst);
}

// The names: each at its fade step (fainter behind the strip), the outline giving way to the solid name as the shown
// position nears it, its tag fading in with the solid.
static void minDraw(SDL_Surface* dst) {
	minBuild(dst);
	if (min_n <= 0)
		return;
	float p = currentPos();
	int gutter = NX_DP(NX_MENU_GUTTER_DP);
	// the names from the strip's bottom to the hint bar (a sprite draws over the screen, the strip's text included);
	// with the top row given up (topRowKept: no page title, no strip) from the screen's top (under the top fade),
	// with the hints hidden to its bottom
	int top = topRowKept() ? min_area_top : 0, bottom = bottomRow() ? dst->h - barPx() : dst->h;
	SDL_Rect clip = {0, top, dst->w, bottom - top};
	// the names fade out at the strip's bottom and the hint bar's top while more lie past them (scroll_fade.h; where a
	// bar is hidden, its edge fade does: minDrawFades)
	int fade_h = NX_DP(MIN_EDGE_FADE_DP);
	ScrollFade fade = {top, topRowKept() ? fade_h : 0, bottom, bottomRow() ? fade_h : 0, false,
					   min_sprites};
	ScrollFade_begin(dst, &fade);
	for (int i = 0; i < min_n; i++) {
		MinRow* r = &min_rows[i];
		int y = minRowY(i, p);
		if (y > dst->h || y + r->h + min_m.font_h < 0)
			continue;
		float d = i - p;
		// the bar focused: the shown name unselected too, its outline at the next name's fade step
		if (bar_focus && fabsf(d) < 1.0f)
			d = 1.0f;
		float under = clamp01((min_area_top - y - min_m.pitch / 2.0f) / min_m.pitch);
		float a = HomeMin_alpha(d) * (1.0f - (1.0f - MIN_UNDER_STRIP) * under);
		if (i != min_sel) // A: the others fade out before the band
			a *= MinOpen_othersAlpha(&min_open);
		float fill = clamp01(1.0f - fabsf(d));
		minBlit(r->outline, gutter - min_m.outline, y - min_m.outline, a * (1.0f - fill) * MIN_OUTLINE_ALPHA, &clip, dst);
		minBlit(r->solid, gutter - min_m.outline, y - min_m.outline, a * fill, &clip, dst);
		SDL_Surface* ts = minTag(r->tag);
		if (ts && fill > 0)
			minBlit(ts, gutter + r->tag_x, y + r->tag_line * min_m.pitch + (min_m.font_h - ts->h) / 2, a * fill, &clip, dst);
	}
	// a name above the first one shown (the selection sits a pitch under the top), or the last one running past the
	// bottom
	int last = min_n - 1;
	ScrollFade_end(dst, p > 0.0f, minRowY(last, p) + min_rows[last].h - min_m.gap > bottom);
}

// Fade i (0 top, 1 bottom) h tall: black at the screen's edge, clear at its inner end.
static SDL_Surface* minFade(int i, int w, int h) {
	return MinFade_get(&min_fade[i], i == 0, w, h);
}

// The fades over the names where a bar is hidden: from the top edge down a bar (the top row given up,
// topRowKept), from the bottom edge up a bar and a little more (the hints hidden).
static void minDrawFades(SDL_Surface* dst) {
	SDL_Rect whole = {0, 0, dst->w, dst->h};
	if (!topRowKept()) {
		int h = min_area_top > barPx() ? min_area_top : barPx();
		SDL_Surface* f = minFade(0, dst->w, h);
		if (min_sprites)
			minBlit(f, 0, 0, 1.0f, &whole, dst);
		else if (f)
			UI_blitFade(f, NULL, dst, 0, 0);
	}
	if (!bottomRow()) {
		int h = barPx() + NX_DP(24);
		SDL_Surface* f = minFade(1, dst->w, h);
		if (min_sprites)
			minBlit(f, 0, dst->h - h, 1.0f, &whole, dst);
		else if (f)
			UI_blitFade(f, NULL, dst, 0, dst->h - h);
	}
}

// The status icons over the top fade (sprite mode, the top row given up): the screen's top bar as nextui drew it (the
// icons on clear pixels), copied into a surface of its own, made again only when those pixels change.
static void minBarOverFade(SDL_Surface* dst) {
	int h = barPx();
	if (h <= 0 || h > dst->h || dst->format->BytesPerPixel != 4)
		return;
	Uint32 key = 2166136261u;
	for (int y = 0; y < h; y++)
		key = View_fnv(key, (Uint8*)dst->pixels + y * dst->pitch, dst->w * 4);
	if (!min_bar || min_bar_key != key || min_bar->w != dst->w || min_bar->h != h) {
		GFX_freeSurfaceAndTexture(min_bar);
		min_bar = SDL_CreateRGBSurfaceWithFormat(0, dst->w, h, 32, dst->format->format);
		if (!min_bar)
			return;
		for (int y = 0; y < h; y++)
			memcpy((Uint8*)min_bar->pixels + y * min_bar->pitch, (Uint8*)dst->pixels + y * dst->pitch, dst->w * 4);
		SDL_SetSurfaceBlendMode(min_bar, SDL_BLENDMODE_BLEND);
		min_bar_key = key;
	}
	minBlit(min_bar, 0, 0, 1.0f, &(SDL_Rect){0, 0, dst->w, h}, dst);
}

static void minRender(SDL_Surface* dst) {
	int bar_h = barPx();
	int top = topRowKept() ? bar_h : 0, bottom = bottomRow() ? dst->h - bar_h : dst->h;
	if (bottom <= top)
		return;
	SDL_Rect body = {0, top, dst->w, bottom - top};
	SDL_SetClipRect(dst, &body);
	min_sprites = !ContextMenu_isOpen(); // a context menu draws on the screen, which sprites would cover
	HomeStats st;
	currentStats(&st);
	if (min_sprites) {
		drawStrip(dst, &st); // on the screen, under the names (they stop at its bottom while the top row is kept)
		minDraw(dst);
		minDrawFades(dst);
		if (!topRowKept()) // the status icons over the names and the top fade (Stats hidden: no strip then)
			minBarOverFade(dst);
	} else {
		minDraw(dst);
		minDrawFades(dst);
		drawStrip(dst, &st); // over the names that run on behind it
	}
	SDL_SetClipRect(dst, NULL);
}

// A on a name: its band starts on its rows; false with Menu animations off (the item opens straight away).
static bool minOpenStart(SDL_Surface* dst) {
	if (min_n <= 0 || min_sel >= min_n)
		return false;
	int tag;
	char lines[MIN_MAX_LINES][MIN_LINE_MAX];
	int gutter = NX_DP(NX_MENU_GUTTER_DP);
	int c = MinDraw_wrap(min_m.font, minLabel(min_sel, &tag), dst->w - 2 * gutter, MIN_MAX_LINES, lines);
	SDL_Rect from = {gutter, minRowY(min_sel, currentPos()), dst->w - 2 * gutter, min_rows[min_sel].h - min_m.gap};
	return MinOpen_start(&min_open, &min_m, lines, c, from, 1.0f);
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
	pos_to = (float)HomeMin_glideSettle(&min_glide, HomeList_count(ngames, 0), &slide_ms);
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
	HomeMin_glideStep(&min_glide, SDL_GetTicks(), HomeList_count(ngames, 0));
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
	if (listMode()) // gamelist.c draws the List (Home_isList)
		return;
	if (minimalMode()) {
		minRender(dst);
		renderHints(dst);
		MinOpen_draw(&min_open, &min_m, min_sprites, dst); // over everything, the bars included
		return;
	}
	if (gridMode()) {
		gridRender(dst);
		renderHints(dst);
		return;
	}
	int bar_h = barPx();
	// the Carousel's clip: down to the bottom bar, or without it to where the page ends (the empty-row edge over the
	// screen's edge, less the page's own bottom gap)
	int body_h = dst->h - bar_h - (bottomRow() ? bar_h : NX_DP(NX_EMPTY_ROW_EDGE_DP - NX_BOTTOM_GAP_DP));
	if (body_h > 0) {
		// the screen under the band is still clear here (nextui.c drew only the bars), so cards go straight on
		SDL_SetClipRect(dst, &(SDL_Rect){0, bar_h, dst->w, body_h});
		HomeStats st;
		currentStats(&st);
		drawStrip(dst, &st);
		// sprites: not under a context menu (it draws on the screen, which they would cover)
		car_sprites = !ContextMenu_isOpen();
		car_warming = false;
		drawCarousel(dst);
		SDL_SetClipRect(dst, NULL);
	}
	renderHints(dst);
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

// Row's reason tag on the List ("" none): Continue's, none for a pin, a shelf game's why (its play time or when last
// played while Layouts > Home > Info > Play time shows them).
static void listTagText(int row, char* out, size_t size) {
	HomeListItem it = HomeList_item(row, ngames, nshelf);
	HomeNameIn in = {0};
	in.kind = it.kind == HOMELIST_CONTINUE ? HOMENAME_CONTINUE : HOMENAME_PIN;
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
// the ring blend over the row as one layer. Cached by word, look and key (list_tags), remade when the size or ink moves.
static SDL_Surface* listTagSurface(const char* text, bool lit) {
	int tag_px;
	TTF_Font* f = listTagFont(&tag_px);
	if (!f || !text || !text[0])
		return NULL;
	SDL_Color ink = lit ? UI_onAccent() : UI_getListTextColor(false);
	int ink_a = lit ? 179 : 97;
	Uint32 key = 2166136261u;
	key = View_fnv(key, &tag_px, sizeof(tag_px));
	key = View_fnv(key, &ink.r, 3);
	int slot = 0;
	for (int i = 0; i < LIST_TAGS; i++) {
		if (list_tags[i].s && list_tags[i].lit == lit && list_tags[i].key == key && !strcmp(list_tags[i].text, text)) {
			list_tags[i].lru = ++list_tags_tick;
			return list_tags[i].s;
		}
		if (!list_tags[i].s || (list_tags[slot].s && list_tags[i].lru < list_tags[slot].lru))
			slot = i;
	}

	HomeListOutlineTag t = HomeList_outlineTag(pxPerDp(), TTF_FontHeight(f), textW(f, text));
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, t.w, t.h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_Color solid = {ink.r, ink.g, ink.b, 255};
	SDL_Surface* glyphs = GFX_renderText(f, text, solid);
	SDL_Surface* g = glyphs ? SDL_ConvertSurfaceFormat(glyphs, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
	if (glyphs)
		SDL_FreeSurface(glyphs);
	// the ring: the stadium's coverage less the one inset by the line, each anti-aliased as a half-px edge
	float r = t.h / 2.0f, r_in = r - t.line;
	Uint32 rgb = (Uint32)ink.r << 16 | (Uint32)ink.g << 8 | ink.b;
	for (int y = 0; y < t.h; y++) {
		Uint32* row = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		int gy = y - t.pad_y;
		const Uint32* grow = g && gy >= 0 && gy < g->h ? (const Uint32*)((const Uint8*)g->pixels + gy * g->pitch) : NULL;
		for (int x = 0; x < t.w; x++) {
			float cx = x + 0.5f < r ? r : x + 0.5f > t.w - r ? t.w - r
															 : x + 0.5f;
			float dx = x + 0.5f - cx, dy = y + 0.5f - r;
			float d = sqrtf(dx * dx + dy * dy);
			float cov = clamp01(r - d + 0.5f) - clamp01(r_in - d + 0.5f);
			int gx = x - t.pad_x;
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
	SDL_Surface* s = text[0] ? listTagSurface(text, false) : NULL;
	return s ? listTagGap() + s->w : 0;
}

void Home_listDrawTag(SDL_Surface* dst, int row, int x, int text_y, int text_h, bool lit, bool sprite,
					  const SDL_Rect* clip) {
	char text[32];
	listTagText(row, text, sizeof(text));
	SDL_Surface* s = text[0] ? listTagSurface(text, lit) : NULL;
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
	return a || b || c || (carousel() && car_warming) || min_open.active || min_glide.dir;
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

// The Carousel's focus: a new row selection slides the row there from wherever it is (a held D-pad retargets the
// slide, as the game lists' Carousel).
static void setCarFocus(HomeCarFocus f) {
	if (f.sel != car_focus.sel) {
		pos_from = currentPos();
		pos_to = (float)f.sel;
		slide_ms = SLIDE_MS;
		slide_decel = false;
		tweenStart(&slide_tw);
		if (!slide_tw.active)
			pos_from = pos_to;
	}
	car_focus = f;
	readyFocus();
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
// and the Minimal's rows are one column; the Carousel keeps its row's selection).
static void barLeave(bool up) {
	int x = bar.x[bar_place] + bar.sq / 2;
	bar_focus = false;
	if (minimalMode()) {
		int n = HomeList_count(ngames, 0);
		minSetSel(up ? n - 1 : 0);
		return;
	}
	if (listMode()) {
		int n = hl_entries ? hl_entries->count : 0;
		hl_dir.selected = ListWindow_reload(n, GameList_homeRows(), up ? n - 1 : 0, &hl_dir.start,
											&hl_dir.end);
		readyFocus();
		return;
	}
	if (carousel()) {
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
		if (bar_focus) {
			barMove(dpad[i].dir, PAD_justPressed(dpad[i].btn), dirty);
			return true;
		}
		if (minimalMode()) { // UP/DOWN one name, a fresh press at either end wrapping to the other (as the List);
			// LEFT/RIGHT tab
			bool fresh = PAD_justPressed(dpad[i].btn);
			int n = HomeList_count(ngames, 0);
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
		if (carousel()) {
			HomeCarFocus cf = car_focus;
			HomeMoveResult res = HomeCar_move(&car, &cf, dpad[i].dir);
			if (res == HOME_MOVE_MOVED) {
				setCarFocus(cf);
				*dirty = true;
			} else if (res == HOME_MOVE_STAY && into_bar) { // UP or DOWN off the row: the place under the screen's centre
				barEnter(screen->w / 2);
				*dirty = true;
			} else if (PAD_justPressed(dpad[i].btn) && (res == HOME_MOVE_EDGE_PREV || res == HOME_MOVE_EDGE_NEXT)) {
				GameList_switchTab(res == HOME_MOVE_EDGE_PREV ? -1 : 1, dirty); // a fresh press only: a held key stops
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
		if (minimalMode() && !bar_focus && minOpenStart(screen)) { // the band first; activate() once it has gone dark
			*dirty = true;
			return true;
		}
		activate(dirty);
		return true;
	}
	return false;
}
