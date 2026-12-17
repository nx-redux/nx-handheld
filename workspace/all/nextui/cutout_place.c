// The cut-out Carousel's rows in dp: the centred one (the box art slot grown into the box and held to a share of the
// width, a Wheel's and a Mix's slot of their own shape, each picture spaced by its drawn width with the Portrait
// cards' gap, scale and taper) and the left-anchored one (each picture in a place of its own shape, the caption past
// the selected one's drawn edge). Pure, host-tested.

#include "cutout_place.h"

#include <math.h>
#include <stdlib.h>

static float clampf(float v, float lo, float hi) {
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

float Cut_slotScale(float box, float caption_h, float item_h) {
	if (item_h <= 0)
		return 1;
	float f = item_h / CUT_SPEC_H;
	float rest = CAR_RING_ROOM + CUT_CAPTION_GAP * f + caption_h;
	float fits = (box - 2 * CUT_SLOT_MARGIN - rest) / item_h;
	return fmaxf(1, fminf(fits, CUT_SLOT_MAX * CUT_SPEC_H / item_h));
}

// The slot's height fit: the slot, its ring room, the caption gap and the reserve fit the box.
static float slotFit(float box, float caption_h) {
	return Car_rowFactor(CUT_SPEC_H, box, CUT_CAPTION_GAP + caption_h);
}

float Cut_captionGap(float box, float caption_h) {
	return CAR_RING_ROOM + CUT_CAPTION_GAP * slotFit(box, caption_h);
}

CutRow Cut_rowPlace(int car_art, float box, float body_w, float caption_h, float usual_caption_h) {
	float f = slotFit(box, caption_h);
	float s = Cut_slotScale(box, caption_h, CUT_SPEC_H * f);
	float w = CUT_SPEC_W * f * s, h = CUT_SPEC_H * f * s;
	// held to a share of the width: a box art fitted in it no wider, and no taller than a placeholder case that wide
	float most = CUT_BOX_MAX_SHARE * body_w;
	if (w > most && w > 0) {
		h = fminf(h, most / CUT_PLACEHOLDER_ASPECT);
		w = most;
	}
	float cap_gap = Cut_captionGap(box, caption_h);
	// a wide picture's slot at a card's size: its caption gap is wider than a card's, counted in the reserve so the
	// block keeps its margins
	float more = fmaxf(0, cap_gap - CAR_CAPTION_GAP);
	if (car_art == CAROUSEL_ART_WHEEL) {
		w = Car_gamePlace(box, body_w, CAR_ASPECT_LANDSCAPE, caption_h + more, usual_caption_h + more).g.w;
		h = w / CUT_WHEEL_ASPECT;
	} else if (car_art == CAROUSEL_ART_MIX) {
		h = Car_gamePlace(box, body_w, 1, caption_h + more, usual_caption_h + more).g.h;
		w = h * CUT_MIX_ASPECT;
	}
	// spaced and stepped as the Portrait cards, so switching Art type between the two keeps the row's rhythm
	CarGeom p = Car_gamePlace(box, body_w, CAR_ASPECT_PORTRAIT, caption_h, usual_caption_h).g;
	CutRow r = {{w, h, p.scale, p.gap, p.taper}, h, cap_gap};
	return r;
}

float Cut_kindAspect(int car_art) {
	switch (car_art) {
	case CAROUSEL_ART_BOX2D:
		return CUT_PLACEHOLDER_ASPECT;
	case CAROUSEL_ART_WHEEL:
		return CUT_WHEEL_ASPECT;
	case CAROUSEL_ART_MIX:
		return CUT_MIX_ASPECT;
	default:
		return CUT_BOX3D_ASPECT;
	}
}

float Cut_drawnW(float slot_w, float slot_h, float aspect) {
	return aspect <= 0 ? slot_w : fminf(slot_w, slot_h * aspect);
}

float Cut_statAspect(int car_art) {
	// a square of a Wheel slot's height leaves a stat card's words too small to read
	return car_art == CAROUSEL_ART_WHEEL ? CAR_ASPECT_LANDSCAPE : 1;
}

// Item i's centre with the selection resting on k.
static float restDx(const CarGeom* g, int k, int i, const float* widths) {
	if (i == k)
		return 0;
	int dir = i > k ? 1 : -1;
	float x = widths[k] / 2 + g->gap;
	for (int j = k + dir; j != i; j += dir)
		x += widths[j] * Car_sideScale(g, (float)abs(j - k)) + g->gap;
	return dir * (x + widths[i] * Car_sideScale(g, (float)abs(i - k)) / 2);
}

float Cut_dx(const CarGeom* g, int i, float pos, const float* widths, int n) {
	if (n <= 1 || i < 0 || i >= n)
		return (i - pos) * ((n > 0 ? widths[0] : g->w) * g->scale + g->gap);
	int k0 = (int)clampf(floorf(pos), 0, n - 2);
	float f = pos - k0;
	return (1 - f) * restDx(g, k0, i, widths) + f * restDx(g, k0 + 1, i, widths);
}

float Cut_reach(const CarGeom* g, const float* widths, int n, float half_w) {
	CarGeom narrowest = *g;
	for (int i = 0; i < n; i++)
		narrowest.w = i == 0 ? widths[0] : fminf(narrowest.w, widths[i]);
	return Car_reach(&narrowest, half_w);
}

// A side item's alpha d steps out, before the last step's fade.
static float receded(float d) {
	return fmaxf(0.2f, 0.5f - 0.12f * (d - 1));
}

float Cut_alpha(float d, float reach) {
	d = fabsf(d);
	if (d >= reach)
		return 0;
	if (d <= 1)
		return 1 - 0.5f * d;
	if (d <= reach - 1)
		return receded(d);
	return receded(reach - 1) * (reach - d);
}

float Cut_saturation(float d) {
	return fmaxf(0, 1 - fabsf(d));
}

float Cut_nbTop(float box, float row_h) {
	return (box - row_h) / 2 + CAR_BLOCK_DROP;
}

float Cut_selTop(float box, float row_h, float cap_gap, float drawn_caption_h) {
	float under = drawn_caption_h > 0 ? cap_gap + drawn_caption_h : 0;
	float top = fmaxf((box - row_h - under) / 2, fminf(CAR_RING_ROOM, (box - row_h) / 2));
	return top + CAR_BLOCK_DROP;
}

CarLeft Cut_leftPlace(int car_art, float box, float body_w, float inset, float name_h, float row_h, float over_h) {
	float aspect = Cut_kindAspect(car_art);
	if (car_art == CAROUSEL_ART_MIX)
		return Car_leftPlace(box, body_w, aspect, inset, inset, name_h, row_h, 1, CAR_LEFT_MIX_SIDE_MIN, over_h);
	return Car_leftPlace(box, body_w, aspect, inset, inset, name_h, row_h, CAR_LEFT_CUTOUT_SHARE, CAR_LEFT_SIDE_MIN,
						 over_h);
}

void CarLeft_cutOutSize(const CarLeft* l, float aspect, float* w, float* h) {
	Car_cardInRoom(l->room_w, l->sel_h, aspect, w, h);
}

float CarLeft_cutOutCaptionLeft(const CarLeft* l, float sel_w) {
	return l->under ? l->caption_left : l->left + sel_w + CAR_LEFT_FIRST_GAP;
}

// Cut-out i's left edge with the selection resting on k.
static float restLeft(const CarLeft* l, int k, int i, const float* widths) {
	float x = l->left;
	if (i > k) {
		x += widths[k] + CAR_LEFT_FIRST_GAP;
		for (int j = k + 1; j < i; j++)
			x += widths[j] * l->side + CAR_LEFT_SIDE_GAP;
	} else {
		for (int j = k - 1; j >= i; j--)
			x -= widths[j] * l->side + CAR_LEFT_SIDE_GAP;
	}
	return x;
}

float CarLeft_cutOutLeft(const CarLeft* l, int i, float pos, const float* widths, int n) {
	if (n <= 1 || i < 0 || i >= n)
		return CarLeft_itemLeft(l, i - pos);
	int k0 = (int)clampf(floorf(pos), 0, n - 2);
	float f = pos - k0;
	return (1 - f) * restLeft(l, k0, i, widths) + f * restLeft(l, k0 + 1, i, widths);
}

float CarLeft_cutOutTop(const CarLeft* l, float d, float h) {
	return CarLeft_selBottom(l) - h * CarLeft_scale(l, d);
}

bool CarLeft_cutOutVisible(const CarLeft* l, int i, float pos, const float* widths, int n) {
	float x = CarLeft_cutOutLeft(l, i, pos, widths, n);
	float w = i >= 0 && i < n ? widths[i] : l->sel_w;
	return x + w * CarLeft_scale(l, i - pos) > 0 && x < l->body_w;
}

bool CarLeft_cutOutMoreAfter(const CarLeft* l, float at, const float* widths, int n) {
	if (n <= 0)
		return false;
	int last = n - 1;
	return CarLeft_cutOutLeft(l, last, at, widths, n) + widths[last] * CarLeft_scale(l, last - at) > l->body_w;
}

bool CarLeft_cutOutMoreBefore(const CarLeft* l, float at, const float* widths, int n) {
	return n > 0 && CarLeft_cutOutLeft(l, 0, at, widths, n) < 0;
}

float CarLeft_cutOutReach(const CarLeft* l, float narrowest) {
	CarLeft c = *l;
	c.sel_w = fminf(c.sel_w, narrowest);
	return CarLeft_reach(&c);
}
