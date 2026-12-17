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
#include "carousel_picture.h"
#include "carousel_place.h"
#include "cutout_place.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "menustyle_model.h"
#include "rowview.h"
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
CarLit home_car_lit = {0};			 // which item is lit, easing as the selection moves
CarGlide home_car_glide = {0};		 // the caption height the row is placed by
float car_aspect[HOMECAR_MAX] = {0}; // a cut-out row's pictures' shapes once known (0: the Art type's usual)
static int car_aspect_art = -1;		 // the Art type car_aspect holds shapes for

bool car_sprites = false; // this frame draws the row as GPU sprites
// Textures made in a sprite frame: the selection's whenever it needs them, one other a frame (CarDraw_uploadAllowed);
// a look left without one is drawn a frame or two later (car_upload_waiting keeps the redraws coming) or made
// between frames first (Home_prefetchStep).
static bool car_draw_sel = false; // carLayer draws the selection's item or the caption
int car_uploads = 0;
bool car_upload_waiting = false;
// The selection's caption: in a sprite frame an older one of it may stand in while its own is made between frames
// (CarDraw_captionOrStandIn)
CarCaptionWait car_cap_wait = {0};
static SDL_Surface* car_edge = NULL; // a game card's ink edge at the selected card's size (Tiles_inkEdgeOverlay)

void carSurfacesFree(void) {
	GFX_freeSurfaceAndTexture(car_edge);
	car_edge = NULL;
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
		looksPush(&k, cachedCard(CARD_TITLE, i, cg.full_w, cg.full_h, 1), CarLit_of(&home_car_lit, i));
		looksDraw(dst, &k, r, alpha, 0);
		return;
	}
	if (pic) {
		float rf = rowFocus();
		looksPush(&k, carGreys(true) && grey ? grey : pic, 1.0f);
		looksPush(&k, carGreys(false) && grey ? grey : pic, rf);
		looksPush(&k, pic, CarLit_of(&home_car_lit, i));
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

// Whether the Backdrop picture shows behind item i once it is selected (a game's, Layouts > Home > Backdrop on): its
// caption's text shadow, the same made ahead for a neighbour as drawn once it is the selection.
static bool carPictureFor(int i) {
	return CFG_getHomeCarouselBackdrop() && !carIsCard(i) && carEntry(i);
}

// Item i's caption: its console over its name (Layouts > Home > Page title > Console), its name, then why it is on
// Home with the game's facts by Home's Info toggles as rows (the reason the one row kept when there is room for one).
// Stood on end, beside the stack: the name in up to STACK_CAPTION_NAME_LINES lines and every row, in the column from
// the stack's caption edge, its text against the stack, shadowed over a cut-out stack's picture side as a game list's.
// beside_left: where a caption beside a left-anchored item starts (dp). ahead: made ahead for a neighbour (its game
// info asked behind the selection's).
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
		name_lines = STACK_CAPTION_NAME_LINES;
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
int warm_nfailed = 0;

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
		CarGlide_to(&home_car_glide, CarDraw_captionH(&cap.spec), car_snap);
		if (cg.cut)
			sel_top = Cut_selTop(cg.box, cg.slot.row_h, cg.slot.cap_gap, CarGlide_value(&home_car_glide));
		else
			shift = Car_shift(&cg.place, CarGlide_value(&home_car_glide));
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
	int order[STACK_ORDER_MAX];
	int count = Car_farToNear(pos, *first, *last, order, STACK_ORDER_MAX);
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

///////////////////////////////////////
// The Carousel's render, and the textures it builds ahead between frames (Home_prefetchStep)

// Prefetch (Home_prefetchStep) works for the last sprite frame's row: its selection and the items it drew, armed by
// each render and disarmed once everything ahead is built (or the row it was for is gone).
CarPrefetch car_pf = {0};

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
