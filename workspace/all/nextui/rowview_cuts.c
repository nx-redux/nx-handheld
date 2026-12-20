// A game list's cut-out row (the Carousel with a cut-out Art type: box art, wheels, Mix pictures fitted whole), placed
// by cutout_place.c: each picture's shape remembered per game so a list seen again keeps its places, the row laid out by
// those shapes, the pictures (or the placeholder case) drawn greying by their steps out, the side fades, the cut-outs
// made ahead, and the Vertical stack's cut-outs (stackview.c places them). The caption is rowview_cards.c's.

#include "rowview_internal.h"

#include "config.h"

#include "carousel_draw.h"
#include "carousel_items.h"
#include "carousel_place.h"
#include "carousel_prefetch.h"
#include "carousel_row.h"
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
	CarRow_cutSize(&g->car, cutAspect(g, i), w, h);
}

// The body's width (dp): the row's centre is its middle.
static float bodyW(const RowGeo* g) {
	return 2 * g->cx / pxPerDp();
}

float besideLeft(const RowGeo* g, int i) {
	if (!g->car.cut)
		return g->car.lp.caption_left;
	float w, h;
	cutSize(g, i, &w, &h);
	return CarLeft_cutOutCaptionLeft(&g->car.lp, w);
}

// Every item's drawn width at full size this frame, and the reach they give the row.
static void cutLayout(RowGeo* g, int n) {
	for (int i = 0; i < n; i++) {
		float h;
		cutSize(g, i, &cut.extent[i], &h);
	}
	g->car.reach = CarRow_cutReach(&g->car, cut.extent, n, bodyW(g));
}

// Whether item i lies in view with the row at pos (any of its place inside the body's width, by the shapes laid out
// this frame): one past either edge is neither drawn nor asked for, so a row of narrow pictures, whose reach can run
// past what the box-art pool holds, doesn't evict the ones on screen.
static bool cutInView(const RowGeo* g, int i, float pos, int n) {
	if (!cut.extent || n > cut.n)
		return false;
	return CarRow_cutInView(&g->car, cut.extent, n, i, pos, bodyW(g));
}

// The first and last items in view with the row at pos (last < first: none).
void cutViewEnds(const RowGeo* g, float pos, int n, int* first, int* last) {
	Car_window(pos, n, g->car.reach, first, last);
	while (*first <= *last && !cutInView(g, *first, pos, n))
		(*first)++;
	while (*last >= *first && !cutInView(g, *last, pos, n))
		(*last)--;
}

// Bottom edge (dp in the box) for a left-anchored cut-out caption: sits CAR_LEFT_CAPTION_ROW_GAP above the tallest
// visible unselected item to the right of `sel` (so shorter wide boxes like SNES don't leave a large gap above the
// unselected row), never higher than CarLeft_captionBottom.
float besideBottom(const RowGeo* g, int sel, float pos, int n) {
	const CarRowGeo* c = &g->car;
	if (!c->cut || !c->left || c->lp.under)
		return 0.0f;
	float base = CarLeft_captionBottom(&c->lp);
	float min_top = 1e9f;
	bool found = false;
	for (int i = sel + 1; i < n; i++) {
		if (!cutInView(g, i, pos, n))
			break;
		float w, h;
		cutSize(g, i, &w, &h);
		float t = CarLeft_cutOutTop(&c->lp, 1.0f, h);
		if (t < min_top)
			min_top = t;
		found = true;
	}
	if (!found && sel >= 0 && sel < n) {
		float w, h;
		cutSize(g, sel, &w, &h);
		min_top = CarLeft_cutOutTop(&c->lp, 1.0f, h);
		found = true;
	}
	if (!found)
		return base;
	float bottom = min_top - CAR_LEFT_CAPTION_ROW_GAP;
	return bottom > base ? bottom : base;
}

// Item i's picture: its box art, a game's only (pic->drawn the kind found), or NULL (the placeholder case;
// pic->loading: none yet, nothing drawn). Its shape is noted as it becomes known.
static SDL_Surface* cutPicture(const RowGeo* g, int i, Entry* e, TileKind kind, CutPic* pic) {
	SDL_Surface* s = CarItems_cutPicture(kind == TILE_GAME ? e->path : NULL, g->car.art, g->full_w, g->full_h, pic);
	cutKnown(g, i, e, pic->aspect);
	return s;
}

// A stack's item i at full size (dp): its picture (or its kind's usual shape until it loads) fitted whole in the slot.
static void stackCutSize(const RowGeo* g, int i, float* w, float* h) {
	float a = cutAspect(g, i);
	*w = Cut_drawnW(g->sz.w, g->sz.h, a);
	*h = a > 0 ? *w / a : g->sz.h;
}

// Item i's place at full size (dp), in the row or in the stack (stacked).
static void cutPlace(const RowGeo* g, int i, bool stacked, float* w, float* h) {
	if (stacked)
		stackCutSize(g, i, w, h);
	else
		cutSize(g, i, w, h);
}

// The room the placeholder case of a place w dp wide fills (px): the slot's width in the centred row, its place's
// left-anchored, the stack's full width.
static int caseRoom(const RowGeo* g, bool stacked, float w) {
	return stacked ? g->full_w : View_dpPx(g->car.left ? w : g->car.slot.g.w);
}

