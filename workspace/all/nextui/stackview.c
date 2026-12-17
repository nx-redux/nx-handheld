// The Vertical orientation: render and D-pad input for the Consoles Carousel-Vertical and a game
// list's Carousel stood on end: its cards, or its cut-outs (box art, wheels, Mix pictures), at one side with the game
// caption beside them (Vertical alignment Left: the stack at the left; Right: mirrored, the caption's text against
// the stack). Geometry and the d-pad's rules come from stack_model.c (dp, host-tested); the items are rowview.c's
// (rowview_shared.h): the frameless slots and each one's "N games", the game cards and cut-outs as the Carousel row
// draws them, and the game caption, all cached there, so nothing is rendered per frame but blits (an item changing size
// is its selected-size surface scaled, as on the row). The Backdrop picture (carousel_picture.c) is the row's own,
// drawn under the body before RowView_render (RowView_renderPicture).
// As on the row, the Consoles stack and a game list's stacks are drawn as GPU sprites (RowView_beginSprites: the
// same cached surfaces handed to the GPU, the edge fade as black strips, or over the picture the compositor's fade),
// so a slide draws nothing into the screen's body; under a context menu they are drawn the software way.

#include "ui_contextmenu.h"
#include "stackview.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_ease.h"
#include "ui_fade.h"
#include "ui_message.h"

#include "carousel_draw.h"
#include "gamelist.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "menutabs.h"
#include "rowview.h"
#include "rowview_shared.h"
#include "stack_model.h"
#include "controller_art_model.h"
#include "ui_layout_profile.h"
#include "ui_scroll_fade.h"

#include <math.h>
#include <string.h>

#define SCALE_EPS 0.004f	 // an item this close to its neighbour size is drawn 1:1 from that size's surface
#define STACK_PREFETCH_NEW 2 // a game stack's items a step may bring into view, made ahead each way

// The stack's position (items): eases from pos_from to pos_to (STACK_SLIDE_MS, UI_easeStandard).
static float pos_from = 0, pos_to = 0;
static Tween slide_tw;
static bool slide_retargeted = false; // the slide began while another ran (a held D-pad's repeats)
// What the position belongs to: a change of any snaps it (the Directory serial and the tab generation, not the list).
static unsigned seen_top = 0; // 0 = none (forgotten)
static unsigned seen_gen = 0;
static int seen_n = -1, seen_screen_w = 0, seen_scale = 0, seen_kind = -1;
static CarLit lit; // a card stack's: which card is lit, easing as the selection moves

// FIXED_SCALE in hundredths: a key that tells 2.25 from 2.5 (an (int) cast truncates both to 2)
static int scaleKey(void) {
	return (int)lroundf(FIXED_SCALE * 100.0f);
}

///////////////////////////////////////
// Timing

static float slideProgress(void) {
	if (!slide_tw.active)
		return 1.0f;
	Uint32 elapsed = SDL_GetTicks() - slide_tw.start;
	return elapsed >= STACK_SLIDE_MS ? 1.0f : (float)elapsed / (float)STACK_SLIDE_MS;
}

static float currentPos(void) {
	if (!slide_tw.active)
		return pos_to;
	return pos_from + (pos_to - pos_from) * UI_easeStandard(slideProgress());
}

///////////////////////////////////////
// What the stack shows

// Only the Consoles tab and the game lists stand on end (StackView_active): Collections and Tools never turn.
static StackKind currentKind(void) {
	if (GameList_lookTab() >= 0) // the root tab, or a hidden tab's list pushed over it
		return STACK_MAIN_CONSOLES;
	return GameList_currentStyle() == MENU_STYLE_CAROUSEL ? STACK_GAME_CAROUSEL : STACK_GAME_BACKDROP;
}

// The game lists' stacks: at one side with the caption beside them (Consoles centres its slots, captionless).
static bool gameStack(StackKind k) {
	return k == STACK_GAME_BACKDROP || k == STACK_GAME_CAROUSEL;
}

// The frame's geometry: the stack's sizes (dp), and for rowview's slots their px sizes and the selection's centre.
typedef struct {
	StackKind kind;
	StackSizes ss;
	StackGeom gg; // a game list's stack (dp)
	RowGeo g;
	int body_top, body_h; // px
	int vis_top, vis_h;	  // px: the body grown into a hidden page title's row and hint bar, where the items still show
	int cap_x, cap_w;	  // a game list's caption column (px)
	bool right;			  // Vertical alignment Right (a game list): mirrored, the caption's text against the stack
	float body_h_dp, sel_y_dp;
	float line_h;		// Consoles: the count's line at full size (dp, measured), the room under each logo
	float reach;		// a game list's: steps out its items show (Stack_steps), at the frame's position
	const float* cut_h; // a cut-out stack's drawn heights at full size per index (dp; RowView_stackCutHeights), else NULL
} StackGeo;

// Prefetch (StackView_prefetchStep) works for the last frame's stack: its geometry and selection, armed by each render
// and disarmed once everything ahead is built (or the stack stops drawing). It runs between frames, never forcing one.
static struct {
	bool armed;
	StackGeo sg;
	int n, sel;
} pf;

