// A game list's cut-out row (the Carousel with a cut-out Art type: box art, wheels, Mix pictures fitted whole), placed
// by cutout_place.c: each picture's shape remembered per game so a list seen again keeps its places, the row laid out by
// those shapes, the pictures (or the placeholder case) drawn greying by their steps out, the side fades, the cut-outs
// made ahead, and the Vertical stack's cut-outs (stackview.c places them). The caption is rowview_cards.c's.

#include "rowview_internal.h"

#include "config.h"

#include "carousel_draw.h"
#include "carousel_place.h"
#include "cutout_place.h"
#include "homeart.h"
#include "launcher.h"
#include "menutabs.h"
#include "row_model.h"
#include "tiles.h"
#include "types.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

///////////////////////////////////////
// The cut-out row (a game list's Carousel with a cut-out Art type, Horizontal)
//
// Each game's box art (down its Art type's chain, HomeArt_boxart) fitted whole in the row's slot, spaced by its drawn
// width so the gaps seen are between the pictures' edges; a game without any, the placeholder case. The selection
// shows by its size: no item lights up. A picture's shape is known once it loads: until then its kind's usual one,
// remembered per game so a list seen again keeps its places.

#define CUT_MEMO_SLOTS 512 // games whose picture shape is remembered (by path and Art type)

static struct {
	float* aspect; // per index: its picture's width over its height; 0 until known (its kind's usual one)
	float* extent; // per index: its drawn size along the row this frame at full size (dp): a row's width, a vertical
				   // stack's height
	int cap, n, art;
	unsigned top, gen;
} cut;

static struct {
	Uint32 key; // 0: empty
	float aspect;
} cut_memo[CUT_MEMO_SLOTS];

static Uint32 cutMemoKey(int art, const char* path) {
	Uint32 k = View_fnvStr(2166136261u ^ ((Uint32)art * 16777619u), path);
	return k ? k : 1;
}

void cutFree(void) {
	free(cut.aspect);
	free(cut.extent);
	memset(&cut, 0, sizeof(cut));
}

// The per-index shapes for this list and Art type, from the remembered ones on first sight.
static bool cutSync(int n, int art) {
	if (cut.aspect && cut.top == top->serial && cut.gen == MenuTabs_generation() && cut.n == n && cut.art == art)
		return true;
	if (n > cut.cap) {
		float* a = realloc(cut.aspect, sizeof(float) * n);
		if (a)
			cut.aspect = a;
		float* x = a ? realloc(cut.extent, sizeof(float) * n) : NULL;
		if (x)
			cut.extent = x;
		if (!a || !x) {
			cutFree();
			return false;
		}
		cut.cap = n;
	}
	cut.top = top->serial;
	cut.gen = MenuTabs_generation();
	cut.n = n;
	cut.art = art;
	for (int i = 0; i < n; i++) {
		Uint32 k = cutMemoKey(art, ((Entry*)top->entries->items[i])->path);
		cut.aspect[i] = cut_memo[k % CUT_MEMO_SLOTS].key == k ? cut_memo[k % CUT_MEMO_SLOTS].aspect : 0;
	}
	return true;
}

// Item i's picture shape, now known.
static void cutKnown(const RowGeo* g, int i, Entry* e, float aspect) {
	if (!cut.aspect || i < 0 || i >= cut.n || !(aspect > 0) || cut.aspect[i] == aspect)
		return;
	cut.aspect[i] = aspect;
	Uint32 k = cutMemoKey(g->car.art, e->path);
	cut_memo[k % CUT_MEMO_SLOTS].key = k;
	cut_memo[k % CUT_MEMO_SLOTS].aspect = aspect;
}

static float cutAspect(const RowGeo* g, int i) {
	return cut.aspect && i >= 0 && i < cut.n && cut.aspect[i] > 0 ? cut.aspect[i] : g->car.aspect;
}

// Item i's size at full size (dp): its picture fitted whole in the slot (centred; the height the slot's), or its
// place of its own shape (left-anchored).
static void cutSize(const RowGeo* g, int i, float* w, float* h) {
	const CarRowGeo* c = &g->car;
	float a = cutAspect(g, i);
	if (c->left) {
		CarLeft_cutOutSize(&c->lp, a, w, h);
		return;
	}
	*w = Cut_drawnW(c->slot.g.w, c->slot.g.h, a);
	*h = c->slot.g.h;
}

