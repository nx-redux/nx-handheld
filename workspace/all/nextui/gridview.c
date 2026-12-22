// The Grid style: render and D-pad input over the current Directory `top`. The Consoles and Collections tabs' Grid is
// drawn here: geometry and moves from grid_layout.c (dp, host-tested), the tile look from tiles.c. A game list's Grid
// (the Games tab's too) and the Tools tab's are handed to Home's Grid code (home.h Home_listGrid*): their tiles, name
// line, motion and the D-pad on their grid (game_grid.h). Everything else (A, B, X, Y, L1/R1, MENU, SELECT, START,
// the F keys) stays on GameList_handleInput's own paths, so a Grid screen opens, resumes, netplays and shows the same
// context menu as a List one.
//
// Drawing (the Brick's A133 draws the UI in software, where SDL's per-pixel-alpha blit costs ~20 ns a pixel): each
// tile is composed once per look (plain, lit) into its own opaque surface, on the Grid's plain black ground with the
// ring's room around it, and cached under its entry's path, size and scale plus a stamp of what it shows. A frame
// hands the visible rows' tiles to the GPU as sprites over the black body (clipped to it), or under a context menu
// copies them onto the screen, lerping lit over plain for the 120 ms crossfade (UI_blitOpaque). The rows scroll
// vertically, a whole row at a time, the selection's row kept in view (grid_layout.c).

#include "gridview.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_text_sizes.h"
#include "ui_ease.h"
#include "ui_accent.h"
#include "ui_font.h"
#include "ui_menubar.h" // UI_pageTitleFont
#include "ui_message.h"
#include "ui_title_fit.h"
#include "utils.h"

#include "collcount.h"
#include "content.h"
#include "gameinfo_text.h"
#include "gamelist.h"
#include "grid_layout.h"
#include "home.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "menulogo.h"
#include "menutabs.h"
#include "rowview.h"		// RowView_beginSprites (the frame drew GPU sprites)
#include "rowview_shared.h" // the tile kinds, and view_common.h
#include "ui_contextmenu.h"
#include "artloader.h"
#include "menuart.h" // MenuArt_has
#include "tiles.h"
#include "types.h"
#include "ui_fade.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLIDE_MS 260			  // the rows' scroll to the selection's row (UI_easeStandard)
#define LIT_MS 120				  // the selection's lit look crossfading in, the last one's out
#define PREFETCH_TWEEN_SHARE 0.6f // a single move's slide and crossfade this far through let prefetch run
#define GRID_ROOT_SHRINK 0.85f	  // the main menu's tiles (computeLayout)

// the slide: the content offset (dp) eases from `off_from` to `off_to`
static float off_from = 0, off_to = 0;
static Tween slide_tw;
// the lit crossfade: `lit_sel` fades in, `lit_prev` fades out
static int lit_sel = -1, lit_prev = -1;
static Tween lit_tw;
// the slide or the crossfade began while the last one ran (a held D-pad's repeats): prefetch builds for the target
static bool slide_retargeted = false, lit_retargeted = false;
// what the state above belongs to: a change of any snaps (no slide in, no crossfade from a stale index)
static unsigned seen_top = 0; // the Directory serial (0 = none)
static unsigned seen_gen = 0;
static int seen_n = -1;
static int seen_screen_w = 0, seen_scale = 0;

///////////////////////////////////////
// Timing

static float currentOffset(void) {
	if (!slide_tw.active)
		return off_to;
	return off_from + (off_to - off_from) * UI_easeStandard(tweenProgress(&slide_tw, SLIDE_MS));
}

static float litAmount(int index) {
	float p = tweenProgress(&lit_tw, LIT_MS);
	if (index == lit_sel)
		return p;
	if (index == lit_prev && lit_tw.active)
		return 1.0f - p;
	return 0.0f;
}

///////////////////////////////////////
// The Consoles Grid's header

#define HEADER_GAP_DP 8.0f // from the header's line to the tiles

static bool grid_sprites; // this frame draws GPU sprites (defined with the tile drawing, below)

// The Consoles or Collections tab in Grid: the selected item's name and/or "N games" on a line under the top bar,
// per the tab's Layouts > PAGE TITLE (Name, Count) toggles; tiles omit their own count when the header or Count=Hide
// applies.
static bool tabHeaderParts(bool* show_name, bool* show_count) {
	if (!stack || stack->count != 1)
		return false;
	int tab = GameList_lookTab();
	TitlePage page;
	if (tab == MENU_TAB_CONSOLES)
		page = TITLE_PAGE_CONSOLES;
	else if (tab == MENU_TAB_COLLECTIONS)
		page = TITLE_PAGE_COLLECTIONS;
	else
		return false;
	bool name = CFG_getTitlePageName(page);
	bool count = CFG_getTitlePageCount(page);
	if (show_name)
		*show_name = name;
	if (show_count)
		*show_count = count;
	return name || count;
}

static bool tabHeader(void) {
	return tabHeaderParts(NULL, NULL);
}

// The header's line (px): y of the name and count (in the top row when tabs/title are hidden, else under it),
// returning the body's top below it (or the bar's bottom when no header shows below the bar).
static int headerLayout(int* line_y) {
	int bar = barPx();
	if (!tabHeader()) {
		if (line_y)
			*line_y = bar;
		return bar;
	}
	TTF_Font* f = UI_pageTitleFont();
	int fh = f ? TTF_FontHeight(f) : 0;
	if (!MenuTabs_topRowKept()) {
		if (line_y)
			*line_y = (bar - fh) / 2;
		return bar;
	}
	if (line_y)
		*line_y = bar;
	int bottom = bar + fh + NX_DP(HEADER_GAP_DP);
	return bottom > bar ? bottom : bar;
}