// A game list's stack by its Art type: the cards, a Wheel's or a Mix's slot, or the box art's.
static StackGeom gameGeom(StackKind kind, float body_w, float box, bool right) {
	int art = CFG_getCarouselArt();
	if (kind == STACK_GAME_CAROUSEL)
		return Stack_carouselGeom(body_w, box, STACK_GUTTER_DP, Car_cardAspect(art), right);
	if (art == CAROUSEL_ART_WHEEL)
		return Stack_wheelGeom(body_w, box, STACK_GUTTER_DP, right);
	return Stack_boxGeom(body_w, box, STACK_GUTTER_DP, art == CAROUSEL_ART_MIX, right);
}

static void computeGeo(SDL_Surface* screen, StackKind kind, StackGeo* sg) {
	float pd = pxPerDp();
	int bar = barPx();
	memset(sg, 0, sizeof(*sg));
	sg->kind = kind;
	sg->body_top = bar;
	sg->body_h = screen->h - 2 * bar;
	sg->vis_top = MenuTabs_topRowKept() ? bar : 0;
	sg->vis_h = (MenuTabs_bottomBar() ? screen->h - bar : screen->h) - sg->vis_top;
	sg->body_h_dp = sg->body_h / pd;
	sg->reach = STACK_HIDE_D;
	if (gameStack(kind)) { // the selection on the body's middle, the caption beside it
		float body_w = screen->w / pd;
		sg->right = CFG_getGameListVAlign() == MENU_VALIGN_RIGHT;
		sg->gg = gameGeom(kind, body_w, sg->body_h_dp, sg->right);
		sg->ss = (StackSizes){sg->gg.w, sg->gg.h, sg->gg.scale, sg->gg.gap, 0};
		sg->sel_y_dp = Stack_selectionY(sg->body_h_dp, 0);
		RowView_gameStackGeo(kind == STACK_GAME_BACKDROP, sg->gg.w, sg->gg.h, sg->gg.scale, sg->gg.gap, &sg->g);
		sg->g.cx = Stack_round(sg->gg.cx * pd);
		sg->g.cy = sg->body_top + Stack_round(sg->sel_y_dp * pd);
		sg->cap_x = Stack_round(sg->gg.cap_x * pd);
		sg->cap_w = Stack_round((body_w - sg->gg.cap_right) * pd) - sg->cap_x;
		return;
	}
	// the horizontal row's logo slot on this body, so a console, its name and its pad are the same size either way
	float body_w = screen->w / pd;
	bool small = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).small_screen;
	float k = Cut_menuRow(CUT_MENU_LOGO, sg->body_h_dp, body_w, small).k; // the slot's content scale, as the row's
	sg->line_h = CarDraw_lineH(CUT_COUNT_DP, false);
	sg->ss = Stack_consoleSizes(sg->body_h_dp, body_w, small, sg->line_h);
	sg->sel_y_dp = Stack_selectionY(sg->body_h_dp, sg->ss.cap);

	RowGeo* g = &sg->g;
	g->kind = ROW_BACKDROP_LOGO;
	g->cap = CAP_NONE;
	g->vertical = true;
	g->sz = (CarGeom){sg->ss.item_w, sg->ss.item_h, sg->ss.scale, sg->ss.gap, 1.0f};
	g->cx = screen->w / 2;
	g->cy = sg->body_top + Stack_round(sg->sel_y_dp * pd);
	g->full_w = Stack_round(sg->ss.item_w * pd);
	g->full_h = Stack_round(sg->ss.item_h * pd);
	g->side_w = Stack_round(sg->ss.item_w * sg->ss.scale * pd);
	g->side_h = Stack_round(sg->ss.item_h * sg->ss.scale * pd);
	g->k = k;
}

///////////////////////////////////////
// A game list's stack: its items' places
//
// Cards are one size, placed as Stack_item steps them; cut-outs are each their picture fitted whole in the slot,
// spaced by their drawn heights (the gap between the edges the eye sees, Cut_dx on Y), so a short wheel sits closer.

static CarGeom cutGeom(const StackGeo* sg) { // the cut-out row's spacing stood on end: no taper
	return (CarGeom){sg->ss.item_h, sg->ss.item_w, sg->ss.scale, sg->ss.gap, 1.0f};
}

typedef struct {
	const StackGeo* sg;
	int n;
	float pos;
} GameAt;

// Item i's centre from the selection's (dp), any index: a cut-out by the drawn heights, else (and past either end) by
// the slot.
static float gameDy(int i, void* ctx) {
	const GameAt* at = ctx;
	if (at->sg->cut_h && i >= 0 && i < at->n) {
		CarGeom cg = cutGeom(at->sg);
		return Cut_dx(&cg, i, at->pos, at->sg->cut_h, at->n);
	}
	return Stack_item(&at->sg->ss, (float)i, at->pos).dy;
}

// Item i's half height as drawn at its scale (dp).
static float gameHalf(const StackGeo* sg, int i, float pos, int n) {
	float h = sg->cut_h && i >= 0 && i < n ? sg->cut_h[i] : sg->ss.item_h;
	return h * Stack_item(&sg->ss, (float)i, pos).scale / 2;
}

// The visible area (dp from the body's top): the body grown into a hidden title row and hint bar.
static void visibleArea(const StackGeo* sg, float* top, float* bottom) {
	float pd = pxPerDp();
	*top = (sg->vis_top - sg->body_top) / pd;
	*bottom = (sg->vis_top + sg->vis_h - sg->body_top) / pd;
}

static void gameReach(StackGeo* sg, int n, float pos) {
	float top, bottom;
	visibleArea(sg, &top, &bottom);
	GameAt at = {sg, n, pos};
	sg->reach = Stack_steps(&sg->ss, n, pos, sg->sel_y_dp, top, bottom, gameDy, &at);
}