float besideLeft(const RowGeo* g, int i) {
	if (!g->car.cut)
		return g->car.lp.caption_left;
	float w, h;
	cutSize(g, i, &w, &h);
	return CarLeft_cutOutCaptionLeft(&g->car.lp, w);
}

void computeCutGeo(SDL_Surface* screen, RowGeo* g) {
	CarRowGeo* c = carRowGeo(screen, g, ROW_BACKDROP_BOX);
	float box = c->box, body_w = screen->w / pxPerDp();
	c->cut = true;
	c->aspect = Cut_kindAspect(c->art);
	float w, h; // the room a picture is fitted into
	if (c->left) {
		c->lp = Cut_leftPlace(c->art, box, body_w, NX_EDGE_DP, c->name_h, c->row_h, c->over_h);
		w = c->lp.room_w, h = c->lp.sel_h;
	} else {
		// the line over the name is room kept in the caption's head, as the name's; the rows the Portrait cards keep
		float head = c->name_h + c->over_h;
		c->rows = Car_captionRowCount(box, body_w, CAR_ASPECT_PORTRAIT, head, c->row_h);
		c->slot = Cut_rowPlace(c->art, box, body_w, Car_captionH(head, c->row_h, c->rows),
							   Car_captionH(head, c->row_h, 1));
		w = c->slot.g.w, h = c->slot.g.h;
	}
	g->sz = (CarGeom){w, h, c->left ? c->lp.side : c->slot.g.scale, c->left ? CAR_LEFT_FIRST_GAP : c->slot.g.gap, 1.0f};
	g->full_w = dpToPx(w);
	g->full_h = dpToPx(h);
}

// Every item's drawn width at full size this frame, and the reach they give the row.
static void cutLayout(RowGeo* g, int n) {
	CarRowGeo* c = &g->car;
	float narrowest = c->lp.sel_w;
	for (int i = 0; i < n; i++) {
		float h;
		cutSize(g, i, &cut.extent[i], &h);
		narrowest = fminf(narrowest, cut.extent[i]);
	}
	c->reach = c->left ? CarLeft_cutOutReach(&c->lp, narrowest) : Cut_reach(&c->slot.g, cut.extent, n, g->cx / pxPerDp());
}

// Whether item i lies in view with the row at pos (any of its place inside the body's width, by the shapes laid out
// this frame): one past either edge is neither drawn nor asked for, so a row of narrow pictures, whose reach can run
// past what the box-art pool holds, doesn't evict the ones on screen.
static bool cutInView(const RowGeo* g, int i, float pos, int n) {
	const CarRowGeo* c = &g->car;
	if (!cut.extent || i < 0 || i >= n || n > cut.n)
		return false;
	if (c->left)
		return CarLeft_cutOutVisible(&c->lp, i, pos, cut.extent, n);
	float d = (float)i - pos;
	if (!(Cut_alpha(d, c->reach) > 0.0f))
		return false;
	float pd = pxPerDp(), body_w = 2 * g->cx / pd;
	float half = cut.extent[i] * Car_sideScale(&c->slot.g, fabsf(d)) / 2;
	float cx = g->cx / pd + Cut_dx(&c->slot.g, i, pos, cut.extent, n);
	return cx + half > 0 && cx - half < body_w;
}

// The first and last items in view with the row at pos (last < first: none).
void cutViewEnds(const RowGeo* g, float pos, int n, int* first, int* last) {
	Car_window(pos, n, g->car.reach, first, last);
	while (*first <= *last && !cutInView(g, *first, pos, n))
		(*first)++;
	while (*last >= *first && !cutInView(g, *last, pos, n))
		(*last)--;
}

// Item i's picture: its box art (READY, *drawn the kind found) or NULL (the placeholder case; *loading: none yet,
// nothing drawn). Its shape is noted as it becomes known.
static SDL_Surface* cutPicture(const RowGeo* g, int i, Entry* e, TileKind kind, unsigned* gen, int* ox, int* oy,
							   int* drawn, bool* loading) {
	*loading = false;
	*gen = 0;
	*ox = *oy = 0;
	*drawn = CAROUSEL_ART_BOX3D;
	SDL_Surface* s = NULL;
	HomeArtState st = kind == TILE_GAME ? HomeArt_boxart(e->path, g->car.art, g->full_w, g->full_h, &s, ox, oy)
										: HOMEART_NONE;
	if (st == HOMEART_READY && s) {
		*gen = HomeArt_lastGen();
		*drawn = HomeArt_boxartKind();
		int aw = s->w - 2 * *ox, ah = s->h - 2 * *oy;
		if (aw > 0 && ah > 0)
			cutKnown(g, i, e, (float)aw / ah);
		return s;
	}
	*loading = st == HOMEART_LOADING;
	if (!*loading)
		cutKnown(g, i, e, CUT_PLACEHOLDER_ASPECT);
	return NULL;
}

