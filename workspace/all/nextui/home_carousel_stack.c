// Home's Carousel stood on end: its stack's geometry, its items and caption, and the rows' grounds over its ends.

#include "home_carousel_internal.h"

#include "api.h"
#include "config.h"

#include "carousel_draw.h"
#include "carousel_items.h"
#include "carousel_picture.h"
#include "carousel_place.h"
#include "cutout_place.h"
#include "menustyle_model.h"
#include "stack_model.h"
#include "stackview.h"
#include "ui_ease.h"
#include "ui_fade.h"
#include "view_common.h"

// The rows' grounds over the stack's ends (top, bottom), keyed on the ground's alpha (carStackGrounds)
static CarStrip ground_strips[2];

// Stood on end: the stack by Home's Art type (the cards, a Wheel's or a Mix's slot, or the box art's) at the left or,
// Vertical right, mirrored, centred in the body it is clipped to.
void carStackGeo(SDL_Surface* dst) {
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
void carStackRender(SDL_Surface* dst, float pos, int* first, int* last) {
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