// Item i's look at scale, in the row or in the stack (stacked), its place w x h at full size (dp). Its picture is asked
// for before its place is sized, so a shape it notes places it at once. A wheel in the centred row sits on the slot's
// floor.
static bool cutLook(const RowGeo* g, int i, Entry* e, TileKind kind, bool stacked, float scale, CutLook* out, float* w,
					float* h) {
	CutPic pic;
	SDL_Surface* s = cutPicture(g, i, e, kind, &pic);
	cutPlace(g, i, stacked, w, h);
	float floor_h = !stacked && !g->car.left ? g->car.slot.g.h : 0;
	return CarItems_cutLook(s, &pic, e->path, *w, *h, caseRoom(g, stacked, *w), floor_h, scale, out);
}

// Item i made ahead: its picture asked for (its shape noted), else, none to come, its placeholder case (its place sized
// only then); its texture, and its grey copy's while the games grey, in sprite mode.
static void cutAhead(const RowGeo* g, int i, Entry* e, TileKind kind, bool stacked) {
	CutPic pic;
	SDL_Surface* s = cutPicture(g, i, e, kind, &pic);
	unsigned gen = pic.gen;
	if (!s && !pic.loading) {
		float w, h;
		cutPlace(g, i, stacked, &w, &h);
		s = CarItems_cutCase(e->path, caseRoom(g, stacked, w), h, &gen);
	}
	if (!s)
		return;
	bool sprites = RowView_gameSprites();
	if (sprites)
		CarWarm_texture(NULL, s, 0);
	if (RowView_gameGreys()) {
		SDL_Surface* grey = HomeArt_drained(s, gen, HOMEART_GREY_LEVEL);
		if (sprites)
			CarWarm_texture(NULL, grey, 0);
	}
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
	rv_frame.selected = selected;
	float scale = CarRow_cutScale(c, d);
	CutLook look;
	float w, h; // dp: the item's full size
	if (!cutLook(g, i, e, kind, false, scale, &look, &w, &h)) {
		rv_frame.selected = false;
		return;
	}
	CarRowCut p = CarRow_cutCentre(c, cut.extent, n, i, pos, w, h, scale, BAR_DP, g->cx / pd, sel_top);
	float sat = greys ? Cut_saturation(d) : 1.0f;
	cutPictureAt(screen, look.s, look.gen, View_dpPx(p.cx), View_dpPx(p.cy + look.floor_dy * scale), look.k, p.alpha,
				 sat);
	rv_frame.selected = false;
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
	// the pictures asked for: those in view
	int count = Car_windowOrder(pos, n, c->reach, CAR_ORDER_MAX, order, CAR_ORDER_MAX, NULL, NULL);
	for (int j = 0; j < count; j++) {
		int i = order[j];
		if (!cutInView(g, i, pos, n))
			continue; // a place within reach but out of the body: never asked for
		Entry* e = top->entries->items[i];
		CutPic pic;
		cutPicture(g, i, e, kindFor(i, e), &pic);
	}
	cutLayout(g, n);
	count = Car_windowOrder(pos, n, c->reach, CAR_ORDER_MAX, order, CAR_ORDER_MAX, NULL, NULL);

	// the selection's caption first (its game info asked for before the neighbours' made ahead): its glide places the
	// centred row
	float bl = besideLeft(g, sel);
	float bb = besideBottom(g, sel, pos, n);
	CardCaption cap;
	cardCaption(g, se, sk, false, bl, &cap);
	if (bb > 0.0f)
		cap.spec.max_h = View_dpPx(fmaxf(0.0f, bb + 4.0f));
	float sel_top = 0;
	if (!c->left) {
		CardCaption lay;
		cardCaption(g, se, sk, true, 0, &lay);
		sel_top = Cut_selTop(c->box, c->slot.row_h, c->slot.cap_gap, captionGlide(CarDraw_captionH(&lay.spec), snap));
	}
	bool greys = RowView_gameGreys();
	for (int j = 0; j < count; j++)
		drawCut(screen, g, order[j], pos, sel_top, n, greys, order[j] == sel);
	CarDraw_cutFades(screen, c, BAR_DP, cut.extent, n, pos, sel_top, rv_frame.sprites);
	drawCardCaption(screen, g, &cap, sel_top + c->slot.row_h + c->slot.cap_gap, bl, bb);
}

// One cut-out ahead: its picture asked for (its shape noted), and its texture (and grey copy's) in sprite mode; the
// placeholder case when it has none. Not a place that stays out of the body a step either way.
void prefetchCut(const RowGeo* g, int i, int sel, Entry* e, TileKind k) {
	int n = cut.n;
	float back = (float)(sel > 0 ? sel - 1 : 0), on = (float)(sel + 1 < n ? sel + 1 : sel);
	if (!cutInView(g, i, back, n) && !cutInView(g, i, on, n))
		return;
	cutAhead(g, i, e, k, false);
}

///////////////////////////////////////
// A game list's vertical stack's cut-outs (stackview.c places them)

const float* RowView_stackCutHeights(const RowGeo* g, int n, int ask_first, int ask_last) {
	if (!cutSync(n, g->car.art))
		return NULL;
	for (int i = ask_first < 0 ? 0 : ask_first; i <= ask_last && i < n; i++) {
		Entry* e = top->entries->items[i];
		CutPic pic;
		cutPicture(g, i, e, kindFor(i, e), &pic);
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
	rv_frame.selected = selected;
	CutLook look;
	float w, h;
	if (cutLook(g, i, e, kind, true, scale, &look, &w, &h))
		cutPictureAt(screen, look.s, look.gen, cx, cy, look.k, alpha, sat);
	rv_frame.selected = false;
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
	cutAhead(g, i, e, k, true);
}