static int measureHeader(const char* s, void* ctx) {
	int w = 0;
	GFX_measureText((TTF_Font*)ctx, s, &w, NULL);
	return w;
}

// The selection's name and, after a dot, its "N games" (grey; nothing while unknown), from the side margin. A name too
// long for the line ends in an ellipsis before the count, which stays whole.
static void drawHeader(SDL_Surface* screen, int sel) {
	bool show_name = false, show_count = false;
	if (!tabHeaderParts(&show_name, &show_count) || sel < 0 || sel >= top->entries->count)
		return;
	Entry* e = top->entries->items[sel];
	int line_y;
	headerLayout(&line_y);
	int x = NX_DP(NX_MENU_GUTTER_DP);
	int max_w = !MenuTabs_topRowKept() ? MenuTabs_topRowRight(screen->w) - x : screen->w - 2 * x;
	if (max_w > screen->w - 2 * x)
		max_w = screen->w - 2 * x;
	if (max_w <= 0)
		return;
	SDL_Rect clip;
	SDL_GetClipRect(screen, &clip);
	SDL_SetClipRect(screen, NULL);
	TTF_Font* f = UI_pageTitleFont();
	char games[32] = "", count[48] = "";
	if (show_count) {
		int n = GameList_lookTab() == MENU_TAB_CONSOLES ? Content_consoleGameCount(e) : CollCount_get(e->path);
		GameInfo_gamesLabel(n, games, sizeof(games));
		if (games[0])
			snprintf(count, sizeof(count), show_name ? "\xc2\xb7 %s" : "%s", games);
	}
	SDL_Surface* c = f ? GFX_getCachedText(f, count, COLOR_GRAY) : NULL;
	SDL_Surface* name = NULL;
	if (show_name && f) {
		// Fitting measures once per dropped character, too much for every frame of a glide. The font's height is
		// checked too, since a reopened font can land at the same address.
		static char fitted[256];
		static UI_TitleKey fit_key;
		static TTF_Font* fit_font = NULL;
		static int fit_h = -1, fit_w = -1;
		const char* text = View_displayName(e);
		UI_TitleKey key = UI_titleFit_key(text);
		int fh = TTF_FontHeight(f), name_w = max_w - (c ? NX_DP(6) + c->w : 0);
		if (f != fit_font || fh != fit_h || name_w != fit_w || !UI_titleFit_keyEq(key, fit_key)) {
			UI_titleFit(text, NULL, name_w, measureHeader, f, fitted, sizeof(fitted));
			fit_key = key;
			fit_font = f;
			fit_h = fh;
			fit_w = name_w;
		}
		name = GFX_getCachedText(f, fitted, COLOR_WHITE);
	}
	SDL_Surface* lines[2] = {name, c};
	int ys[2] = {line_y, line_y};
	int xs[2] = {x, name ? x + name->w + NX_DP(6) : x};
	for (int i = 0; i < 2; i++) {
		int room = x + max_w - xs[i];
		if (!lines[i] || room <= 0)
			continue;
		SDL_Rect src = {0, 0, lines[i]->w < room ? lines[i]->w : room, lines[i]->h};
		SDL_Rect dst = {xs[i], ys[i], src.w, src.h};
		if (grid_sprites) // a sprite frame uploads only the bars: the count's line reaches under the top one
			PLAT_spriteAdd(PLAT_textureForSurface(lines[i]), &src, &dst, 255, NULL);
		else
			SDL_BlitSurface(lines[i], &src, screen, &dst);
	}
	SDL_SetClipRect(screen, &clip);
}

static void computeLayout(SDL_Surface* screen, int n, GridLayout* g) {
	float pd = pxPerDp();
	float sw = screen->w / pd, sh = screen->h / pd;
	// tiles twice as wide as the spec shape (wide logos 4-8:1, long names). GRID_MENU_TABS_COLS (the 4:3 panels): two
	// across at one tile size; the other panels keep the shape at GRID_ROOT_SHRINK (its logos and names with it)
	int panel_cols = (int)TextPx_for(GRID_MENU_TABS_COLS, UIScale_deviceIndex(UI_DEVICE_NAME));
	float size = !panel_cols ? GRID_ROOT_SHRINK : 1.0f;
	float top_dp = headerLayout(NULL) / pd; // under the Consoles header, else the bar
	// No bottom bar (MenuTabs_bottomBar): the rows run down to the empty-row edge (the layout keeps its own
	// NX_BOTTOM_GAP_DP under them: NX_EMPTY_ROW_EDGE_DP in all, as the List body ends)
	float bottom_dp = MenuTabs_bottomBar() ? BAR_DP : NX_EMPTY_ROW_EDGE_DP - NX_BOTTOM_GAP_DP;
	GridLayout_computeFit(sw, top_dp, sh - top_dp - bottom_dp, n, 2.0f, 1.0f, size, panel_cols, g);
}

///////////////////////////////////////
// Tiles (their kinds: rowview.c's per-list cache, RowView_syncKinds / RowView_kindFor)