// The items within reach of pos with any of them in the visible area (last < first: none).
static void gameRange(const StackGeo* sg, int n, float pos, int* first, int* last) {
	float top, bottom;
	visibleArea(sg, &top, &bottom);
	GameAt at = {sg, n, pos};
	Car_window(pos, n, sg->reach, first, last);
	for (int end = 0; end < 2; end++) {
		while (*first <= *last) {
			int i = end == 0 ? *first : *last;
			float cy = sg->sel_y_dp + gameDy(i, &at), half = gameHalf(sg, i, pos, n);
			if (cy + half > top && cy - half < bottom)
				break;
			if (end == 0)
				(*first)++;
			else
				(*last)--;
		}
	}
}

// The frame's places at pos: a cut-out stack's heights (the pictures in view asked for first, so a shape that became
// known places them this frame), the reach and the items in view.
static void gameLayout(StackGeo* sg, int n, float pos, int* first, int* last) {
	sg->cut_h = sg->kind == STACK_GAME_BACKDROP ? RowView_stackCutHeights(&sg->g, n, 0, -1) : NULL;
	gameReach(sg, n, pos);
	gameRange(sg, n, pos, first, last);
	if (sg->kind != STACK_GAME_BACKDROP)
		return;
	sg->cut_h = RowView_stackCutHeights(&sg->g, n, *first, *last);
	gameReach(sg, n, pos);
	gameRange(sg, n, pos, first, last);
}

///////////////////////////////////////
// The Consoles stack: its items' places
//
// Each console is placed by what it draws (Stack_reachDy): its logo as drawn in the slot and its count under it, and
// the selection's pad when that reaches further, so the gap is the same from every count to the next logo.

#define CONSOLE_REACH_SPAN (2 * (STACK_MAX_STEPS + 2) + 1) // a frame's window around floor(pos), and the steps' probes

// The stack at pos: each console's reach worked out once (Stack_reachDy reads every reach between an item and the
// selection, for every item a frame).
typedef struct {
	const StackGeo* sg;
	int n, lo; // reach[i - lo]
	float pos;
	bool known[CONSOLE_REACH_SPAN];
	StackReach reach[CONSOLE_REACH_SPAN];
} ConsoleAt;

static void consoleAtInit(ConsoleAt* at, const StackGeo* sg, int n, float pos) {
	memset(at->known, 0, sizeof(at->known));
	at->sg = sg;
	at->n = n;
	at->pos = pos;
	at->lo = (int)floorf(pos) - (STACK_MAX_STEPS + 2);
}

// Console i's reach: its logo's height as drawn from its decoded shape (half the slot while that is unknown), a
// logo-less console's slot, then its pad as drawn in the pad box when it has one.
static StackReach consoleReachOf(const StackGeo* sg, int i) {
	Entry* e = top->entries->items[i];
	TileKind k = RowView_kindFor(i, e);
	float aspect = RowView_logoAspect(e, k);
	StackReach r = aspect < 0 ? Stack_slotReach(sg->ss.item_h)
							  : Stack_logoReach(Cut_logoDrawnH(sg->ss.item_w, sg->ss.item_h, aspect), sg->line_h);
	const PadTableRow* row = Pad_row(RowView_padId(e, k));
	if (row) {
		CutPadBox box = Cut_padBox(sg->ss.item_h);
		r = Stack_withPad(r, Pad_fit(row->aspect, box.w, box.h).h);
	}
	return r;
}

static StackReach consoleReach(int i, void* ctx) {
	ConsoleAt* at = ctx;
	int j = i - at->lo;
	if (j < 0 || j >= CONSOLE_REACH_SPAN)
		return consoleReachOf(at->sg, i);
	if (!at->known[j]) {
		at->reach[j] = consoleReachOf(at->sg, i);
		at->known[j] = true;
	}
	return at->reach[j];
}

// Item i's centre from the selection's (dp), any index: placed by the reaches, past either end by the slot.
static float consoleDy(int i, void* ctx) {
	ConsoleAt* at = ctx;
	if (i >= 0 && i < at->n)
		return Stack_reachDy(i, at->pos, at->n, &at->sg->ss, consoleReach, ctx);
	return Stack_item(&at->sg->ss, (float)i, at->pos).dy;
}

// Console i: its centre and its size (Stack_item's).
static StackItem consoleItem(ConsoleAt* at, int i) {
	StackItem it = Stack_item(&at->sg->ss, (float)i, at->pos);
	it.dy = consoleDy(i, at);
	return it;
}

// The items within the stack's reach (Stack_steps) with any of what they draw in the visible area (last < first: none).
static void consoleRange(ConsoleAt* at, int* first, int* last) {
	const StackGeo* sg = at->sg;
	float top, bottom;
	visibleArea(sg, &top, &bottom);
	float reach = Stack_steps(&sg->ss, at->n, at->pos, sg->sel_y_dp, top, bottom, consoleDy, at);
	Car_window(at->pos, at->n, reach, first, last);
	for (int end = 0; end < 2; end++) {
		while (*first <= *last) {
			int i = end == 0 ? *first : *last;
			float cy = sg->sel_y_dp + consoleDy(i, at), scale = Stack_item(&sg->ss, (float)i, at->pos).scale;
			StackReach r = consoleReach(i, at);
			if (cy + Stack_reachDown(&r, scale) > top && cy - Stack_reachUp(&r, scale) < bottom)
				break;
			if (end == 0)
				(*first)++;
			else
				(*last)--;
		}
	}
}