// A picture centred on (cx, cy) at scale and alpha, greying by its saturation sat: its grey copy under the colour one
// fading in.
static void cutPictureAt(SDL_Surface* screen, SDL_Surface* s, unsigned gen, int cx, int cy, float scale, float alpha,
						 float sat) {
	Uint8 a = (Uint8)(alpha * 255.0f + 0.5f);
	if (sat < 1.0f) {
		SDL_Surface* grey = HomeArt_drained(s, gen, HOMEART_GREY_LEVEL);
		if (grey)
			blitCentred(screen, grey, cx, cy, scale, a, 255);
		if (grey && !(sat > 0.0f))
			return;
		if (grey)
			a = (Uint8)(a * sat + 0.5f);
	}
	blitCentred(screen, s, cx, cy, scale, a, 255);
}

// Item i, index - pos steps out: its picture (or the placeholder case) in its place, scaled and faded. Its size is
// taken once its picture is asked for: one landing in this frame draws at its own shape at once.
static void drawCut(SDL_Surface* screen, const RowGeo* g, int i, float pos, float sel_top, int n, bool greys,
					bool selected) {
	const CarRowGeo* c = &g->car;
	if (!cutInView(g, i, pos, n))
		return;
	float pd = pxPerDp(), d = (float)i - pos;
	Entry* e = top->entries->items[i];
	TileKind kind = kindFor(i, e);
	draw_selected = selected;
	unsigned gen;
	int ox, oy, drawn;
	bool loading;
	SDL_Surface* s = cutPicture(g, i, e, kind, &gen, &ox, &oy, &drawn, &loading);
	float w, h, scale, alpha, cx, cy, floor_dy = 0; // dp: the item's place, its centre, a wheel's drop to the floor
	cutSize(g, i, &w, &h);
	if (c->left) {
		scale = CarLeft_scale(&c->lp, d);
		alpha = 1.0f - 0.5f * fminf(fabsf(d), 1.0f);
		cx = CarLeft_cutOutLeft(&c->lp, i, pos, cut.extent, n) + w * scale / 2;
		cy = BAR_DP + CarLeft_cutOutTop(&c->lp, d, h) + h * scale / 2;
	} else {
		alpha = Cut_alpha(d, c->reach);
		scale = Car_sideScale(&c->slot.g, fabsf(d));
		cx = g->cx / pd + Cut_dx(&c->slot.g, i, pos, cut.extent, n);
		// every item stepped down from the selection as the cards are, from the slot's centre
		cy = BAR_DP + Car_sideTop(sel_top, c->slot.row_h, scale) + c->slot.row_h / 2;
	}
	float sat = greys ? Cut_saturation(d) : 1.0f;
	if (s) {
		float aw = (float)(s->w - 2 * ox);
		// a wheel on the slot's floor, so its caption is the row's gap away whatever its shape
		if (!c->left && drawn == CAROUSEL_ART_WHEEL)
			floor_dy = (c->slot.g.h - (s->h - 2 * oy) / pd) / 2;
		float k = aw > 0 ? scale * w * pd / aw : scale; // drawn at its place's width
		cutPictureAt(screen, s, gen, (int)(cx * pd + 0.5f), (int)((cy + floor_dy * scale) * pd + 0.5f), k, alpha, sat);
	} else if (!loading) { // the case of the placeholder's shape, fitted in the item's place, greying as a box
		unsigned ph_gen;
		SDL_Surface* ph = placeholderCase(e, dpToPx(c->left ? w : c->slot.g.w), dpToPx(h), &ph_gen);
		if (ph)
			cutPictureAt(screen, ph, ph_gen, (int)(cx * pd + 0.5f), (int)(cy * pd + 0.5f), scale, alpha, sat);
	}
	draw_selected = false;
}