// "N games" for the main menu's Consoles or Collections tile i ("" while unknown, and on other kinds). A collection's
// count is requested when it isn't known (latest request wins: call it for the selection last). Only these two tabs'
// Grid draws tiles (a game list's and the Tools tab's are Home's Grid code's).
static void tileCount(int i, char* out, size_t size) {
	out[0] = '\0';
	if (i < 0 || i >= top->entries->count)
		return;
	Entry* e = top->entries->items[i];
	TileKind k = RowView_kindFor(i, e);
	if (k == TILE_LOGO)
		GameInfo_gamesLabel(Content_consoleGameCount(e), out, size);
	else if (k == TILE_COLLECTION)
		GameInfo_gamesLabel(CollCount_get(e->path), out, size);
}

// A console or collection tile's count for its plain look (NULL for other kinds). *asked is set when a collection
// queued a count, so the caller can re-ask for the selection last (CollCount's queue keeps the latest request).
static const char* plainCount(int i, char* out, size_t size, bool* asked) {
	if (i < 0 || i >= top->entries->count)
		return NULL;
	Entry* e = top->entries->items[i];
	TileKind k = RowView_kindFor(i, e);
	if (k == TILE_LOGO) {
		GameInfo_gamesLabel(Content_consoleGameCount(e), out, size);
		return out;
	}
	if (k != TILE_COLLECTION)
		return NULL;
	int n = CollCount_get(e->path);
	if (n < 0)
		*asked = true;
	GameInfo_gamesLabel(n, out, size);
	return out;
}

///////////////////////////////////////
// The tile cache

// Every tile's plain and lit look on a tab of up to MAIN_MENU_PRECOMPOSE tiles (composed while the grid is still), and
// on a longer one the shown rows' looks with the rows just off them
#define TILE_CACHE_MAX 112

typedef struct {
	bool used, lit;
	int w, h, scale; // the tile (px, without the ring room) and View_scaleKey()
	char path[MAX_PATH];
	Uint32 stamp;	// what the tile shows (tileStamp)
	char count[32]; // the lit look's "N games" when it was composed ("" none or unknown)
	unsigned lru;
	SDL_Surface* surf; // (w + 2 room) × (h + 2 room), opaque
} TileSlot;

static TileSlot tile_cache[TILE_CACHE_MAX];
static unsigned tile_lru = 0;

// Prefetch (GridView_prefetchStep) works for the last frame's grid: its layout and selection, armed by each render and
// disarmed once everything ahead is composed (or the grid stops drawing). It runs between frames, never forcing one.
static struct {
	bool armed;
	GridLayout g;
	int n, sel;
} pf;

// GPU sprite mode (the frame's tiles, the Consoles header and the edge fades drawn by the GPU over a black body,
// RowView_beginSprites): on for every Grid frame but one under a context menu (it draws over the body on the screen,
// under the sprites)
static bool grid_sprites = false;

// The room around a tile for its selection ring (TILE_RING_DP) and an anti-aliased edge's px.
static int ringRoom(void) {
	return NX_DPF(TILE_RING_DP) + 1;
}

// Everything Tiles_draw reads for a cached look. The lit look also shows the accent, the selection ring setting and the
// count.
static Uint32 tileStamp(const TileSpec* t, bool lit) {
	Uint32 h = 2166136261u;
	h = View_fnv(h, &t->kind, sizeof(t->kind));
	h = View_fnv(h, &t->scale, sizeof(t->scale));
	h = View_fnvStr(h, t->name);
	h = View_fnvStr(h, t->logo_file);
	h = View_fnv(h, &t->no_count, sizeof(t->no_count));
	if (lit) {
		SDL_Color ac = UI_accent();
		Uint8 rgb[3] = {ac.r, ac.g, ac.b};
		h = View_fnv(h, rgb, sizeof(rgb));
		bool ring = CFG_getGridRing(); // Layouts > Grid selection ring
		h = View_fnv(h, &ring, sizeof(ring));
	}
	if (lit || t->kind == TILE_COLLECTION || t->kind == TILE_LOGO) // consoles and collections: on the plain look too
		h = View_fnvStr(h, t->count && t->count[0] ? t->count : "");
	return h;
}

static void composeTile(SDL_Surface* s, int w, int h, const TileSpec* t, bool lit) {
	int room = ringRoom();
	SDL_SetClipRect(s, NULL);
	SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, 0, 0, 0, 255)); // the Grid's black ground: the whole surface opaque
	TileSpec look = *t;
	look.ring = CFG_getGridRing(); // in the room around the tile
	if (!lit && t->kind != TILE_COLLECTION && t->kind != TILE_LOGO)
		look.count = NULL; // a console's and a collection's count is on both looks
	Tiles_draw(s, (SDL_Rect){room, room, w, h}, &look, lit ? 1.0f : 0.0f);
}

