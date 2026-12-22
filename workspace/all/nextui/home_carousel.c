// Home's Carousel drawn (home.c builds its items and moves its selection): the row across or stood on end, by Home's
// Art type as cards or cut-outs, each game's picture, Home's own cards from the card cache, the caption under the row
// or beside the selection, the edge fades and the rows' grounds; and what a step shows next built between frames
// (Home_prefetchStep).

#include "home_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "config.h"
#include "defines.h"

#include "carousel_caption.h"
#include "carousel_draw.h"
#include "carousel_items.h"
#include "carousel_picture.h"
#include "carousel_prefetch.h"
#include "carousel_place.h"
#include "carousel_row.h"
#include "cutout_place.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "menustyle_model.h"
#include "stack_model.h"
#include "stackview.h"
#include "tiles.h"
#include "ui_ease.h"
#include "ui_fade.h"
#include "ui_layout_profile.h"
#include "ui_scale.h"
#include "view_common.h"

///////////////////////////////////////
// The Carousel row
//
// One row as a game list's Carousel is: placed by carousel_place.c (a card Art type) or cutout_place.c (a cut-out
// one), centred or, on a profile that asks for it, left-anchored; each game's picture by Home's Art type (HomeArt_card
// at the selected card's size, or HomeArt_boxart fitted whole into the slot), Home's own cards (All games, the stat
// cards, Pick a game) composed in the card cache in a card's place; the caption under the row (or beside the
// selection) as the game lists'. Every item is drawn from a surface at its full size and scaled to its own: as GPU
// sprites (car_frame.sprites), or blended into the screen under a context menu (it draws on the screen, which sprites
// would cover).

// The row's geometry this frame (dp unless named px).
typedef struct {
	// across: the row's place (carousel_row.h) by Layouts > Home > Art type, its over_h the console over the name;
	// stood on end: its Art type, cut, box, aspect, text sizes and reach
	CarRowGeo row;
	float body_w;
	int full_w, full_h;		   // px: the selected card, or the room a cut-out is fitted into
	float extent[HOMECAR_MAX]; // cut-outs: each item's width at full size (stood on end: its height)
	// Orientation Vertical left / right: the row stood on end at one side, the caption beside it (stack_model.h)
	bool vert, right; // right: Vertical right, mirrored (the caption's text against the stack)
	StackGeom sg;
	StackSizes ss;
	float body_top, body_h; // the stack's body: the box between the rows it is clipped to
} CarGeo;
static CarGeo cg;
static CarLit home_car_lit = {0};			// which item is lit, easing as the selection moves
static CarGlide home_car_glide = {0};		// the caption height the row is placed by
static float car_aspect[HOMECAR_MAX] = {0}; // a cut-out row's pictures' shapes once known (0: the Art type's usual)
static int car_aspect_art = -1;				// the Art type car_aspect holds shapes for

// This frame's sprite state: whether it draws the row as GPU sprites; textures made in a sprite frame, the
// selection's whenever it needs them (selected while carLayer draws the selection's item or the caption), one other a
// frame (CarFrame_allow); a look left without one is drawn a frame or two later (waiting keeps the redraws coming) or
// made between frames first (Home_prefetchStep).
static CarFrame car_frame = {0};
// The selection's caption: in a sprite frame an older one of it may stand in while its own is made between frames
// (CarDraw_captionOrStandIn)
static CarCaptionWait car_cap_wait = {0};
// Textures made ahead (Home_prefetchStep) that the GPU refused: skipped while the row stays the one they failed on
// (carRender), so a freed surface's address never stays listed past its row.
static CarWarm car_warm = {0};
// The rows' grounds over the stack's ends (top, bottom), keyed on the ground's alpha (carStackGrounds)
static CarStrip ground_strips[2];

// The row carBuild (home.c) just built for new data: at is the index the selection's item was kept at (-1: it was not
// kept), old_sel the selection's index before; a kept item at another index takes its lit look along.
void carRebuilt(int at, int old_sel) {
	// the rebuilt row's surfaces may sit where a failed one was and its neighbours may be other games, though its size
	// and selection can match: epoch 0 is another row to the next render, which tries every texture and asks the
	// neighbours' info again
	CarWarm_reset(&car_warm, 0);
	memset(car_aspect, 0, sizeof(car_aspect));
	if (at >= 0 && at != old_sel) {
		home_car_lit.from += at - old_sel;
		home_car_lit.to += at - old_sel;
	}
}

bool carSprites(void) {
	return car_frame.sprites;
}

// The Carousel's body under the top row (px): down to the bottom bar, or without it to where the page ends (the
// empty-row edge over the screen's edge, less the page's own bottom gap). Its items are clipped to it.
int carBodyH(SDL_Surface* dst) {
	int bar_h = barPx();
	return dst->h - bar_h - (bottomRow() ? bar_h : NX_DP(NX_EMPTY_ROW_EDGE_DP - NX_BOTTOM_GAP_DP));
}