// The edge fades over the cut-outs: centred, both sides always, over every item's band; left-anchored, over the side
// items only, each side while a game lies past it.
static void cutFades(SDL_Surface* screen, const RowGeo* g, int n, float pos, float sel_top) {
	const CarRowGeo* c = &g->car;
	if (c->left) {
		int t = dpToPx(BAR_DP + CarLeft_rowTop(&c->lp)), b = dpToPx(BAR_DP + CarLeft_selBottom(&c->lp));
		CarDraw_edgeFades(screen, t, b - t, CarLeft_cutOutMoreBefore(&c->lp, pos, cut.extent, n),
						  CarLeft_cutOutMoreAfter(&c->lp, pos, cut.extent, n), sprite_mode);
		return;
	}
	const CutRow* r = &c->slot;
	float side = Car_sideTop(sel_top, r->row_h, Car_sideScale(&r->g, 1));
	float far = Car_sideTop(sel_top, r->row_h, Car_sideScale(&r->g, CAR_TAPER_STEPS));
	int t = dpToPx(BAR_DP + fminf(sel_top, side));
	int b = dpToPx(BAR_DP + fmaxf(fmaxf(sel_top, side), far) + r->row_h);
	CarDraw_edgeFades(screen, t, b - t, true, true, sprite_mode);
}

// The cut-out row at pos, the selection sel: the items far to near (the selection lands on top), the edge fades, the
// caption. The items in view have their pictures asked for first, so a shape that became known places them this
// frame.
void drawCuts(SDL_Surface* screen, RowGeo* g, int n, int sel, float pos, bool snap) {
	CarRowGeo* c = &g->car;
	if (!cutSync(n, c->art))
		return;
	Entry* se = top->entries->items[sel];
	TileKind sk = kindFor(sel, se);
	cutLayout(g, n);
	int order[CAR_ORDER_MAX];
	int count = farToNear(pos, n, c->reach, CAR_ORDER_MAX, order); // the pictures asked for: those in view
	for (int j = 0; j < count; j++) {
		int i = order[j], ox, oy, drawn;
		unsigned gen;
		bool loading;
		if (!cutInView(g, i, pos, n))
			continue; // a place within reach but out of the body: never asked for
		Entry* e = top->entries->items[i];
		cutPicture(g, i, e, kindFor(i, e), &gen, &ox, &oy, &drawn, &loading);
	}
	cutLayout(g, n);
	count = farToNear(pos, n, c->reach, CAR_ORDER_MAX, order);

	// the selection's caption first (its game info asked for before the neighbours' made ahead): its glide places the
	// centred row
	CardCaption cap;
	cardCaption(g, se, sk, false, besideLeft(g, sel), &cap);
	float sel_top = 0;
	if (!c->left) {
		CardCaption lay;
		cardCaption(g, se, sk, true, 0, &lay);
		CarGlide_to(&car_glide, CarDraw_captionH(&lay.spec), snap);
		sel_top = Cut_selTop(c->box, c->slot.row_h, c->slot.cap_gap, CarGlide_value(&car_glide));
	}
	// a game list's row always holds the selection
	bool greys = Car_unselectedGreys(CFG_getUnselectedArt(), true);
	for (int j = 0; j < count; j++)
		drawCut(screen, g, order[j], pos, sel_top, n, greys, order[j] == sel);
	cutFades(screen, g, n, pos, sel_top);
	drawCardCaption(screen, g, &cap, sel_top + c->slot.row_h + c->slot.cap_gap, besideLeft(g, sel));
}

// One cut-out ahead: its picture asked for (its shape noted), and its texture (and grey copy's) in sprite mode; the
// placeholder case when it has none. Not a place that stays out of the body a step either way.
void prefetchCut(const RowGeo* g, int i, int sel, Entry* e, TileKind k) {
	int n = cut.n;
	float back = (float)(sel > 0 ? sel - 1 : 0), on = (float)(sel + 1 < n ? sel + 1 : sel);
	if (!cutInView(g, i, back, n) && !cutInView(g, i, on, n))
		return;
	bool sprites = RowView_gameSprites();
	unsigned gen;
	int ox, oy, drawn;
	bool loading;
	SDL_Surface* s = cutPicture(g, i, e, k, &gen, &ox, &oy, &drawn, &loading);
	if (s) {
		bool greys = Car_unselectedGreys(CFG_getUnselectedArt(), true);
		SDL_Surface* grey = greys ? HomeArt_drained(s, gen, HOMEART_GREY_LEVEL) : NULL;
		prefetchTexture(s, sprites);
		prefetchTexture(grey, sprites);
	} else if (!loading) {
		float w, h;
		unsigned ph_gen;
		cutSize(g, i, &w, &h);
		SDL_Surface* ph = placeholderCase(e, dpToPx(g->car.left ? w : g->car.slot.g.w), dpToPx(h), &ph_gen);
		prefetchTexture(ph, sprites);
		if (ph && Car_unselectedGreys(CFG_getUnselectedArt(), true))
			prefetchTexture(HomeArt_drained(ph, ph_gen, HOMEART_GREY_LEVEL), sprites);
	}
}