// The tile's cached look (path + lit + size + scale), recomposed in place when what it shows changed. NULL when out
// of memory.
static SDL_Surface* cachedTile(const char* path, int w, int h, const TileSpec* t, bool lit) {
	Uint32 stamp = tileStamp(t, lit);
	int room = ringRoom();
	TileSlot* victim = NULL;
	for (int i = 0; i < TILE_CACHE_MAX; i++) {
		TileSlot* c = &tile_cache[i];
		if (!c->used) {
			if (!victim || victim->used)
				victim = c;
			continue;
		}
		if (c->lit == lit && c->w == w && c->h == h && c->scale == View_scaleKey() && strcmp(c->path, path) == 0) {
			if (c->stamp != stamp) {
				c->stamp = stamp;
				snprintf(c->count, sizeof(c->count), "%s", lit && t->count ? t->count : "");
				composeTile(c->surf, w, h, t, lit);
				PLAT_freeSurfaceTexture(c->surf); // recomposed in place: its texture is stale
			}
			c->lru = ++tile_lru;
			return c->surf;
		}
		if (!victim || (victim->used && c->lru < victim->lru))
			victim = c;
	}
	if (!victim)
		return NULL;
	int sw = w + 2 * room, sh = h + 2 * room;
	if (victim->surf && (victim->surf->w != sw || victim->surf->h != sh)) {
		GFX_freeSurfaceAndTexture(victim->surf);
		victim->surf = NULL;
	}
	PLAT_freeSurfaceTexture(victim->surf); // a reused surface gets a new look: its texture is stale
	if (!victim->surf)
		victim->surf = SDL_CreateRGBSurfaceWithFormat(0, sw, sh, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!victim->surf) {
		victim->used = false;
		return NULL;
	}
	SDL_Surface* surf = victim->surf;
	victim->used = true;
	victim->lit = lit;
	victim->w = w;
	victim->h = h;
	victim->scale = View_scaleKey();
	snprintf(victim->path, sizeof(victim->path), "%s", path);
	victim->stamp = stamp;
	snprintf(victim->count, sizeof(victim->count), "%s", lit && t->count ? t->count : "");
	victim->lru = ++tile_lru;
	composeTile(surf, w, h, t, lit);
	return surf;
}

// The count a cached lit look of path at w×h already shows, or NULL (none cached, or composed without a known count).
static const char* litCount(const char* path, int w, int h) {
	for (int i = 0; i < TILE_CACHE_MAX; i++) {
		const TileSlot* c = &tile_cache[i];
		if (c->used && c->lit && c->w == w && c->h == h && c->scale == View_scaleKey() && c->count[0] &&
			strcmp(c->path, path) == 0)
			return c->count;
	}
	return NULL;
}

static void tileCacheClear(void) {
	for (int i = 0; i < TILE_CACHE_MAX; i++) {
		if (tile_cache[i].surf)
			GFX_freeSurfaceAndTexture(tile_cache[i].surf);
	}
	memset(tile_cache, 0, sizeof(tile_cache));
	tile_lru = 0;
}

// What the cache holds while the Grid isn't drawn (up to TILE_CACHE_MAX looks of ~0.45 MB, and a texture each): set by
// each render, released by tileCacheRelease.
static enum { CACHE_EMPTY,
			  CACHE_SURFACES,
			  CACHE_TEXTURES } cache_held = CACHE_EMPTY;

// The Grid is no longer drawn: its tiles' textures go (re-uploaded from the looks on the next Grid frame); with the
// style itself no longer the Grid (not just Home over it, which comes back to the same tiles), the looks go too.
static void tileCacheRelease(void) {
	if (cache_held == CACHE_EMPTY)
		return;
	if (GameList_currentStyle() != MENU_STYLE_GRID) {
		tileCacheClear();
		cache_held = CACHE_EMPTY;
		return;
	}
	if (cache_held == CACHE_TEXTURES) {
		for (int i = 0; i < TILE_CACHE_MAX; i++)
			PLAT_freeSurfaceTexture(tile_cache[i].surf);
		cache_held = CACHE_SURFACES;
	}
}

static void fillBlack(SDL_Surface* screen, int x, int y, int w, int h) {
	if (w > 0 && h > 0)
		SDL_FillRect(screen, &(SDL_Rect){x, y, w, h}, SDL_MapRGBA(screen->format, 0, 0, 0, 255));
}

// One tile at its px rect r: a copy of the cached look, or for a crossfade lit over plain in one pass. Returns whether
// it painted its whole rect with the ring room (opaque); off screen it paints nothing.
static bool drawTile(SDL_Surface* screen, const char* path, SDL_Rect r, const TileSpec* t, float lit) {
	int room = ringRoom();
	int x = r.x - room, y = r.y - room, sw = r.w + 2 * room, sh = r.h + 2 * room;
	const SDL_Rect* clip = &screen->clip_rect;
	if (x >= clip->x + clip->w || x + sw <= clip->x || y >= clip->y + clip->h || y + sh <= clip->y)
		return false;
	SDL_Surface* plain = lit < 1.0f ? cachedTile(path, r.w, r.h, t, false) : NULL;
	SDL_Surface* lit_s = lit > 0.0f ? cachedTile(path, r.w, r.h, t, true) : NULL;
	if (grid_sprites) { // the GPU: plain, the lit look over it at the crossfade
		Uint8 full = 255, lit_a = (Uint8)(255.0f * (lit > 1.0f ? 1.0f : lit) + 0.5f);
		SDL_Rect where = {x, y, sw, sh};
		if (!plain && !lit_s)
			return false; // out of memory: no look to hand the GPU (the body isn't uploaded, so no slow path either)
		if (plain)
			PLAT_spriteAdd(PLAT_textureForSurface(plain), NULL, &where, full, clip);
		if (lit_s)
			PLAT_spriteAdd(PLAT_textureForSurface(lit_s), NULL, &where, plain ? lit_a : full, clip);
		return true;
	}
	if ((lit < 1.0f && !plain) || (lit > 0.0f && !lit_s)) {
		// no memory for the cache: the slow path, on its own black
		fillBlack(screen, x, y, sw, sh);
		Tiles_draw(screen, r, t, lit);
		return true;
	}
	if (!lit_s)
		UI_blitOpaque(plain, NULL, 0, 0, sw, sh, screen, x, y, 255);
	else if (!plain)
		UI_blitOpaque(lit_s, NULL, 0, 0, sw, sh, screen, x, y, 255);
	else
		UI_blitOpaque(lit_s, plain, 0, 0, sw, sh, screen, x, y, (int)(lit * 255.0f + 0.5f));
	return true;
}