// An item's centre on screen (px).
static int itemCy(const StackGeo* sg, const StackItem* it) {
	return sg->body_top + Stack_round((sg->sel_y_dp + it->dy) * pxPerDp());
}

///////////////////////////////////////
// Drawing

// A frameless slot from its two rest-size surfaces: the neighbour's 1:1 at that size, else the selected one's scaled,
// at alpha. The selection's (selected) is given its texture whatever the frame's upload cap.
static void drawItem(SDL_Surface* screen, const StackGeo* sg, Entry* e, TileKind kind, const StackItem* it, float alpha,
					 bool selected) {
	int cy = itemCy(sg, it);
	Uint8 a = (Uint8)(alpha * 255.0f + 0.5f);
	if (a == 0)
		return;
	RowView_setMarkLit(kind, it->d);															   // the mark in the Main color as it reaches the selection
	if (!RowView_drawConsoleLogo(screen, &sg->g, e, kind, sg->g.cx, cy, it->scale, a, selected)) { // else a GPU sprite
		if (!ContextMenu_isOpen())																   // GPU sprites (every frameless stack): the full surface, scaled by the GPU
			RowView_blitItem(screen, RowView_slotItem(&sg->g, e, kind, false), sg->g.cx, cy, it->scale, a, selected);
		else if (fabsf(it->scale - sg->ss.scale) < SCALE_EPS)
			RowView_blitItem(screen, RowView_slotItem(&sg->g, e, kind, true), sg->g.cx, cy, 1.0f, a, selected);
		else
			RowView_blitItem(screen, RowView_slotItem(&sg->g, e, kind, false), sg->g.cx, cy, it->scale, a, selected);
	}
	RowView_setMarkLit(kind, -1.0f);
}

// The 20 dp fade to the black ground at the visible area's top and bottom, row by row. Across the screen's whole width
// at the body's edges (a game list's caption fades with its items); grown into a hidden page title's row or hint bar,
// only across the stack's column, so it never dims the status group. Over the Backdrop picture the items fade into it
// instead (pictureFadeBegin).
typedef struct {
	int band;
	SDL_Rect where[2]; // top, bottom
} EdgeFade;

static EdgeFade edgeFadeGeo(SDL_Surface* screen, const StackGeo* sg) {
	EdgeFade f;
	float pd = pxPerDp();
	f.band = (int)ceilf(STACK_EDGE_FADE_DP * pd);
	if (f.band > sg->vis_h / 2)
		f.band = sg->vis_h / 2;
	int half = sg->g.full_w / 2 + NX_DP(16);
	int col_x = sg->g.cx - half < 0 ? 0 : sg->g.cx - half;
	int col_w = (sg->g.cx + half > screen->w ? screen->w : sg->g.cx + half) - col_x;
	bool top_grown = sg->vis_top<sg->body_top, bottom_grown = sg->vis_top + sg->vis_h> sg->body_top + sg->body_h;
	f.where[0] = (SDL_Rect){top_grown ? col_x : 0, sg->vis_top, top_grown ? col_w : screen->w, f.band};
	f.where[1] = (SDL_Rect){bottom_grown ? col_x : 0, sg->vis_top + sg->vis_h - f.band, bottom_grown ? col_w : screen->w,
							f.band};
	return f;
}

// The fade to black over f's bands of a visible area vis_h px tall from vis_top: into the screen, or as GPU sprites
// (sprite mode) at the same per-row alpha, a 1-px-wide strip per edge stretched across its width, made once per band
// and visible height.
static void fadeToBlack(SDL_Surface* screen, const EdgeFade* f, int vis_top, int vis_h, bool sprites) {
	static SDL_Surface* strips[2]; // top, bottom
	static int strip_band = -1, strip_vis = -1;
	float pd = pxPerDp();
	if (!sprites) {
		for (int r = 0; r < f->band; r++) {
			float a = Stack_edgeAlpha((r + 0.5f) / pd, vis_h / pd, STACK_EDGE_FADE_DP);
			Uint8 dim = (Uint8)((1.0f - a) * 255.0f + 0.5f);
			if (dim == 0)
				continue;
			UI_dimRect(screen, &(SDL_Rect){f->where[0].x, f->where[0].y + r, f->where[0].w, 1}, dim);
			UI_dimRect(screen, &(SDL_Rect){f->where[1].x, f->where[1].y + f->band - 1 - r, f->where[1].w, 1}, dim);
		}
		return;
	}
	if (f->band <= 0)
		return;
	if (f->band != strip_band || vis_h != strip_vis) {
		for (int k = 0; k < 2; k++) {
			GFX_freeSurfaceAndTexture(strips[k]);
			strips[k] = SDL_CreateRGBSurfaceWithFormat(0, 1, f->band, 32, SDL_PIXELFORMAT_ARGB8888);
		}
		if (!strips[0] || !strips[1]) { // out of memory: neither (a later frame tries again), never one unfilled
			for (int k = 0; k < 2; k++) {
				GFX_freeSurfaceAndTexture(strips[k]);
				strips[k] = NULL;
			}
			strip_band = strip_vis = -1;
			return;
		}
		strip_band = f->band, strip_vis = vis_h;
		for (int r = 0; r < f->band; r++) {
			float a = Stack_edgeAlpha((r + 0.5f) / pd, vis_h / pd, STACK_EDGE_FADE_DP);
			Uint32 dim = (Uint32)((1.0f - a) * 255.0f + 0.5f);
			*((Uint32*)((Uint8*)strips[0]->pixels + r * strips[0]->pitch)) = dim << 24;
			*((Uint32*)((Uint8*)strips[1]->pixels + (f->band - 1 - r) * strips[1]->pitch)) = dim << 24;
		}
	}
	SDL_Rect clip = {0, vis_top, screen->w, vis_h};
	for (int k = 0; k < 2; k++) {
		SDL_Texture* t = strips[k] ? PLAT_textureForSurface(strips[k]) : NULL;
		if (t)
			PLAT_spriteAdd(t, NULL, &f->where[k], 255, &clip);
	}
}