///////////////////////////////////////
// A game list's vertical stack's cut-outs (stackview.c places them)

// Item i's drawn size at full size (dp): its picture (or its kind's usual shape until it loads) fitted whole in the slot.
static void stackCutSize(const RowGeo* g, int i, float* w, float* h) {
	float a = cutAspect(g, i);
	*w = Cut_drawnW(g->sz.w, g->sz.h, a);
	*h = a > 0 ? *w / a : g->sz.h;
}

const float* RowView_stackCutHeights(const RowGeo* g, int n, int ask_first, int ask_last) {
	if (!cutSync(n, g->car.art))
		return NULL;
	for (int i = ask_first < 0 ? 0 : ask_first; i <= ask_last && i < n; i++) {
		Entry* e = top->entries->items[i];
		unsigned gen;
		int ox, oy, drawn;
		bool loading;
		cutPicture(g, i, e, kindFor(i, e), &gen, &ox, &oy, &drawn, &loading);
	}
	for (int i = 0; i < n; i++) {
		float w;
		stackCutSize(g, i, &w, &cut.extent[i]);
	}
	return cut.extent;
}

void RowView_drawStackCut(SDL_Surface* screen, const RowGeo* g, int i, int cx, int cy, float scale, float alpha,
						  float sat, bool selected) {
	if (!cut.aspect || i < 0 || i >= cut.n)
		return;
	Entry* e = top->entries->items[i];
	TileKind kind = kindFor(i, e);
	draw_selected = selected;
	unsigned gen;
	int ox, oy, drawn;
	bool loading;
	SDL_Surface* s = cutPicture(g, i, e, kind, &gen, &ox, &oy, &drawn, &loading);
	float w, h;
	stackCutSize(g, i, &w, &h);
	if (s) {
		float aw = (float)(s->w - 2 * ox);
		cutPictureAt(screen, s, gen, cx, cy, aw > 0 ? scale * w * pxPerDp() / aw : scale, alpha, sat);
	} else if (!loading) { // the case of the placeholder's shape, fitted in the slot's width at its drawn height
		unsigned ph_gen;
		SDL_Surface* ph = placeholderCase(e, g->full_w, dpToPx(h), &ph_gen);
		if (ph)
			cutPictureAt(screen, ph, ph_gen, cx, cy, scale, alpha, sat);
	}
	draw_selected = false;
}

void RowView_prefetchStackItem(const RowGeo* g, int i) {
	Entry* e = top->entries->items[i];
	TileKind k = kindFor(i, e);
	if (!g->car.cut) {
		prefetchCard(g, e, k);
		return;
	}
	if (!cut.aspect || i >= cut.n)
		return;
	bool sprites = RowView_gameSprites();
	unsigned gen;
	int ox, oy, drawn;
	bool loading;
	SDL_Surface* s = cutPicture(g, i, e, k, &gen, &ox, &oy, &drawn, &loading);
	if (s) {
		bool greys = Car_unselectedGreys(CFG_getUnselectedArt(), true);
		prefetchTexture(s, sprites);
		prefetchTexture(greys ? HomeArt_drained(s, gen, HOMEART_GREY_LEVEL) : NULL, sprites);
	} else if (!loading) {
		float w, h;
		unsigned ph_gen;
		stackCutSize(g, i, &w, &h);
		SDL_Surface* ph = placeholderCase(e, g->full_w, dpToPx(h), &ph_gen);
		prefetchTexture(ph, sprites);
		if (ph && Car_unselectedGreys(CFG_getUnselectedArt(), true))
			prefetchTexture(HomeArt_drained(ph, ph_gen, HOMEART_GREY_LEVEL), sprites);
	}
}