// What tile i shows. logo: the caller's buffer for the logo file (MAX_PATH).
static void tileSpec(int i, float scale, TileSpec* t, char logo[MAX_PATH]) {
	Entry* e = top->entries->items[i];
	TileKind kind = RowView_kindFor(i, e);
	*t = (TileSpec){.kind = kind, .name = View_displayName(e), .scale = scale};
	if (kind == TILE_LOGO) {
		t->logo_file = MenuLogo_fileFor(e->path, logo, MAX_PATH);
		t->no_count = tabHeader() || !CFG_getTitlePageCount(TITLE_PAGE_CONSOLES);
	} else if (kind == TILE_COLLECTION) {
		t->no_count = tabHeader() || !CFG_getTitlePageCount(TITLE_PAGE_COLLECTIONS);
	}
}

///////////////////////////////////////

// The console logos of the tiles within LOGO_WARM_RADIUS of the selection, decoded on the art loader's thread
// (nearest first) at the box their tiles fit them in, once per selection, list or size: a tile composed as it slides in
// then finds its logo decoded instead of decoding it in that frame.
#define LOGO_WARM_RADIUS 12
static void warmLogos(int n, int sel, int tw, int th, float scale) {
	static unsigned seen_serial, seen_gen;
	static int seen_sel = -1, seen_n, seen_tw, seen_th;
	static bool seen_no_count;
	bool no_count = tabHeader() || !CFG_getTitlePageCount(TITLE_PAGE_CONSOLES);
	if (top->serial == seen_serial && MenuTabs_generation() == seen_gen && sel == seen_sel && n == seen_n &&
		tw == seen_tw && th == seen_th && no_count == seen_no_count)
		return;
	seen_serial = top->serial, seen_gen = MenuTabs_generation(), seen_sel = sel, seen_n = n, seen_tw = tw;
	seen_th = th, seen_no_count = no_count;
	int bw, bh;
	if (no_count) // as drawLogo decodes them: the whole box without a count line, else less it
		Tiles_logoBox(tw, th, scale, &bw, &bh);
	else
		Tiles_gridLogoBox(tw, th, scale, &bw, &bh);
	if (bw <= 0 || bh <= 0)
		return;
	for (int d = 0; d <= LOGO_WARM_RADIUS; d++) {
		for (int side = -1; side <= 1; side += 2) {
			int i = sel + side * d;
			if (i < 0 || i >= n || (d == 0 && side > 0))
				continue;
			Entry* e = top->entries->items[i];
			if (RowView_kindFor(i, e) != TILE_LOGO)
				continue;
			char logo[MAX_PATH];
			if (!MenuLogo_fileFor(e->path, logo, sizeof(logo)))
				continue;
			if (!MenuArt_has(logo, bw, bh)) // cached already: drawLogo's MenuArt_get would never take the loader's copy
				ArtLoader_request(logo, bw, bh, d);
		}
	}
}

// A scrolling grid's edges: the rows peeking into the body's margins above and below the shown two (they're centred)
// fade out toward the bars, black at the body's edge. Only on a side with more rows that way.
static void edgeFades(SDL_Surface* screen, const GridLayout* g, float off, int bar, int body_h) {
	if (!g->sliding)
		return;
	int top_h = NX_DPF(g->rows_top) - bar;
	int bottom_y = NX_DPF(g->rows_top + g->rows * g->tile_h + (g->rows - 1) * g->gap);
	int bottom_h = bar + body_h - bottom_y;
	float hi = (g->nrows - g->rows) * (g->tile_h + g->gap);
	struct {
		bool on;
		int y, h;
		bool dark_top;
	} edges[2] = {{off > 0.5f, bar, top_h, true}, {off < hi - 0.5f, bottom_y, bottom_h, false}};
	for (int i = 0; i < 2; i++) {
		if (!edges[i].on || edges[i].h <= 0)
			continue;
		SDL_Surface* f = UI_easedFadeSurface(screen->w, edges[i].h, 1.0f, 2.0f, edges[i].dark_top);
		if (!f)
			continue;
		if (grid_sprites)
			PLAT_spriteAdd(PLAT_textureForSurface(f), NULL, &(SDL_Rect){0, edges[i].y, screen->w, edges[i].h}, 255,
						   &screen->clip_rect);
		else
			UI_blitFade(f, NULL, screen, 0, edges[i].y);
	}
}

bool GridView_active(void) {
	return GameList_currentStyle() == MENU_STYLE_GRID && !Home_active();
}