// The game stack's fade to the black ground (none over the picture: pictureFadeBegin).
static void edgeFade(SDL_Surface* screen, const StackGeo* sg, bool sprites) {
	if (RowView_hasPicture())
		return;
	EdgeFade f = edgeFadeGeo(screen, sg);
	fadeToBlack(screen, &f, sg->vis_top, sg->vis_h, sprites);
}

// Over the Backdrop picture the items and caption fade into the picture's own pixels at the visible area's top and
// bottom, as a mask over them would. As GPU sprites the compositor fades the sprites added between
// PLAT_spriteFadeBegin and End; drawn into the screen, the bands' rows as the picture left them are set aside before
// the stack draws and lerped back toward after it, by what the fade leaves of each row.
static struct {
	SDL_Surface* rows[2]; // top, bottom: the bands' rows before the stack (CPU)
	EdgeFade f;
	bool on, sprites;
} pic_fade;

static void fadeIntoBegin(SDL_Surface* screen, const EdgeFade* f, bool sprites) {
	pic_fade.on = false;
	pic_fade.f = *f;
	pic_fade.sprites = sprites;
	if (pic_fade.f.band <= 0)
		return;
	if (sprites) {
		PLAT_spriteFadeBegin();
		pic_fade.on = true;
		return;
	}
	if (screen->format->BytesPerPixel != 4)
		return;
	for (int k = 0; k < 2; k++) {
		SDL_Rect r = pic_fade.f.where[k];
		SDL_Surface* s = pic_fade.rows[k];
		if (!s || s->w != r.w || s->h != r.h || s->format->format != screen->format->format) {
			SDL_FreeSurface(s);
			s = pic_fade.rows[k] = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, screen->format->format);
			if (!s)
				return;
			SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
		}
		for (int y = 0; y < r.h; y++)
			memcpy((Uint8*)s->pixels + y * s->pitch, (Uint8*)screen->pixels + (r.y + y) * screen->pitch + r.x * 4,
				   (size_t)r.w * 4);
	}
	pic_fade.on = true;
}

static void pictureFadeBegin(SDL_Surface* screen, const StackGeo* sg, bool sprites) {
	pic_fade.on = false;
	if (!RowView_hasPicture())
		return;
	EdgeFade f = edgeFadeGeo(screen, sg);
	f.where[0].x = f.where[1].x = 0; // the items fade alone, so across the whole width
	f.where[0].w = f.where[1].w = screen->w;
	fadeIntoBegin(screen, &f, sprites);
}

static void pictureFadeEnd(SDL_Surface* screen) {
	if (!pic_fade.on)
		return;
	pic_fade.on = false;
	const EdgeFade* f = &pic_fade.f;
	if (pic_fade.sprites) {
		PLAT_spriteFadeEnd(f->where[0].y, f->band, f->where[1].y + f->band, f->band, UI_FADE_SMOOTH);
		return;
	}
	for (int k = 0; k < 2; k++) {
		for (int r = 0; r < f->band; r++) {
			int keep = UI_scrollFadeKeep(k == 0 ? r : f->band - 1 - r, f->band, UI_FADE_SMOOTH);
			if (keep < 255)
				UI_blitOpaque(pic_fade.rows[k], NULL, 0, r, f->where[k].w, 1, screen, f->where[k].x, f->where[k].y + r,
							  255 - keep);
		}
	}
}

// A list, tab, screen size, scale or kind change (or a forgotten list): start over with the stack snapped.
static bool syncList(SDL_Surface* screen, int n, int lastScreen, StackKind kind) {
	bool changed = seen_top == 0 || top->serial != seen_top || MenuTabs_generation() != seen_gen || n != seen_n ||
				   screen->w != seen_screen_w || scaleKey() != seen_scale || (int)kind != seen_kind ||
				   lastScreen != SCREEN_GAMELIST;
	if (!changed)
		return false;
	seen_top = top->serial;
	seen_gen = MenuTabs_generation();
	seen_n = n;
	seen_screen_w = screen->w;
	seen_scale = scaleKey();
	seen_kind = (int)kind;
	return true;
}