// Stood on end: the stack by Home's Art type (the cards, a Wheel's or a Mix's slot, or the box art's) at the left or,
// Vertical right, mirrored, centred in the body it is clipped to.
static void carStackGeo(SDL_Surface* dst) {
	float pd = pxPerDp();
	bool right = CFG_getHomeOrient3() == MENU_ORIENT3_VRIGHT;
	cg.right = right;
	cg.row.left = false;
	cg.row.text = Car_stackText();
	cg.body_top = barPx() / pd;
	cg.body_h = carBodyH(dst) / pd;
	if (cg.row.cut) {
		cg.row.aspect = Cut_kindAspect(cg.row.art);
		cg.sg = cg.row.art == CAROUSEL_ART_WHEEL
					? Stack_wheelGeom(cg.body_w, cg.body_h, STACK_GUTTER_DP, right)
					: Stack_boxGeom(cg.body_w, cg.body_h, STACK_GUTTER_DP, cg.row.art == CAROUSEL_ART_MIX, right);
	} else {
		cg.row.aspect = Car_cardAspect(cg.row.art);
		cg.sg = Stack_carouselGeom(cg.body_w, cg.body_h, STACK_GUTTER_DP, cg.row.aspect, right);
	}
	cg.ss = (StackSizes){cg.sg.w, cg.sg.h, cg.sg.scale, cg.sg.gap, 0};
	cg.row.reach = STACK_HIDE_D;
	cg.full_w = View_dpPx(cg.sg.w);
	cg.full_h = View_dpPx(cg.sg.h);
}

static void carGeo(SDL_Surface* dst) {
	UILayoutProfile prof = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME));
	float pd = pxPerDp();
	int art = CFG_getHomeCarouselArt();
	bool cut = !MenuStyle_carouselArtIsCard(art);
	if (art != car_aspect_art) { // another Art type's pictures: their shapes are found again
		memset(car_aspect, 0, sizeof(car_aspect));
		car_aspect_art = art;
	}
	float box = dst->h / pd - 2 * BAR_DP; // between the top row and the bottom row, as a game list's
	cg.body_w = dst->w / pd;
	cg.vert = CFG_getHomeOrient3() != MENU_ORIENT3_HORIZONTAL;
	if (cg.vert) {
		cg.row.art = art;
		cg.row.cut = cut;
		cg.row.box = box;
		carStackGeo(dst);
		return;
	}
	bool left = prof.carousel_left_anchored;
	CarText text = left ? Car_leftText() : Car_centredText(prof.small_screen);
	float name_h = CFG_getTitlePageName(TITLE_PAGE_HOME) ? CarDraw_lineH(text.name_dp, true) : 0.0f;
	float row_h = CarDraw_lineH(text.info_dp, false);
	CarRow_place(&cg.row, art, cut, box, cg.body_w, left, text, name_h, row_h, CFG_getHomeTitleConsole());
	float w, h;
	CarRow_fullSize(&cg.row, &w, &h);
	cg.full_w = View_dpPx(w);
	cg.full_h = View_dpPx(h);
}