// A list, tab, screen size or scale change: start over with the grid snapped to the selection.
static bool syncList(SDL_Surface* screen, int n, int lastScreen) {
	// the kinds are shared with the Carousel and Backdrop, which may have keyed them to another list since: re-key them
	// on every frame (a no-op while they're this list's), not only when the Grid's own key changes
	RowView_syncKinds(n);
	bool changed = top->serial != seen_top || MenuTabs_generation() != seen_gen || n != seen_n ||
				   screen->w != seen_screen_w || View_scaleKey() != seen_scale || lastScreen != SCREEN_GAMELIST;
	if (!changed)
		return false;
	seen_top = top->serial;
	seen_gen = MenuTabs_generation();
	seen_n = n;
	seen_screen_w = screen->w;
	seen_scale = View_scaleKey();
	return true;
}

void GridView_render(SDL_Surface* screen, int lastScreen) {
	pf.armed = false;
	if (!screen || !top)
		return;
	int bar = headerLayout(NULL); // the body's top: the bar's bottom, or under the Consoles header
	int body_h = screen->h - bar - (MenuTabs_bottomBar() ? barPx() : 0);
	// plain black under the tiles (and under the hint bar's scrim): no backdrop on a Grid screen. The tiles are opaque
	// (ring room included), so only what's between them is filled, below.
	int n = top->entries->count;
	bool snap = syncList(screen, n, lastScreen);
	if (n <= 0 || body_h <= 0) {
		fillBlack(screen, 0, bar, screen->w, screen->h - bar);
		lit_sel = lit_prev = -1;
		lit_tw.active = slide_tw.active = false;
		off_from = off_to = 0;
		UI_renderCenteredMessage(screen, GameList_emptyText());
		return;
	}
	if (GridView_homeGrid()) { // Home's Grid code draws it, composing its cards as they are drawn: no prefetch
		Home_listGridRender(screen, snap);
		return;
	}

	GridLayout g;
	computeLayout(screen, n, &g);
	int sel = View_selectedIndex(n);
	int sel_col, sel_row;
	GridLayout_cell(&g, sel, &sel_col, &sel_row);
	(void)sel_col;

	// the scroll toward the least that shows the selected row (whole rows)
	float target = GridLayout_offsetFor(&g, sel_row, off_to);
	if (snap || !animationsOn()) {
		off_from = off_to = target;
		slide_tw.active = false;
	} else if (target != off_to) {
		slide_retargeted = slide_tw.active && tweenProgress(&slide_tw, SLIDE_MS) < 1.0f;
		off_from = currentOffset();
		off_to = target;
		tweenStart(&slide_tw);
	}
	// the lit crossfade from the previous selection
	if (snap || lit_sel < 0) {
		lit_sel = sel;
		lit_prev = -1;
		lit_tw.active = false;
	} else if (sel != lit_sel) {
		lit_retargeted = lit_tw.active && tweenProgress(&lit_tw, LIT_MS) < 1.0f;
		lit_prev = lit_sel;
		lit_sel = sel;
		tweenStart(&lit_tw);
	}
	float off = currentOffset();

	int tw = NX_DPF(g.tile_w), th = NX_DPF(g.tile_h);
	float scale = GridLayout_tileK(&g);
	warmLogos(n, sel, tw, th, scale);

	// the main menu's "N games" on the lit tiles, the selection's last (CollCount's queue keeps the latest request)
	char prev_count[32] = "", sel_count[32];
	// whenever there is a previous selection, not only while it fades: it keeps that tile's plain look keyed on its
	// count (an empty one here re-composed the look, and again once the count came back)
	if (lit_prev >= 0 && lit_prev < n)
		tileCount(lit_prev, prev_count, sizeof(prev_count));
	tileCount(sel, sel_count, sizeof(sel_count));

	grid_sprites = !ContextMenu_isOpen();
	cache_held = CACHE_TEXTURES;		// the looks drawn below (and prefetched after) may get textures
	RowView_beginSprites(grid_sprites); // marks the frame as a sprite frame (the host uploads only the bars)
	if (!grid_sprites)					// the software way (under a context menu): the body black, the tiles over it
		fillBlack(screen, 0, bar, screen->w, screen->h - bar);
	SDL_Rect prev_clip;
	SDL_GetClipRect(screen, &prev_clip);
	SDL_SetClipRect(screen, &(SDL_Rect){0, bar, screen->w, body_h});

	int first, last;
	GridLayout_visibleRows(&g, off, &first, &last);
	bool asked = false; // a plain collection tile queued its count: the selection asks again, last
	for (int row = first; row <= last; row++) {
		int y = NX_DPF(GridLayout_rowY(&g, row, off));
		for (int col = 0; col < g.cols; col++) {
			int i = GridLayout_index(&g, col, row);
			if (i < 0)
				continue;
			char logo[MAX_PATH];
			TileSpec t;
			tileSpec(i, scale, &t, logo);
			if (i == sel)
				t.count = sel_count;
			else if (i == lit_prev)
				t.count = prev_count;
			char plain[32];
			if (i != sel && i != lit_prev)
				t.count = plainCount(i, plain, sizeof(plain), &asked);
			drawTile(screen, ((Entry*)top->entries->items[i])->path,
					 (SDL_Rect){NX_DPF(GridLayout_columnX(&g, col)), y, tw, th}, &t, litAmount(i));
		}
	}
	if (asked)
		tileCount(sel, sel_count, sizeof(sel_count)); // the selection's count stays the latest request
	edgeFades(screen, &g, off, bar, body_h);
	drawHeader(screen, sel);
	RowView_beginSprites(false);
	grid_sprites = false;

	SDL_SetClipRect(screen, &prev_clip);

	// what the next move needs is composed between frames (GridView_prefetchStep), for this layout and selection
	pf.armed = true;
	pf.g = g;
	pf.n = n;
	pf.sel = sel;
}