// A game stack's next step either way, made ahead: the selection's own caption when an older one stood in, the
// neighbours' captions (the next step shows one at once, and composing it in that frame made it late), the neighbours,
// then the items a step brings into view. Builds until done or the deadline; true when it stopped with more.
static bool prefetchGame(StackGeo* sg, int n, int sel, Uint32 deadline) {
	bool skipped = false;
	if (RowView_captionStale() && sel >= 0 && sel < n) {
		if (!RowView_jobFits(deadline, PF_JOB_CAPTION))
			return true;
		Entry* e = top->entries->items[sel];
		bool done = RowView_prefetchSideCaption(&sg->g, e, RowView_kindFor(sel, e), sg->cap_w, sg->right, deadline);
		RowView_captionRefreshed();
		if (!done)
			return true;
	}
	for (int di = 1; di >= -1; di -= 2) {
		int i = sel + di;
		if (i < 0 || i >= n)
			continue;
		if (!RowView_jobFits(deadline, PF_JOB_CAPTION)) {
			skipped = true; // the items still get their turn: the caption waits for a roomier frame
			break;
		}
		Entry* e = top->entries->items[i];
		if (!RowView_prefetchSideCaption(&sg->g, e, RowView_kindFor(i, e), sg->cap_w, sg->right, deadline)) {
			skipped = true;
			break;
		}
	}
	// the shapes as known now (no picture asked for: a step's own frame asks for what it shows)
	sg->cut_h = sg->kind == STACK_GAME_BACKDROP ? RowView_stackCutHeights(&sg->g, n, 0, -1) : NULL;
	int first, last;
	gameReach(sg, n, (float)sel);
	gameRange(sg, n, (float)sel, &first, &last);
	int jobs[2 + 2 * STACK_PREFETCH_NEW], count = 0;
	jobs[count++] = sel + 1;
	jobs[count++] = sel - 1;
	for (int dir = 1; dir >= -1; dir -= 2) { // what a step that way brings in past the stack's end in view
		int f, l;
		float at = (float)(sel + dir);
		gameReach(sg, n, at);
		gameRange(sg, n, at, &f, &l);
		for (int k = 0; k < STACK_PREFETCH_NEW; k++) {
			int i = dir > 0 ? last + 1 + k : first - 1 - k;
			if (dir > 0 ? i <= l : i >= f)
				jobs[count++] = i;
		}
	}
	for (int j = 0; j < count; j++) {
		int i = jobs[j];
		if (i < 0 || i >= n)
			continue;
		if (!RowView_jobFits(deadline, PF_JOB_ITEM))
			return true;
		Uint32 t0 = SDL_GetTicks();
		RowView_prefetchStackItem(&sg->g, i);
		RowView_jobDone(PF_JOB_ITEM, t0);
	}
	return skipped;
}

// What the Consoles stack's next step either way draws first: the neighbours at the selected size (they grow into the
// selection), and at a neighbour's size the items that step brings into the body. Builds until done or the deadline;
// true when it stopped with more.
static bool prefetchItems(const StackGeo* sg, int n, int sel, Uint32 deadline) {
	static const struct {
		int di;
		bool side;
	} jobs[] = {{1, false}, {-1, false}, {2, true}, {-2, true}, {3, true}, {-3, true}, {4, true}, {-4, true}};
	if (RowView_pastDeadline(deadline)) // the ranges below ask for logos' shapes, which can take a decoded logo
		return true;
	int f[2], l[2]; // the items in view a step up (0) and a step down (1)
	for (int dir = 0; dir < 2; dir++) {
		ConsoleAt at;
		consoleAtInit(&at, sg, n, (float)(sel + (dir ? 1 : -1)));
		consoleRange(&at, &f[dir], &l[dir]);
	}
	for (size_t j = 0; j < sizeof(jobs) / sizeof(jobs[0]); j++) {
		int i = sel + jobs[j].di, dir = jobs[j].di > 0;
		if (i < 0 || i >= n)
			continue;
		if (jobs[j].side && (i < f[dir] || i > l[dir]))
			continue;
		if (!RowView_jobFits(deadline, PF_JOB_ITEM))
			return true;
		Uint32 t0 = SDL_GetTicks();
		Entry* e = top->entries->items[i];
		RowView_prefetchItem(&sg->g, e, RowView_kindFor(i, e), jobs[j].side);
		RowView_jobDone(PF_JOB_ITEM, t0);
	}
	// the neighbours' controllers, which show as soon as a step starts
	CutPadBox box = Cut_padBox(sg->ss.item_h);
	float pd = pxPerDp();
	for (int di = -1; di <= 1; di += 2) {
		int i = sel + di;
		if (i < 0 || i >= n)
			continue;
		if (RowView_pastDeadline(deadline))
			return true;
		Entry* e = top->entries->items[i];
		RowView_prefetchPad(e, RowView_kindFor(i, e), Stack_round(box.w * pd), Stack_round(box.h * pd));
	}
	return false;
}

#define GAME_ORDER_MAX (2 * (STACK_MAX_STEPS + 1) + 1) // a stack's window: reach is at most STACK_MAX_STEPS + 1