// Item i is one of Home's own cards (drawn in a card's place), not a game.
bool carIsCard(int i) {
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
float rowFocus(void) {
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
	if (car_frame.sprites) {
		if (!CarFrame_allow(&car_frame, s))
			return;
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
	int c = 255 - dim;
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceAlphaMod(s, (Uint8)a);
	SDL_SetSurfaceColorMod(s, (Uint8)(mr * c / 255), (Uint8)(mg * c / 255), (Uint8)(mb * c / 255)); // over its own tint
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
// games and Most played their grey level with the bottom row focused, then with the row focused, then in colour as it
// lights (HomeGrid_artLevel: Greyscale greys every unselected one, Row focus the row's while the bottom row holds the
// focus). *base (NULL: not wanted): the first look's grey level.
static void carCardLooks(int i, int w, int h, CarLooks* k, int* base) {
	CardKind kind = carCardKind(i);
	float rf = rowFocus(), lit = CarLit_of(&home_car_lit, i) * rf;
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
	SDL_Surface* edge = CarDraw_inkEdge(cg.full_w, cg.full_h);
	if (!edge)
		return;
	SDL_Color c = Tiles_inkEdgeColor();
	int ea = c.a * a / 255;
	if (car_frame.sprites) {
		SDL_Texture* t = ea > 0 ? PLAT_textureForSurface(edge) : NULL;
		if (t)
			PLAT_spriteAddTinted(t, NULL, &r, (Uint8)ea, (SDL_Color){c.r, c.g, c.b, 255}, &dst->clip_rect);
		return;
	}
	SDL_SetSurfaceColorMod(edge, c.r, c.g, c.b);
	carLayer(dst, edge, r, ea, 0);
	SDL_SetSurfaceColorMod(edge, 255, 255, 255);
}

// Game i's card picture at the selected card's size (HomeArt_card by Home's Art type, its corners cut round as a
// game list's over the Backdrop picture), and its grey copy; the state of its lookup.
static HomeArtState carCardPicture(int i, SDL_Surface** pic, SDL_Surface** grey) {
	*pic = *grey = NULL;
	Entry* e = carEntry(i);
	if (!e)
		return HOMEART_NONE;
	HomeArtState st = HomeArt_card(e->path, cg.row.art, cg.full_w, cg.full_h, Tiles_cornerRadius(cg.full_w, cg.full_h), pic);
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
	float rf = rowFocus();
	if (st == HOMEART_NONE) {
		looksPush(&k, cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 0), 1.0f);
		looksPush(&k, cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 1), CarLit_of(&home_car_lit, i) * rf);
		looksDraw(dst, &k, r, alpha, 0);
		return;
	}
	if (pic) {
		looksPush(&k, carGreys(true) && grey ? grey : pic, 1.0f);
		looksPush(&k, carGreys(false) && grey ? grey : pic, rf);
		looksPush(&k, pic, CarLit_of(&home_car_lit, i) * rf);
		looksDraw(dst, &k, r, alpha, 0);
	}
	carInkEdge(dst, r, a); // while it loads, the edge alone
}

///////////////////////////////////////
// The Carousel's cut-out row

// Item i's shape: Home's card's (a square, a Landscape card in a Wheel row), else its picture's once known, else the
// Art type's usual one.
static float carCutAspect(int i) {
	if (carIsCard(i))
		return Cut_statAspect(cg.row.art);
	return car_aspect[i] > 0 ? car_aspect[i] : cg.row.aspect;
}

// A stat card in a Wheel stack: a Landscape card as wide as the slot, not one fitted in the short logo slot, which
// would leave its words too small to read; it reaches past the slot and is never greyed (a text card).
static bool carStackWheelCard(int i) {
	return cg.vert && cg.row.art == CAROUSEL_ART_WHEEL && carIsCard(i);
}

// Item i's size at full size (dp): its picture fitted whole in the slot (the slot's height), Home's card its shape in
// the slot; left-anchored, its place of its own shape; stood on end, fitted whole in the stack's slot (a Wheel
// stack's card as wide as the slot).
static void carCutSize(int i, float* w, float* h) {
	float a = carCutAspect(i);
	if (cg.vert) {
		*w = carStackWheelCard(i) ? cg.sg.w : Cut_drawnW(cg.sg.w, cg.sg.h, a);
		*h = *w / a;
	} else if (!cg.row.left && carIsCard(i))
		Car_cardInRoom(cg.row.slot.g.w, cg.row.slot.g.h, a, w, h);
	else
		CarRow_cutSize(&cg.row, a, w, h);
}

// Every item's width at full size this frame, and the reach they give the row.
static void carCutLayout(void) {
	for (int i = 0; i < car_n; i++) {
		float h;
		carCutSize(i, &cg.extent[i], &h);
	}
	cg.row.reach = CarRow_cutReach(&cg.row, cg.extent, car_n, cg.body_w);
}

// Whether item i lies in view with the row at pos (any of its place inside the body's width).
static bool carCutInView(int i, float pos) {
	return CarRow_cutInView(&cg.row, cg.extent, car_n, i, pos, cg.body_w);
}

// The path of game i (NULL: Home's card or no game).
static const char* carPath(int i) {
	Entry* e = carEntry(i);
	return e ? e->path : NULL;
}

// Game i's box art (path: its carPath; pic->drawn the kind found) or NULL (the placeholder case; pic->loading: none
// yet, nothing drawn). Its shape is noted as it becomes known.
static SDL_Surface* carBoxart(int i, const char* path, CutPic* pic) {
	SDL_Surface* s = CarItems_cutPicture(path, cg.row.art, cg.full_w, cg.full_h, pic);
	if (pic->aspect > 0)
		car_aspect[i] = pic->aspect;
	return s;
}

// How much of a cut-out item's colour shows d steps out: Cut_saturation's while its row greys, the bottom row's and the
// row's focus crossfading.
static float carCutColour(float d) {
	float rf = rowFocus(), sat = Cut_saturation(d);
	return rf * (carGreys(false) ? sat : 1.0f) + (1.0f - rf) * (carGreys(true) ? 0.0f : 1.0f);
}

// The width a game's placeholder case is fitted in, its place w dp wide: that place left-anchored, else the slot's.
static float carCaseRoomW(float w) {
	if (cg.vert)
		return cg.sg.w;
	return cg.row.left ? w : cg.row.slot.g.w;
}

// Cut-out item i in its place w x h dp (at full size) centred on (cx, cy) dp at scale and alpha: its picture (or the
// placeholder case, or Home's card), colour how much of its colour shows over its grey copy (as it leaves the
// selection while its row greys). floor_h: a wheel set on the floor of a slot that tall (0: centred). Its place is
// sized before its picture is asked for here: the row and the stack ask for their pictures first, so a shape found
// then places it this frame.
static void carCutAt(SDL_Surface* dst, int i, float w, float h, float floor_h, float cx, float cy, float scale,
					 float alpha, float colour) {
	float pd = pxPerDp();
	if (carIsCard(i)) { // greying with the boxes: its colour looks over the whole card in greyscale
		int fw = View_dpPx(w), fh = View_dpPx(h), dw = (int)(fw * scale + 0.5f), dh = (int)(fh * scale + 0.5f), base;
		SDL_Rect r = {(int)(cx * pd + 0.5f) - dw / 2, (int)(cy * pd + 0.5f) - dh / 2, dw, dh};
		CarLooks k = {0};
		carCardLooks(i, fw, fh, &k, &base);
		if (colour < 1.0f)
			carLayer(dst, cachedCard(carCardKind(i), -1, fw, fh, base | CARD_LOOK_GREY), r, (int)(alpha * 255.0f + 0.5f),
					 0);
		looksDraw(dst, &k, r, alpha * colour, 0);
		return;
	}
	CutPic pic;
	CutLook look;
	const char* path = carPath(i);
	SDL_Surface* s = carBoxart(i, path, &pic);
	int room = !s && !pic.loading ? View_dpPx(carCaseRoomW(w)) : 0; // only the placeholder case fills it
	if (!CarItems_cutLook(s, &pic, path, w, h, room, floor_h, scale, &look))
		return;
	int dw = (int)(look.s->w * look.k + 0.5f), dh = (int)(look.s->h * look.k + 0.5f);
	SDL_Rect r = {(int)(cx * pd + 0.5f) - dw / 2, (int)((cy + look.floor_dy * scale) * pd + 0.5f) - dh / 2, dw, dh};
	SDL_Surface* grey = colour < 1.0f ? HomeArt_drained(look.s, look.gen, HOMEART_GREY_LEVEL) : NULL;
	CarLooks looks = {0};
	looksPush(&looks, grey ? grey : look.s, 1.0f);
	looksPush(&looks, look.s, colour);
	looksDraw(dst, &looks, r, alpha, 0);
}

// Cut-out item i, index - pos steps out, at the selected slot's top sel_top: its picture in its place, scaled and
// faded (carCutAt).
static void carDrawCut(SDL_Surface* dst, int i, float pos, float sel_top) {
	if (!carCutInView(i, pos))
		return;
	float d = (float)i - pos;
	float w, h; // dp: the item's full size
	carCutSize(i, &w, &h);
	float scale = CarRow_cutScale(&cg.row, d);
	CarRowCut p = CarRow_cutCentre(&cg.row, cg.extent, car_n, i, pos, w, h, scale, BAR_DP, cg.body_w / 2, sel_top);
	carCutAt(dst, i, w, h, cg.row.left ? 0 : cg.row.slot.g.h, p.cx, p.cy, scale, p.alpha, carCutColour(d));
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

// Whether the Backdrop picture shows behind item i once it is selected (a game's, Layouts > Home > Backdrop on): its
// caption's text shadow, the same made ahead for a neighbour as drawn once it is the selection.
static bool carPictureFor(int i) {
	return CFG_getHomeCarouselBackdrop() && !carIsCard(i) && carEntry(i);
}

// Item i's caption: its console over its name (Layouts > Home > Page title > Console), its name, then why it is on
// Home with the game's facts by Home's Info toggles as rows (the reason the one row kept when there is room for one).
// While the bottom tools bar holds the focus (bar_focus, not ahead), the caption shows the focused tool (or "Pinned
// tools" for "+N") under "Tools" with no detail rows below it.
// Stood on end, beside the stack: the name in up to STACK_CAPTION_NAME_LINES lines and every row, in the column from
// the stack's caption edge, its text against the stack, shadowed over a cut-out stack's picture side as a game list's.
// beside_left: where a caption beside a left-anchored item starts (dp). ahead: made ahead for a neighbour (its game
// info asked behind the selection's). True when item i is a game whose info gave nothing (on its way, or hidden).
static bool carCaption(int i, float beside_left, int screen_w, bool ahead, CarCaption* out) {
	bool show_name = CFG_getTitlePageName(TITLE_PAGE_HOME);
	if (bar_focus && !ahead) {
		int t = HomeBar_tool(&bar, bar_place);
		const char* path = "bar:more";
		if (t >= 0 && t < ntools) {
			snprintf(out->name, sizeof(out->name), "%s", show_name ? View_displayName(tools[t]) : "");
			path = tools[t]->path;
		} else {
			snprintf(out->name, sizeof(out->name), "%s", show_name ? "Pinned tools" : "");
		}
		snprintf(out->over, sizeof(out->over), "%s", CFG_getHomeTitleConsole() ? "Tools" : "");
		out->rows = (CarRows){0};
		out->spec = (CarCaptionSpec){
			.path = path,
			.over = out->over,
			.over_room = CFG_getHomeTitleConsole(),
			.name = out->name,
			.rows = &out->rows,
			.name_dp = cg.row.text.name_dp,
			.info_dp = cg.row.text.info_dp,
			.shadow = false,
		};
		float pd = pxPerDp();
		int stack_w = cg.vert ? Stack_round((cg.body_w - cg.sg.cap_right) * pd) - Stack_round(cg.sg.cap_x * pd) : 0;
		CarDraw_gameCaptionTail(&out->spec, &cg.row, screen_w, beside_left, cg.vert, cg.right, stack_w);
		return false;
	}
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
	bool got = path && (ahead ? infoAhead(path, &info) : infoFor(path, &info));
	if (got && (info.has_details || info.has_time || info.has_ra)) {
		InfoSeg segs[GAMEINFO_MAX_SEGS];
		int ns = GameInfo_segmentsOf(&info, segs);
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
		CarCap_cut(&all, line, nline, cg.row.left ? cg.row.lp.caption_rows : cg.row.rows, &out->rows);
	out->spec = (CarCaptionSpec){
		.path = path ? path : out->name,
		.over = out->over,
		.over_room = CFG_getHomeTitleConsole(), // the name stays put on the cards with no console
		.name = show_name ? out->name : "",
		.rows = &out->rows,
		.name_dp = cg.row.text.name_dp,
		.info_dp = cg.row.text.info_dp,
		.shadow = carPictureFor(i), // readable over the Backdrop picture
	};
	float pd = pxPerDp();
	int stack_w = cg.vert ? Stack_round((cg.body_w - cg.sg.cap_right) * pd) - Stack_round(cg.sg.cap_x * pd) : 0;
	CarDraw_gameCaptionTail(&out->spec, &cg.row, screen_w, beside_left, cg.vert, cg.right, stack_w);
	return path && !got;
}

static float carCutBesideBottom(int sel, float pos) {
	if (!cg.row.cut || !cg.row.left || cg.row.lp.under)
		return 0.0f;
	float base = CarLeft_captionBottom(&cg.row.lp);
	float min_top = 1e9f;
	bool found = false;
	for (int i = sel + 1; i < car_n; i++) {
		if (!carCutInView(i, pos))
			break;
		float w, h;
		carCutSize(i, &w, &h);
		float t = CarLeft_cutOutTop(&cg.row.lp, 1.0f, h);
		if (t < min_top)
			min_top = t;
		found = true;
	}
	if (!found && sel >= 0 && sel < car_n) {
		float w, h;
		carCutSize(sel, &w, &h);
		min_top = CarLeft_cutOutTop(&cg.row.lp, 1.0f, h);
		found = true;
	}
	if (!found)
		return base;
	float bottom = min_top - CAR_LEFT_CAPTION_ROW_GAP;
	return bottom > base ? bottom : base;
}

// The caption at its place: centred from top (dp in the box), left-anchored under the row or beside the selection
// from beside_left (dp), ending on the side items.
static void carDrawCaption(SDL_Surface* dst, CarCaption* cc, float top, float beside_left, float beside_bottom) {
	int h = 0;
	SDL_Surface* s = CarDraw_captionOrStandIn(&cc->spec, &h, car_frame.sprites, &car_cap_wait);
	if (!s)
		return;
	CarRowRect p = CarRow_captionRect(&cg.row, pxPerDp(), BAR_DP, top, beside_left, s->w, h);
	if (beside_bottom > 0.0f && cg.row.left && !cg.row.lp.under)
		p.y = View_dpPx(BAR_DP + beside_bottom) - h;
	car_frame.selected = true;
	carLayer(dst, s, (SDL_Rect){p.x, p.y, s->w, s->h}, 255, 0);
	car_frame.selected = false;
}

///////////////////////////////////////
// The Carousel: drawing, building ahead

// Item i's surfaces a slide may draw: a game's picture and its grey copy (or its title card's looks), Home's card's
// looks.
static int carItemLooks(int i, SDL_Surface* out[4]) {
	int n = 0;
	if (carIsCard(i)) {
		float w = cg.full_w / pxPerDp(), h = cg.full_h / pxPerDp();
		if (cg.row.cut)
			carCutSize(i, &w, &h);
		int fw = cg.row.cut ? View_dpPx(w) : cg.full_w, fh = cg.row.cut ? View_dpPx(h) : cg.full_h, base;
		CarLooks k = {0};
		carCardLooks(i, fw, fh, &k, &base);
		for (int j = 0; j < k.n; j++)
			out[n++] = k.s[j];
		if (cg.row.cut && !carStackWheelCard(i) && (carGreys(true) || carGreys(false)))
			out[n++] = cachedCard(carCardKind(i), -1, fw, fh, base | CARD_LOOK_GREY);
		return n;
	}
	if (cg.row.cut) {
		CutPic pic;
		const char* path = carPath(i);
		SDL_Surface* s = carBoxart(i, path, &pic);
		unsigned gen = pic.gen;
		if (!s && !pic.loading) { // its placeholder case
			float w, h;
			carCutSize(i, &w, &h);
			s = CarItems_cutCase(path, View_dpPx(carCaseRoomW(w)), h, &gen);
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
	return cg.row.cut ? CarLeft_cutOutCaptionLeft(&cg.row.lp, cg.extent[i]) : cg.row.lp.caption_left;
}

// Item i's caption on the row (across) at pos, as the frame draws it and as it is made ahead: one spec, so both share
// its key. *beside_bottom: where a caption beside item i ends (dp; 0: the row's own bottom).
static bool carRowCaption(int i, float pos, int screen_w, bool ahead, CarCaption* out, float* beside_bottom) {
	bool no_info = carCaption(i, carBesideLeft(i), screen_w, ahead, out);
	*beside_bottom = cg.vert ? 0.0f : carCutBesideBottom(i, pos);
	CarDraw_besideEndsAt(&out->spec, *beside_bottom);
	return no_info;
}

// The row: its items far to near (the selection lands on top), the edge fades, the caption; first..last: the items
// within reach.
static void carRowRender(SDL_Surface* dst, float pos, int* first, int* last) {
	if (cg.row.cut) { // the pictures in view asked for first: a shape that became known places them this frame
		carCutLayout();
		Car_window(pos, car_n, cg.row.reach, first, last);
		for (int i = *first; i <= *last; i++) {
			CutPic pic;
			if (carCutInView(i, pos) && !carIsCard(i))
				carBoxart(i, carPath(i), &pic);
		}
		carCutLayout();
	}
	float beside_left = carBesideLeft(car_sel);
	float beside_bottom;
	CarCaption cap;
	carRowCaption(car_sel, pos, dst->w, false, &cap, &beside_bottom);
	// the caption's height places the centred row: it glides to each item's
	float shift = 0, sel_top = 0;
	if (!cg.row.left) {
		CarGlide_to(&home_car_glide, CarDraw_captionH(&cap.spec), car_snap);
		if (cg.row.cut)
			sel_top = Cut_selTop(cg.row.box, cg.row.slot.row_h, cg.row.slot.cap_gap, CarGlide_value(&home_car_glide));
		else
			shift = Car_shift(&cg.row.place, CarGlide_value(&home_car_glide));
	}
	int order[CAR_ORDER_MAX];
	// cards: no more pictures than the pool holds; cut-outs: every item within reach, as they ask only for those in view
	// (carCutInView). A reach is at most CAR_REACH_MAX + 1, and the items less than a reach from pos number at most
	// twice it: CAR_ORDER_MAX holds them all.
	int count = Car_windowOrder(pos, car_n, cg.row.reach, cg.row.cut ? CAR_ORDER_MAX : HOMEART_CARD_ROW_MAX, order,
								CAR_ORDER_MAX, first, last);
	for (int j = 0; j < count; j++) {
		int i = order[j];
		car_frame.selected = i == car_sel;
		if (cg.row.cut) {
			carDrawCut(dst, i, pos, sel_top);
		} else {
			CarRowRect p;
			float alpha, dim;
			if (CarRow_cardRect(&cg.row, pxPerDp(), BAR_DP, (float)dst->w, (float)i - pos, shift, &p, &alpha, &dim))
				carDrawCard(dst, i, (SDL_Rect){p.x, p.y, p.w, p.h}, alpha, carIsCard(i) ? dim : 0.0f);
		}
		car_frame.selected = false;
	}
	if (cg.row.cut) {
		CarDraw_cutFades(dst, &cg.row, BAR_DP, cg.extent, car_n, pos, sel_top, car_frame.sprites);
		carDrawCaption(dst, &cap, sel_top + cg.row.slot.row_h + cg.row.slot.cap_gap, beside_left, beside_bottom);
	} else {
		CarDraw_cardFades(dst, &cg.row, BAR_DP, car_n, pos, shift, car_frame.sprites);
		carDrawCaption(dst, &cap, cg.row.place.caption_top + shift, beside_left, 0.0f);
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

// Item i's centre from the selection's (dp), any index, with the stack at *(float*)at: a cut-out by the drawn heights,
// else (and past either end) by the slot.
static float carStackDy(int i, void* at) {
	return Stack_cutDy(&cg.ss, cg.row.cut ? cg.extent : NULL, car_n, i, *(const float*)at);
}

// Item i's half height as drawn at scale (dp), either way.
static void carStackExtent(int i, float scale, void* at, float* up, float* down) {
	(void)at;
	float h = cg.row.cut ? cg.extent[i] : cg.ss.item_h;
	*up = *down = h * scale / 2;
}

// The reach at pos (Stack_steps over the body) and the items within it with any of them in the body (last < first:
// none).
static void carStackRange(float pos, int* first, int* last) {
	float sel_y = Stack_selectionY(cg.body_h, 0);
	cg.row.reach = Stack_steps(&cg.ss, car_n, pos, sel_y, 0, cg.body_h, carStackDy, &pos);
	Stack_visibleRange(&cg.ss, car_n, pos, cg.row.reach, sel_y, 0, cg.body_h, carStackDy, carStackExtent, &pos, first,
					   last);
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
	if (cg.row.cut)
		carStackHeights();
	carStackRange(pos, first, last);
	if (!cg.row.cut)
		return;
	for (int i = *first; i <= *last; i++) {
		CutPic pic;
		if (!carIsCard(i))
			carBoxart(i, carPath(i), &pic);
	}
	carStackHeights();
	carStackRange(pos, first, last);
}

// The rows' grounds over the stack's ends, rows [top, bottom) px: from the rows' ground (CarPicture_rowAlpha) to
// clear over STACK_EDGE_FADE_DP on a smoothstep under the top row while an item lies above the selection, and from
// clear to it over the bottom row's top while one follows. GPU sprites (a 1-px-wide strip per end stretched across
// the screen, made again as the ground eases) in sprite mode, else into the screen.
static void carStackGrounds(SDL_Surface* dst, int top, int bottom) {
	int band = View_dpPx(STACK_EDGE_FADE_DP);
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
	bool past[2] = {car_sel > 0, car_sel < car_n - 1};
	int y[2] = {top, bottom - band};
	SDL_Rect clip = {0, top, dst->w, bottom - top};
	for (int k = 0; k < 2; k++) {
		if (!past[k])
			continue;
		int strip_w = (k == 0 && top < barPx()) ? MenuTabs_topRowRight(dst->w) : dst->w;
		if (strip_w <= 0)
			continue;
		if (!car_frame.sprites) {
			for (int r = 0; r < band; r++)
				if (rows[k][r])
					UI_dimRect(dst, &(SDL_Rect){0, y[k] + r, strip_w, 1}, rows[k][r]);
			continue;
		}
		SDL_Texture* t = CarStrip_texture(&ground_strips[k], band, true, rows[k], ground);
		if (t)
			PLAT_spriteAdd(t, NULL, &(SDL_Rect){0, y[k], strip_w, band}, 255, &clip);
	}
}

// Stood on end: the items far to near (the selection lands on top) and the caption beside the selection, centred on
// it in the body, fading at the body's ends, then the rows' grounds over them; first..last: the items within reach.
static void carStackRender(SDL_Surface* dst, float pos, int* first, int* last) {
	float pd = pxPerDp();
	int top = barPx(), h = carBodyH(dst);
	int vis_top = MenuTabs_topRowKept() ? top : 0;
	int vis_h = top + h - vis_top;
	carStackLayout(pos, first, last);
	StackView_edgeFadeBegin(dst, vis_top, vis_h, pic_shown, car_frame.sprites);
	int order[STACK_ORDER_MAX];
	int count = Car_farToNear(pos, *first, *last, order, STACK_ORDER_MAX);
	float sel_y = cg.body_top + Stack_selectionY(cg.body_h, 0); // dp from the screen's top
	for (int j = 0; j < count; j++) {
		int i = order[j];
		float d = (float)i - pos, scale = Stack_item(&cg.ss, (float)i, pos).scale;
		float cy = sel_y + carStackDy(i, &pos);
		car_frame.selected = i == car_sel;
		if (cg.row.cut) {
			float a = Cut_alpha(d, cg.row.reach), w, ih;
			carCutSize(i, &w, &ih);
			if (a > 0)
				carCutAt(dst, i, w, ih, 0, cg.sg.cx, cy, scale, a, carStackWheelCard(i) ? 1.0f : carCutColour(d));
		} else {
			float a = Stack_cardAlpha(d, cg.row.reach);
			float w = cg.sg.w * scale * pd, ih = cg.sg.h * scale * pd;
			SDL_Rect r = {Stack_round(cg.sg.cx * pd - w / 2), Stack_round(cy * pd - ih / 2), (int)(w + 0.5f),
						  (int)(ih + 0.5f)};
			if (a > 0) // no black layer: the unlit ones grey instead (Appearance > Unselected art)
				carDrawCard(dst, i, r, a, 0.0f);
		}
		car_frame.selected = false;
	}
	CarCaption cap;
	carCaption(car_sel, 0, dst->w, false, &cap);
	int ch = 0;
	SDL_Surface* s = CarDraw_captionOrStandIn(&cap.spec, &ch, car_frame.sprites, &car_cap_wait);
	if (s) {
		int y = Stack_captionY(Stack_round(sel_y * pd), ch, top, h);
		car_frame.selected = true;
		carLayer(dst, s, (SDL_Rect){Stack_round(cg.sg.cap_x * pd), y, s->w, s->h}, 255, 0);
		car_frame.selected = false;
	}
	StackView_edgeFadeEnd(dst);
	carStackGrounds(dst, vis_top, vis_top + vis_h);
}

///////////////////////////////////////
// The Carousel's render, and the textures it builds ahead between frames (Home_prefetchStep)

// Prefetch (Home_prefetchStep) works for the last sprite frame's row: its selection and the items it drew, armed by
// each render (carRender), disarmed at each frame's start (carFrameBegin) and once everything ahead is built (or the
// row it was for is gone).
typedef struct {
	bool armed;
	int sel, n, screen_w;
	int first, last; // the items the frame drew within reach
	bool bar_focus;
	int bar_place;
} CarPrefetch;
static CarPrefetch car_pf = {0};
// The selection's neighbours (sel - 1, sel + 1) whose caption made ahead came without their game info, as of GameInfo's
// generation gen: not made again on this row until GameInfo has another result, so a row at rest doesn't ask the
// worker for the same info again on every frame.
static struct {
	bool lacks[2];
	unsigned gen;
} car_ahead_info;

void carFrameBegin(bool sprites) {
	CarFrame_begin(&car_frame, sprites);
	car_pf.armed = false; // armed again by a row drawn this frame
}

bool carAnimating(bool pic_mine) {
	bool lit = tweenTick(&home_car_lit.tw, CAR_LIT_MS);
	bool glide = tweenTick(&home_car_glide.tw, CAR_GLIDE_MS);
	bool focus = tweenTick(&focus_tw, CAR_LIT_MS);
	bool pic = pic_mine && CarPicture_animating();
	bool cap = CarDraw_captionOwed(&car_cap_wait); // the selection's caption being made between frames
	return lit || glide || focus || pic || cap || car_frame.waiting;
}

// The Carousel, across or stood on end; what a step shows next is made between frames (Home_prefetchStep).
void carRender(SDL_Surface* dst) {
	if (car_n <= 0)
		return;
	carGeo(dst);
	float pos = currentPos();
	CarLit_select(&home_car_lit, car_sel, car_snap);
	int first, last;
	if (cg.vert)
		carStackRender(dst, pos, &first, &last);
	else
		carRowRender(dst, pos, &first, &last);
	car_snap = false;
	// sprite frames only: what it builds is their textures, and a frame on the CPU draws under a context menu
	car_pf = (CarPrefetch){car_frame.sprites, car_sel, car_n, dst->w, first, last, bar_focus, bar_place};
	// another row (its selection, its items, the screen's width or the bar's focus): a texture that failed may be made,
	// and the neighbours' info is asked again
	int row[5] = {car_sel, car_n, dst->w, bar_focus, bar_focus ? bar_place : -1};
	Uint32 epoch = View_fnv(2166136261u, row, sizeof(row));
	if (epoch != car_warm.epoch) {
		CarWarm_reset(&car_warm, epoch);
		car_ahead_info.lacks[0] = car_ahead_info.lacks[1] = false;
	}
}

// Item i's caption made ahead (ahead: a neighbour's, its game info asked behind the selection's), then its texture
// (armed in sprite frames only); false when it stopped at the deadline. *lacks (when done): carCaption's.
static bool carPrefetchCaption(int i, bool ahead, Uint32 deadline, bool* lacks) {
	CarCaption cc;
	float beside_bottom;
	bool no_info = carRowCaption(i, (float)i, car_pf.screen_w, ahead, &cc, &beside_bottom);
	if (CarDraw_prefetchCaption(&cc.spec, true, deadline, &car_warm) != CAR_AHEAD_DONE)
		return false;
	*lacks = no_info;
	return true;
}

// Item i's looks made ahead (carItemLooks: its pictures asked for, its grey copy and Home's cards composed), then their
// textures; false when it stopped at the deadline.
static bool carPrefetchItem(int i, Uint32 deadline) {
	if (!CarJob_fits(deadline, CAR_JOB_ITEM))
		return false;
	Uint32 t0 = SDL_GetTicks();
	SDL_Surface* looks[4];
	int n = carItemLooks(i, looks);
	CarJob_done(CAR_JOB_ITEM, t0);
	for (int k = 0; k < n; k++)
		if (!CarWarm_texture(&car_warm, looks[k], deadline))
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
	if (cg.row.cut) {
		for (int at = sel - 1; at <= sel + 1; at++)
			if (at >= 0 && at < car_n && carCutInView(i, (float)at))
				return true;
		return false;
	}
	int first, last;
	Car_window((float)sel, car_n, cg.row.reach, &first, &last);
	Car_windowCap((float)sel, HOMEART_CARD_ROW_MAX, &first, &last);
	return i >= first - 1 && i <= last + 1;
}

bool Home_prefetchStep(Uint32 deadline) {
	if (!car_pf.armed)
		return false;
	// the row it was armed for is gone (another tab or layout, a rebuild, a new size, a moved selection): nothing until
	// the next render arms it again
	if (!Home_active() || !carousel() || !screen || screen->w != car_pf.screen_w || car_n != car_pf.n ||
		car_sel != car_pf.sel || bar_focus != car_pf.bar_focus || (bar_focus && bar_place != car_pf.bar_place)) {
		car_pf.armed = false;
		return false;
	}
	// not through the first part of a single step's slide (a held D-pad's retargets build the target's neighbours)
	if (!CarSlide_gate(&home_slide, CAR_PREFETCH_SLIDE_SHARE))
		return true;
	int sel = car_pf.sel;
	// the selection's own caption first when the frame showed an older one of it
	bool lacks;
	if (car_cap_wait.refresh) {
		if (!carPrefetchCaption(sel, false, deadline, &lacks))
			return true;
		CarDraw_captionRefreshed(&car_cap_wait);
	}
	// read before the neighbours ask: a result landing after their miss moves it
	unsigned gen = GameInfo_generation();
	if (gen != car_ahead_info.gen) {
		car_ahead_info.gen = gen;
		car_ahead_info.lacks[0] = car_ahead_info.lacks[1] = false;
	}
	for (int di = 1; di >= -1; di -= 2) {
		int k = di > 0;
		if (sel + di < 0 || sel + di >= car_n || car_ahead_info.lacks[k])
			continue;
		if (!carPrefetchCaption(sel + di, true, deadline, &lacks))
			return true;
		car_ahead_info.lacks[k] = lacks;
	}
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