static bool pastDeadline(Uint32 deadline) {
	return (Sint32)(SDL_GetTicks() - deadline) >= 0; // wrap-safe
}

// Compose ahead what the next move needs, so it starts on cached tiles: the rows just off the body above and below at
// the scroll's target (plain) and the selection's neighbours (lit). Until done or the deadline; true when it stopped
// with more.
#define MAIN_MENU_PRECOMPOSE 48 // a main-menu tab this long or shorter has all its plain tiles composed ahead

static bool prefetchTiles(const GridLayout* g, int n, int sel, Uint32 deadline) {
	int tw = NX_DPF(g->tile_w), th = NX_DPF(g->tile_h);
	float scale = GridLayout_tileK(g);
	bool more = false, asked = false, counted = false;
	int first, last;
	GridLayout_visibleRows(g, off_to, &first, &last);
	int body_top = NX_DPF(g->body_top), body_bottom = NX_DPF(g->body_top + g->body_h);
	for (int row = first; row <= last && !more; row++) {
		int y = NX_DPF(GridLayout_rowY(g, row, off_to));
		if (y + th > body_top && y < body_bottom)
			continue; // in the body at the target: drawn (cached) as the scroll brings it in
		for (int col = 0; col < g->cols; col++) {
			int i = GridLayout_index(g, col, row);
			if (i < 0)
				continue;
			if (pastDeadline(deadline)) {
				more = true;
				break;
			}
			char logo[MAX_PATH], plain[32];
			TileSpec t;
			tileSpec(i, scale, &t, logo);
			t.count = plainCount(i, plain, sizeof(plain), &asked);
			SDL_Surface* s = cachedTile(((Entry*)top->entries->items[i])->path, tw, th, &t, false);
			if (s) // its texture too, between frames (the Grid draws GPU sprites)
				PLAT_textureForSurface(s);
		}
	}
	int around[4] = {sel - 1, sel + 1, sel - g->cols, sel + g->cols};
	for (int k = 0; k < 4 && !more; k++) {
		int i = around[k];
		if (i < 0 || i >= n)
			continue;
		if (pastDeadline(deadline)) {
			more = true;
			break;
		}
		char logo[MAX_PATH], count[32];
		TileSpec t;
		tileSpec(i, scale, &t, logo);
		// the lit look carries its count: the move then starts cached. A neighbour whose lit look already shows a
		// known count reuses it (no CollCount stat each pass); the selection always asks afresh. The ±1 neighbours (the
		// next move's selection, which the render asks afresh too) ask each pass: a count that changed since their look
		// was composed is recomposed here, not in the move's first frame (a still-unknown one keeps the known count).
		const char* path = ((Entry*)top->entries->items[i])->path;
		const char* known = litCount(path, tw, th);
		if (known && k < 2) {
			tileCount(i, count, sizeof(count));
			counted = true;
			if (!count[0])
				snprintf(count, sizeof(count), "%s", known);
		} else if (known) {
			snprintf(count, sizeof(count), "%s", known);
		} else {
			tileCount(i, count, sizeof(count));
			counted = true;
		}
		t.count = count;
		SDL_Surface* s = cachedTile(path, tw, th, &t, true);
		if (s)
			PLAT_textureForSurface(s);
	}
	// A main-menu tab at the root (a short list): every tile's plain look, then its lit one (with its count), nearest
	// first, while the grid is still, so a move only ever reuses composed tiles (a compose costs about a frame).
	if (!more && stack->count == 1 && n <= MAIN_MENU_PRECOMPOSE && !slide_tw.active && !lit_tw.active) {
		for (int lit = 0; lit <= 1 && !more; lit++) {
			for (int d = 0; d < n && !more; d++) {
				for (int side = -1; side <= 1 && !more; side += 2) {
					int i = sel + side * d;
					if (i < 0 || i >= n || (d == 0 && side > 0)) // the selection too: its plain look is what it fades to
						continue;
					if (pastDeadline(deadline)) {
						more = true;
						break;
					}
					char logo[MAX_PATH], count[32];
					TileSpec t;
					tileSpec(i, scale, &t, logo);
					const char* path = ((Entry*)top->entries->items[i])->path;
					if (lit) {
						const char* known = litCount(path, tw, th);
						if (known)
							snprintf(count, sizeof(count), "%s", known);
						else {
							tileCount(i, count, sizeof(count));
							counted = true;
						}
						t.count = count;
					} else {
						t.count = plainCount(i, count, sizeof(count), &asked);
					}
					SDL_Surface* s = cachedTile(path, tw, th, &t, lit);
					if (s)
						PLAT_textureForSurface(s);
				}
			}
		}
	}
	if (counted || asked) {
		char sel_count[32];
		tileCount(sel, sel_count, sizeof(sel_count)); // the selection's count stays the latest request
	}
	return more;
}