// A game list's stack at pos: its items far to near (the selection lands on top) and its caption beside the
// selection, fading at the visible area's top and bottom into the picture or the black ground.
static void drawGameStack(SDL_Surface* screen, StackGeo* sg, int n, int sel, float pos, bool snap, bool sprites) {
	int first, last;
	gameLayout(sg, n, pos, &first, &last);
	CarLit_select(&lit, sel, snap);
	pictureFadeBegin(screen, sg, sprites);
	int order[GAME_ORDER_MAX];
	int count = Car_farToNear(pos, first, last, order, GAME_ORDER_MAX);
	bool greys = Car_unselectedGreys(CFG_getUnselectedArt(), true); // a game list's stack always holds the selection
	float pd = pxPerDp();
	GameAt at = {sg, n, pos};
	for (int j = 0; j < count; j++) {
		int i = order[j];
		float d = (float)i - pos;
		float scale = Stack_item(&sg->ss, (float)i, pos).scale;
		float cy = sg->body_top + (sg->sel_y_dp + gameDy(i, &at)) * pd;
		if (sg->kind == STACK_GAME_BACKDROP) {
			float a = Cut_alpha(d, sg->reach);
			if (a > 0)
				RowView_drawStackCut(screen, &sg->g, i, sg->g.cx, Stack_round(cy), scale, a,
									 greys ? Cut_saturation(d) : 1.0f, i == sel);
			continue;
		}
		float a = Stack_cardAlpha(d, sg->reach);
		if (!(a > 0))
			continue;
		float w = sg->ss.item_w * scale * pd, h = sg->ss.item_h * scale * pd;
		SDL_Rect r = {Stack_round(sg->g.cx - w / 2), Stack_round(cy - h / 2), (int)(w + 0.5f), (int)(h + 0.5f)};
		Entry* e = top->entries->items[i];
		RowView_drawStackCard(screen, &sg->g, e, RowView_kindFor(i, e), r, CarLit_of(&lit, i), a, i == sel);
	}
	// the caption beside the selection (its game info asked for last: GameInfo's queue keeps the latest)
	Entry* e = top->entries->items[sel];
	RowView_drawSideCaption(screen, &sg->g, e, RowView_kindFor(sel, e), sg->cap_x, sg->cap_w, sg->g.cy, sg->body_top,
							sg->body_h, sg->right);
	pictureFadeEnd(screen);
	edgeFade(screen, sg, sprites);
}

bool StackView_active(void) {
	// the Consoles Carousel, or a game list's Carousel or Backdrop (RowView_active: the style), stood on end; the Tools
	// listing is the Tools tab's row, which never turns
	return top && stack && RowView_active() && GameList_currentOrientation() == MENU_ORIENT_VERTICAL &&
		   !RowView_toolSlotList();
}

// The Consoles stack at pos: its items far to near, each with the controller under the focused logo and its count,
// then the edge fade.
static void drawMainStack(SDL_Surface* screen, const StackGeo* sg, int n, int sel, float pos, bool sprites) {
	ConsoleAt at;
	consoleAtInit(&at, sg, n, pos);
	int first, last;
	consoleRange(&at, &first, &last);
	// far to near (the largest d first), so the nearer item lands on top where a pad reaches a neighbour
	int order[GAME_ORDER_MAX];
	int count = Car_farToNear(pos, first, last, order, GAME_ORDER_MAX);
	float pd = pxPerDp();
	CutPadBox box = Cut_padBox(sg->ss.item_h);
	int pad_w = Stack_round(box.w * pd), pad_h = Stack_round(box.h * pd);
	for (int j = 0; j < count; j++) {
		int i = order[j];
		StackItem it = consoleItem(&at, i);
		float alpha = Cut_menuAlpha((float)i - pos); // the main menu's side fade
		if (!it.visible || !(alpha > 0))
			continue;
		Entry* e = top->entries->items[i];
		TileKind k = RowView_kindFor(i, e);
		int cy = itemCy(sg, &it);
		if (it.d < 1.0f) { // the focused console's controller, centred on its logo and count, scaled with them
			StackReach r = consoleReach(i, &at);
			RowView_drawPad(screen, e, k, pad_w, pad_h, sg->g.cx, cy + Stack_round(Stack_padDy(&r) * it.scale * pd),
							it.scale, it.d, alpha);
		}
		drawItem(screen, sg, e, k, &it, alpha, i == sel);
		RowView_drawItemCount(screen, &sg->g, e, k, sg->g.cx, cy, it.scale, alpha, i == sel);
	}
	edgeFade(screen, sg, sprites);
}

void StackView_render(SDL_Surface* screen, int lastScreen) {
	pf.armed = false;
	if (!screen || !top)
		return;
	StackKind kind = currentKind();
	int n = top->entries->count;
	RowView_syncKinds(n);
	bool snap = syncList(screen, n, lastScreen, kind);
	if (n <= 0 || screen->h - 2 * barPx() <= 0) {
		slide_tw.active = false;
		pos_from = pos_to = 0;
		UI_renderCenteredMessage(screen, GameList_emptyText());
		return;
	}

	int sel = View_selectedIndex(n);
	// the slide toward the selection, retargeted from where the stack is now
	if (snap || !animationsOn()) {
		pos_from = pos_to = (float)sel;
		slide_tw.active = false;
	} else if ((float)sel != pos_to) {
		slide_retargeted = slideProgress() < 1.0f;
		pos_from = currentPos();
		pos_to = (float)sel;
		slide_tw.active = true;
		slide_tw.start = SDL_GetTicks();
	}
	float pos = currentPos();

	StackGeo sg;
	computeGeo(screen, kind, &sg);
	if (kind == STACK_MAIN_CONSOLES) {
		CutPadBox box = Cut_padBox(sg.ss.item_h);
		float pd = pxPerDp();
		RowView_warmConsoleArt(sg.g.full_w, sg.g.full_h, Stack_round(box.w * pd), Stack_round(box.h * pd), sel);
	}

	SDL_Rect prev_clip;
	SDL_GetClipRect(screen, &prev_clip);
	SDL_SetClipRect(screen, &(SDL_Rect){0, sg.vis_top, screen->w, sg.vis_h});

	// Consoles and a game list's Carousel and Backdrop: the pictures, counts, caption and edge fade
	// go to the GPU (RowView_beginSprites), the screen's body stays as RowView_render left it (not under a context menu:
	// it draws over the body on the screen, under the sprites)
	bool sprites = (!gameStack(kind) && !ContextMenu_isOpen()) || (gameStack(kind) && RowView_gameSprites());
	RowView_beginSprites(sprites);

	if (gameStack(kind))
		drawGameStack(screen, &sg, n, sel, pos, snap, sprites);
	else
		drawMainStack(screen, &sg, n, sel, pos, sprites);
	RowView_beginSprites(false);
	SDL_SetClipRect(screen, &prev_clip);

	// what's ahead of this stack is built between frames (StackView_prefetchStep), for this geometry and selection
	pf.armed = true;
	pf.sg = sg;
	pf.n = n;
	pf.sel = sel;
}

