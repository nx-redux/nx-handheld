// The Carousel's card row in dp: the centred row (the selected card mid-screen, side cards tapering out to both
// edges, its caption under it) and the left-anchored one (the selected card at the left inset, one size of side card
// running right, its caption beside or under it); the items' look, the caption's rows and text sizes, and when the
// unselected cards go grey. Positions are floats, so a slide through fractional positions moves every card
// continuously. Pure, host-tested.

#include "carousel_place.h"

#include <math.h>

static float clampf(float v, float lo, float hi) {
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

static CarGeom scaled(CarGeom g, float f) {
	g.w *= f;
	g.h *= f;
	g.gap *= f;
	return g;
}

float Car_sideScale(const CarGeom* g, float d) {
	if (d <= 1)
		return 1 + (g->scale - 1) * d;
	return g->scale * powf(g->taper, fminf(d, CAR_TAPER_STEPS) - 1);
}

float Car_restDx(const CarGeom* g, float d) {
	float first = g->w / 2 + g->gap + g->w * g->scale / 2;
	float x = first * fminf(d, 1);
	if (d > 1) {
		// the integral of the side widths and gaps over 1..d, held from the taper steps on
		float b = fminf(d, CAR_TAPER_STEPS) - 1;
		float widths = g->taper == 1 ? b : (powf(g->taper, b) - 1) / logf(g->taper);
		x += g->w * g->scale * widths + g->gap * b;
	}
	if (d > CAR_TAPER_STEPS)
		x += (g->w * Car_sideScale(g, CAR_TAPER_STEPS) + g->gap) * (d - CAR_TAPER_STEPS);
	return x;
}

CarItem Car_item(const CarGeom* g, float distance, float reach) {
	float d = fabsf(distance);
	CarItem it;
	it.dx = (distance < 0 ? -1 : 1) * Car_restDx(g, d);
	it.scale = Car_sideScale(g, d);
	it.dim = d <= 1 ? CAR_DIM_NEAR * d : fminf(CAR_DIM_MAX, CAR_DIM_BASE + CAR_DIM_STEP * d);
	// faded over the last step, so an item past the edge never pops
	it.alpha = d <= reach - 1 ? 1 : reach - d;
	it.visible = d < reach;
	return it;
}

float Car_cardAspect(int car_art) {
	if (car_art == CAROUSEL_ART_LANDSCAPE)
		return CAR_ASPECT_LANDSCAPE;
	if (car_art == CAROUSEL_ART_PORTRAIT)
		return CAR_ASPECT_PORTRAIT;
	return 1;
}

void Car_cardInRoom(float room_w, float room_h, float aspect, float* w, float* h) {
	if (aspect >= room_w / room_h) {
		*w = room_w;
		*h = room_w / aspect;
	} else {
		*w = room_h * aspect;
		*h = room_h;
	}
}

float Car_rowFactor(float item_h, float box, float caption) {
	return clampf((box - CAR_RING_ROOM - caption) / item_h, 0, 1);
}

// The centred row in a box with caption dp of caption room under it, on a body body_w wide (<= 0: no width cap): the
// spec row fitted, no wider than CAR_MAX_W nor CAR_TILE_MAX_SHARE of the body, its card the aspect shape inside that
// room (aspect <= 0: the wide card).
static CarGeom Car_rowPlace(float box, float caption, float body_w, float aspect) {
	CarGeom spec = {CAR_SPEC_W, CAR_SPEC_H, CAR_SPEC_SCALE, CAR_SPEC_GAP, 1};
	CarGeom g = scaled(spec, Car_rowFactor(CAR_SPEC_H, box, caption));
	g = scaled(g, fminf(1, CAR_MAX_W / g.w));
	g.scale = CAR_SIDE_SCALE;
	g.taper = CAR_TAPER;
	if (body_w > 0)
		g = scaled(g, fminf(1, CAR_TILE_MAX_SHARE * body_w / g.w));
	// the card's shape inside the wide card's room, so the row's gaps and scales stay
	if (aspect > 0)
		Car_cardInRoom(g.w, g.h, aspect, &g.w, &g.h);
	return g;
}

CarPlace Car_gamePlace(float box, float body_w, float aspect, float caption_h, float usual_caption_h) {
	// the card sized for a one-row caption, so the row count changes it only through the height cap
	CarGeom base = Car_rowPlace(box, CAR_CAPTION_GAP + usual_caption_h, body_w, aspect);
	// the drop takes from the margin under the block: kept on both sides, so neither falls under the margin
	float h_max = box - 2 * (CAR_BLOCK_MARGIN + CAR_BLOCK_DROP) - CAR_CAPTION_GAP - caption_h;
	CarPlace p;
	p.g = base.h > h_max ? scaled(base, fmaxf(0, h_max / base.h)) : base;
	p.sel_top = (box - p.g.h - CAR_CAPTION_GAP - caption_h) / 2 + CAR_BLOCK_DROP;
	p.caption_top = p.sel_top + p.g.h + CAR_CAPTION_GAP;
	p.caption_h = caption_h;
	p.per_game = caption_h > usual_caption_h + 0.01f;
	return p;
}

float Car_shift(const CarPlace* p, float drawn_h) {
	if (!p->per_game || drawn_h <= 0)
		return 0;
	return (p->caption_h - drawn_h) / 2;
}

float Car_sideTop(float sel_top, float item_h, float scale) {
	// the side cards stand on a line a little under the middle, never past the selected card's bottom
	float centre = fminf(sel_top + item_h * (0.5f + CAR_SIDE_DROP), sel_top + item_h - item_h * scale / 2);
	return centre - item_h / 2;
}

float Car_cardTop(const CarPlace* p, float d) {
	return Car_sideTop(p->sel_top, p->g.h, Car_sideScale(&p->g, d));
}

float Car_captionH(float name_h, float row_h, int rows) {
	return name_h + rows * (CAR_ROW_GAP + row_h);
}

int Car_captionRowCount(float box, float body_w, float aspect, float name_h, float row_h) {
	float usual = Car_rowPlace(box, CAR_CAPTION_GAP + Car_captionH(name_h, row_h, 1), body_w, aspect).h;
	for (int rows = CAR_CAPTION_MAX_ROWS; rows >= 2; rows--) {
		float spare = (box - usual - CAR_CAPTION_GAP - Car_captionH(name_h, row_h, rows)) / 2;
		if (spare >= CAR_BLOCK_MARGIN + CAR_BLOCK_DROP - 0.01f)
			return rows;
	}
	return 1;
}

float Car_reach(const CarGeom* g, float half_w) {
	int n = 1;
	while (n < CAR_REACH_MAX && Car_restDx(g, n) - g->w * Car_sideScale(g, n) / 2 < half_w)
		n++;
	return fmaxf(CAR_REACH_MIN, n + 1);
}

void Car_window(float pos, int count, float reach, int* first, int* last) {
	if (count <= 0) {
		*first = 0;
		*last = -1;
		return;
	}
	*first = (int)clampf((int)floorf(pos - reach) + 1, 0, count - 1);
	*last = (int)clampf((int)ceilf(pos + reach) - 1, 0, count - 1);
}

void Car_windowCap(float pos, int max, int* first, int* last) {
	if (max < 1)
		max = 1;
	while (*last - *first + 1 > max) {
		if (pos - *first > *last - pos)
			(*first)++;
		else
			(*last)--;
	}
}

int Car_farToNear(float pos, int first, int last, int* order, int max) {
	int count = 0;
	for (int i = first; i <= last && count < max; i++)
		order[count++] = i;
	for (int a = 0; a < count; a++) {
		for (int b = a + 1; b < count; b++) {
			if (fabsf(order[b] - pos) > fabsf(order[a] - pos)) {
				int t = order[a];
				order[a] = order[b];
				order[b] = t;
			}
		}
	}
	return count;
}

int Car_windowOrder(float pos, int n, float reach, int cap, int* order, int max, int* first, int* last) {
	int f, l;
	Car_window(pos, n, reach, &f, &l);
	Car_windowCap(pos, cap, &f, &l);
	if (first)
		*first = f;
	if (last)
		*last = l;
	return Car_farToNear(pos, f, l, order, max);
}

float Car_leftPeekScale(float cap, float sel_w, float room, float min) {
	// the fade then lies over part of a card that reads as the next game, never over a gap or a sliver
	for (float s = cap; s >= min - 1e-4f; s -= 0.005f) {
		float w = sel_w * s;
		float shown = fmodf(room, w + CAR_LEFT_SIDE_GAP);
		if (shown >= CAR_LEFT_PEEK && shown <= w - CAR_LEFT_PEEK)
			return s;
	}
	return cap;
}

// A wide card's: the selected card at the inset with the caption under it (one name line and a kept info row, so the
// card never moves from game to game). The card fills the box with title-to-card, card-to-name and info-to-tabs at
// the page's rhythm, then shrinks to CAR_LEFT_WIDE_CARD_SHARE of that, the freed room shared by the three gaps.
static CarLeft underPlace(float box, float body_w, float aspect, float inset_start, float inset_end, float name_h,
						  float row_h) {
	float top = CAR_LEFT_CARD_MARGIN;
	float caption = CAR_LEFT_UNDER_NAME_GAP + name_h + CAR_ROW_GAP + row_h;
	float fit = fmaxf(0, box - top - caption - CAR_LEFT_UNDER_BOTTOM);
	float room_w = fmaxf(0, body_w - inset_start - inset_end);
	// never wider than a Landscape card: a wide logo filling the width would outweigh its caption
	float card_w, unused;
	Car_cardInRoom(room_w, fit * CAR_LEFT_WIDE_CARD_SHARE, CAR_ASPECT_LANDSCAPE, &card_w, &unused);
	CarLeft l;
	Car_cardInRoom(card_w, fit * CAR_LEFT_WIDE_CARD_SHARE, aspect, &l.sel_w, &l.sel_h);
	float spare = (fit - l.sel_h) / 3;
	l.left = inset_start;
	l.sel_top = top + spare;
	l.side = Car_leftPeekScale(CAR_LEFT_SIDE_SCALE, l.sel_w, body_w - (inset_start + l.sel_w + CAR_LEFT_FIRST_GAP),
							   CAR_LEFT_SIDE_MIN);
	l.caption_left = inset_start;
	l.caption_top = l.sel_top + l.sel_h + spare + CAR_LEFT_UNDER_NAME_GAP;
	l.caption_rows = 1;
	l.name_lines = 1;
	l.body_w = body_w;
	l.room_w = card_w;
	l.under = true;
	return l;
}

// The caption's room above the side cards for lines name lines and info info rows.
static float leftNeed(int lines, int info, float name_h, float row_h) {
	return CAR_LEFT_CAPTION_DROP + lines * name_h + CAR_LEFT_CAPTION_ROW_GAP + info * (CAR_ROW_GAP + row_h);
}

static float leftSideFor(float need, float sel_h) {
	return sel_h <= 0 ? CAR_LEFT_SIDE_SCALE : fminf(CAR_LEFT_SIDE_SCALE, 1 - need / sel_h);
}

CarLeft Car_leftPlace(float box, float body_w, float aspect, float inset_start, float inset_end, float name_h,
					  float row_h, float share, float side_min, float over_h) {
	if (aspect <= 0)
		aspect = CAR_ASPECT_WIDE;
	float w, h;
	Car_cardInRoom(CAR_LEFT_CARD_MAX_SHARE * body_w * share, fmaxf(0, box - 2 * CAR_LEFT_CARD_MARGIN) * share, aspect,
				   &w, &h);
	// the caption's room above the side cards, most wanted first; the first that keeps the side cards at side_min wins
	static const int choices[][2] = {{CAR_LEFT_NAME_LINES, 1}, {CAR_LEFT_NAME_LINES, 0}, {1, 1}, {1, 0}};
	int lines = 0, rows = 0;
	for (int i = 0; i < 4; i++) {
		if (leftSideFor(leftNeed(choices[i][0], choices[i][1], name_h, row_h), h) >= side_min) {
			lines = choices[i][0];
			rows = choices[i][1];
			break;
		}
	}
	// no room beside the card for the info row: the card is too wide for a caption there
	if (lines == 0 || rows == 0)
		return underPlace(box, body_w, aspect, inset_start, inset_end, name_h + over_h, row_h);
	CarLeft l;
	l.left = inset_start;
	l.sel_top = (box - h) / 2;
	l.sel_w = w;
	l.sel_h = h;
	l.caption_left = inset_start + w + CAR_LEFT_FIRST_GAP;
	l.side = Car_leftPeekScale(fmaxf(0, leftSideFor(leftNeed(lines, rows, name_h, row_h) + over_h, h)), w,
							   body_w - l.caption_left, side_min);
	l.caption_top = l.sel_top + CAR_LEFT_CAPTION_DROP;
	l.caption_rows = rows;
	l.name_lines = lines;
	l.body_w = body_w;
	l.room_w = CAR_LEFT_CARD_MAX_SHARE * body_w;
	l.under = false;
	return l;
}

float CarLeft_selBottom(const CarLeft* l) {
	return l->sel_top + l->sel_h;
}

float CarLeft_rowTop(const CarLeft* l) {
	return CarLeft_selBottom(l) - l->sel_h * l->side;
}

float CarLeft_captionBottom(const CarLeft* l) {
	// on the side cards, so a one-line name leaves the gap above them unchanged
	return CarLeft_rowTop(l) - CAR_LEFT_CAPTION_ROW_GAP;
}

float CarLeft_scale(const CarLeft* l, float d) {
	return 1 + (l->side - 1) * fminf(fabsf(d), 1);
}

float CarLeft_itemLeft(const CarLeft* l, float d) {
	float side_step = l->sel_w * l->side + CAR_LEFT_SIDE_GAP;
	if (d <= 0)
		return l->left + d * side_step;
	if (d <= 1)
		return l->left + d * (l->sel_w + CAR_LEFT_FIRST_GAP);
	return l->left + l->sel_w + CAR_LEFT_FIRST_GAP + (d - 1) * side_step;
}

float CarLeft_itemTop(const CarLeft* l, float d) {
	return CarLeft_selBottom(l) - l->sel_h * CarLeft_scale(l, d);
}

bool CarLeft_visible(const CarLeft* l, float d) {
	float x = CarLeft_itemLeft(l, d);
	return x + l->sel_w * CarLeft_scale(l, d) > 0 && x < l->body_w;
}

float CarLeft_dim(const CarLeft* l, float d) {
	(void)l;
	return CAR_DIM_NEAR * fminf(fabsf(d), 1);
}

float CarLeft_reach(const CarLeft* l) {
	int n = 1;
	while (n < CAR_REACH_MAX && CarLeft_itemLeft(l, n) < l->body_w)
		n++;
	return fmaxf(CAR_REACH_MIN, n + 1);
}

bool CarLeft_moreAfter(const CarLeft* l, float at, int count) {
	if (count <= 0)
		return false;
	float d = count - 1 - at;
	return CarLeft_itemLeft(l, d) + l->sel_w * CarLeft_scale(l, d) > l->body_w;
}

bool CarLeft_moreBefore(const CarLeft* l, float at, int count) {
	return count > 0 && CarLeft_itemLeft(l, -at) < 0;
}

CarText Car_centredText(bool small_screen) {
	if (small_screen)
		return (CarText){CAR_SMALL_NAME_DP, CAR_SMALL_NAME_DP * CAR_SMALL_INFO_SHARE};
	return (CarText){CAR_NAME_DP, CAR_NAME_DP * CAR_INFO_SHARE};
}

CarText Car_leftText(void) {
	return (CarText){CAR_LEFT_NAME_DP, CAR_STACK_INFO_DP};
}

CarText Car_stackText(void) {
	return (CarText){CAR_NAME_DP, CAR_STACK_INFO_DP};
}

bool Car_unselectedGreys(int unselected_art, bool row_focused) {
	switch (unselected_art) {
	case UNSELECTED_ART_FULL_COLOUR:
		return false;
	case UNSELECTED_ART_GREYSCALE:
		return true;
	default: // Row focus
		return !row_focused;
	}
}