bool GridView_prefetchStep(Uint32 deadline) {
	if (!pf.armed)
		return false;
	// the grid the layout was worked out for is gone (a new list, tab, size or scale not drawn yet, or a moved
	// selection): nothing until the next render re-arms it
	if (!GridView_active() || !top || !screen || top->serial != seen_top || MenuTabs_generation() != seen_gen ||
		top->entries->count != pf.n || screen->w != seen_screen_w || View_scaleKey() != seen_scale ||
		View_selectedIndex(pf.n) != pf.sel) {
		pf.armed = false;
		return false;
	}
	// not through the first part of a single move's slide or crossfade (a compose would stall their frames); past
	// PREFETCH_TWEEN_SHARE, or on a held D-pad (its repeats retarget both before they get that far), the target's
	// tiles are composed so the next moves land on cached ones
	if ((slide_tw.active && !slide_retargeted && tweenProgress(&slide_tw, SLIDE_MS) < PREFETCH_TWEEN_SHARE) ||
		(lit_tw.active && !lit_retargeted && tweenProgress(&lit_tw, LIT_MS) < PREFETCH_TWEEN_SHARE))
		return true;
	if (prefetchTiles(&pf.g, pf.n, pf.sel, deadline))
		return true;
	pf.armed = false;
	return false;
}

// Select `index` and keep the List window consistent for a later switch back to List: the selection at the top, clamped.
static void selectTile(int index, int n) {
	top->selected = index;
	ListWindow_selectAtTop(n, GameList_rowCount(), index, &top->start, &top->end);
}

// A Grid of Home's Grid code past a row's end: the Games and Tools tabs' root switches tab (wraps with no other tab),
// their list pushed over a tab wraps, every other game list stops.
static GameGridEnds listEnds(void) {
	if (GameList_gamesRoot() || (GameList_lookTab() == MENU_TAB_TOOLS && stack->count == 1))
		return MenuTabs_count() <= 1 ? GAMEGRID_ENDS_WRAP : GAMEGRID_ENDS_TAB;
	return GameList_allGamesList() || GameList_lookTab() == MENU_TAB_TOOLS ? GAMEGRID_ENDS_WRAP : GAMEGRID_ENDS_STOP;
}

bool GridView_handleInput(unsigned long now, bool* dirty, bool* switched_tab) {
	(void)now;
	if (switched_tab)
		*switched_tab = false;
	int btn;
	GridDir dir;
	HomeDir hdir;
	if (PAD_justRepeated(BTN_UP)) {
		btn = BTN_UP;
		dir = GRID_DIR_UP;
		hdir = HOME_DIR_UP;
	} else if (PAD_justRepeated(BTN_DOWN)) {
		btn = BTN_DOWN;
		dir = GRID_DIR_DOWN;
		hdir = HOME_DIR_DOWN;
	} else if (PAD_justRepeated(BTN_LEFT)) {
		btn = BTN_LEFT;
		dir = GRID_DIR_LEFT;
		hdir = HOME_DIR_LEFT;
	} else if (PAD_justRepeated(BTN_RIGHT)) {
		btn = BTN_RIGHT;
		dir = GRID_DIR_RIGHT;
		hdir = HOME_DIR_RIGHT;
	} else {
		return false;
	}

	int n = top->entries->count;
	int index = n > 0 ? View_selectedIndex(n) : 0;
	unsigned gen = MenuTabs_generation();
	if (GridView_homeGrid()) { // on the grid Home's Grid code draws
		GameGrid gg;
		Home_listGrid(screen, n, &gg);
		GameGridMove m = GameGrid_step(&gg, &index, hdir, listEnds(), PAD_justPressed(btn));
		if (m == GAMEGRID_MOVED) {
			selectTile(index, n);
			*dirty = true;
		} else if (m == GAMEGRID_TAB_PREV || m == GAMEGRID_TAB_NEXT) {
			GameList_switchTab(m == GAMEGRID_TAB_PREV ? -1 : 1, dirty);
			if (switched_tab)
				*switched_tab = MenuTabs_generation() != gen;
		}
		return true;
	}

	GridLayout g;
	computeLayout(screen, n, &g);
	GridMove m = GridLayout_move(&g, &index, dir);
	bool edge = m == GRID_MOVE_EDGE_PREV || m == GRID_MOVE_EDGE_NEXT;
	if (m == GRID_MOVE_MOVED) {
		selectTile(index, n);
		*dirty = true;
	} else if (edge && PAD_justPressed(btn) && (stack->count > 1 || MenuTabs_count() <= 1)) {
		// no tab to switch to (a hidden tab's list pushed over a tab, or the only tab): a fresh press wraps to the
		// row's other end; a held key stops
		int t = GridLayout_wrap(&g, index, m);
		if (t != index) {
			selectTile(t, n);
			*dirty = true;
		}
	} else if (edge && PAD_justPressed(btn)) {
		// the main menu: past a row's end, a fresh press switches tab; a held key stops
		GameList_switchTab(m == GRID_MOVE_EDGE_PREV ? -1 : 1, dirty);
		if (switched_tab)
			*switched_tab = MenuTabs_generation() != gen;
	}
	return true;
}

bool GridView_homeGrid(void) {
	int tab = GameList_lookTab();
	return GridView_active() && (tab < 0 || tab == MENU_TAB_TOOLS);
}

bool GridView_animating(void) {
	bool list = Home_listGridAnimating(GridView_homeGrid()); // settled while no list's Grid is drawn
	if (!GridView_active() || GridView_homeGrid()) {		 // the Consoles and Collections Grid is not drawn
		pf.armed = false;
		slide_tw.active = lit_tw.active = false;
		off_from = off_to;
		tileCacheRelease();
		return list;
	}
	bool a = tweenTick(&slide_tw, SLIDE_MS);
	bool b = tweenTick(&lit_tw, LIT_MS);
	if (a && !slide_tw.active)
		off_from = off_to;
	return a || b;
}