bool StackView_prefetchStep(Uint32 deadline) {
	if (!pf.armed)
		return false;
	// the stack the geometry was worked out for is gone (a new list, tab, size, scale or kind not drawn yet, a moved
	// selection, or a forgotten stack): nothing until the next render re-arms it
	if (!StackView_active() || !screen || seen_top == 0 || top->serial != seen_top ||
		MenuTabs_generation() != seen_gen || top->entries->count != pf.n || screen->w != seen_screen_w ||
		scaleKey() != seen_scale || (int)currentKind() != seen_kind || View_selectedIndex(pf.n) != pf.sel) {
		pf.armed = false;
		return false;
	}
	// as the row's (RowView_prefetchStep): not while the picture is busy, nor through the first part of a single
	// step's slide; a held D-pad's retargeted slide builds for its target
	if (RowView_prefetchBlocked() || (slide_tw.active && !slide_retargeted && slideProgress() < PREFETCH_SLIDE_SHARE))
		return true;
	if (gameStack(pf.sg.kind) ? prefetchGame(&pf.sg, pf.n, pf.sel, deadline)
							  : prefetchItems(&pf.sg, pf.n, pf.sel, deadline))
		return true;
	pf.armed = false;
	return false;
}

///////////////////////////////////////
// Input

// The selection moves to i; the List window follows (the selection at its top, clamped), as the row keeps it.
static void selectItem(int i) {
	int n = top->entries->count;
	top->selected = i;
	ListWindow_selectAtTop(n, GameList_rowCount(), i, &top->start, &top->end);
}

bool StackView_handleInput(bool* dirty) {
	static const struct {
		int btn;
		StackKey key;
	} keys[] = {{BTN_UP, STACK_KEY_UP}, {BTN_DOWN, STACK_KEY_DOWN}, {BTN_LEFT, STACK_KEY_LEFT}, {BTN_RIGHT, STACK_KEY_RIGHT}};
	for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
		if (!PAD_justRepeated(keys[k].btn))
			continue;
		int n = top->entries->count;
		StackNav nav = Stack_navigate(n, n > 0 ? View_selectedIndex(n) : 0, keys[k].key, PAD_justPressed(keys[k].btn),
									  stack->count == 1);
		switch (nav.action) {
		case STACK_NAV_MOVE:
			selectItem(nav.sel);
			*dirty = true;
			break;
		case STACK_NAV_SWITCH_TAB:
			GameList_switchTab(nav.dir, dirty);
			break;
		case STACK_NAV_NONE:
			break; // a held key at an end, or LEFT/RIGHT held: still the stack's (the List's moves don't run)
		}
		return true;
	}
	return false;
}

bool StackView_animating(void) {
	bool sliding = slide_tw.active || CarLit_animating(&lit);
	if (sliding && SDL_GetTicks() - slide_tw.start >= STACK_SLIDE_MS) {
		slide_tw.active = false; // one settled frame as it clears
		pos_from = pos_to;
	}
	return sliding;
}

static struct {
	EdgeFade f;
	int top, h;
	bool picture, sprites;
} ext_fade;

void StackView_edgeFadeBegin(SDL_Surface* screen, int top, int h, bool picture, bool sprites) {
	EdgeFade f;
	f.band = (int)ceilf(STACK_EDGE_FADE_DP * pxPerDp());
	if (f.band > h / 2)
		f.band = h / 2;
	f.where[0] = (SDL_Rect){0, top, screen->w, f.band};
	f.where[1] = (SDL_Rect){0, top + h - f.band, screen->w, f.band};
	ext_fade.f = f;
	ext_fade.top = top, ext_fade.h = h;
	ext_fade.picture = picture, ext_fade.sprites = sprites;
	pic_fade.on = false;
	if (picture)
		fadeIntoBegin(screen, &f, sprites);
}

void StackView_edgeFadeEnd(SDL_Surface* screen) {
	if (ext_fade.picture)
		pictureFadeEnd(screen);
	else
		fadeToBlack(screen, &ext_fade.f, ext_fade.top, ext_fade.h, ext_fade.sprites);
}

void StackView_quit(void) {
	StackView_forget();
	for (int k = 0; k < 2; k++) {
		SDL_FreeSurface(pic_fade.rows[k]);
		pic_fade.rows[k] = NULL;
	}
}

void StackView_forget(void) {
	seen_top = 0;
	slide_tw.active = false;
	pos_from = pos_to;
	pf.armed = false;
}
