// CarPlace (nextui/carousel_place.c): the Carousel's centred and left-anchored card rows per device, the item look,
// the caption's rows and text sizes, and when unselected cards go grey.
#include "../../nextui/carousel_place.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

// Line heights, dp: the caption font's line is 1.326 of its size.
#define NH (18 * 1.326f)
#define RH (14.4f * 1.326f)
#define SNH (16 * 1.326f)
#define SRH (12 * 1.326f)
#define OVER (RH + 3) // a line over the name

// Each device's box (the screen less its top and bottom rows) and width, dp.
#define BRICK_BOX 280.0f
#define BRICK_W 477.867f
#define BP_BOX 351.68f
#define BP_W 573.44f
#define SPS_BOX 369.6f
#define SPS_W 796.444f

#define SQUARE 1.0f

static bool near(float a, float b) {
	return fabsf(a - b) < 0.01f;
}

static const CarGeom G = {211.765f, 211.765f, 0.75f, 14.118f, 0.8f};

static void side_scale(void) {
	assert(near(Car_sideScale(&G, 0.5f), 0.875f));
	assert(near(Car_sideScale(&G, 1), 0.75f));
	assert(near(Car_sideScale(&G, 1.5f), 0.6708f));
	assert(near(Car_sideScale(&G, 2), 0.6f));
	assert(near(Car_sideScale(&G, 3), 0.48f));
	assert(near(Car_sideScale(&G, 5), 0.48f)); // held past the taper steps
	assert(near(Car_restDx(&G, 0.5f), 99.706f));
	assert(near(Car_restDx(&G, 1), 199.412f));
	assert(near(Car_restDx(&G, 1.5f), 281.613f));
	assert(near(Car_restDx(&G, 2), 355.880f));
	assert(near(Car_restDx(&G, 3.5f), 541.761f));
	assert(near(Car_restDx(&G, 4), 599.646f));
}

static void item(void) {
	CarItem it = Car_item(&G, 0.5f, 4);
	assert(near(it.dim, 0.30f) && near(it.alpha, 1) && it.visible);
	it = Car_item(&G, -1.5f, 4);
	assert(near(it.dx, -281.613f) && near(it.dim, 0.675f));
	it = Car_item(&G, 2.5f, 4);
	assert(near(it.dim, 0.825f));
	it = Car_item(&G, 3.5f, 4);
	assert(near(it.alpha, 0.5f) && near(it.dim, 0.85f) && it.visible);
	it = Car_item(&G, 4, 4);
	assert(!it.visible);
}

static void card_in_room(void) {
	float w, h;
	Car_cardInRoom(200, 100, 1, &w, &h);
	assert(near(w, 100) && near(h, 100));
	Car_cardInRoom(200, 100, 4, &w, &h);
	assert(near(w, 200) && near(h, 50));
	Car_cardInRoom(200, 100, 2.0f / 3.0f, &w, &h);
	assert(near(w, 66.667f) && near(h, 100));
	assert(fabsf(Car_rowFactor(240, 280, 16 + 21.216f + 18.912f) - 0.91613f) < 0.0001f);
}

// A game list's place with its caption rows counted from the box, as the list draws it.
static CarPlace game(float box, float w, float aspect, float name_h, float row_h, int* rows) {
	*rows = Car_captionRowCount(box, w, aspect, name_h, row_h);
	return Car_gamePlace(box, w, aspect, Car_captionH(name_h, row_h, *rows), Car_captionH(name_h, row_h, 1));
}

static void game_place(void) {
	int rows;
	CarPlace p = game(BP_BOX, BP_W, SQUARE, NH, RH, &rows);
	assert(rows == 1 && near(p.g.w, 211.765f) && near(p.g.h, 211.765f) && near(p.g.gap, 14.118f));
	assert(near(p.sel_top, 45.976f) && near(p.caption_top, 273.741f) && !p.per_game);
	p = game(BP_BOX, BP_W, SQUARE, NH + OVER, RH, &rows);
	assert(near(p.g.w, 205.623f) && near(p.sel_top, 38.000f) && near(p.caption_top, 259.623f));
	p = game(BP_BOX, BP_W, CAR_ASPECT_LANDSCAPE, NH, RH, &rows);
	assert(rows == 3 && near(p.caption_h, 90.151f) && near(p.g.w, 300) && near(p.g.h, 140.217f));
	assert(near(p.sel_top, 59.656f) && near(p.caption_top, 215.873f) && p.per_game);
	p = game(BP_BOX, BP_W, CAR_ASPECT_PORTRAIT, NH, RH, &rows);
	assert(near(p.g.w, 141.176f) && near(p.g.h, 211.765f));

	p = game(SPS_BOX, SPS_W, SQUARE, NH, RH, &rows);
	assert(rows == 2 && near(p.sel_top, 43.889f) && near(p.caption_top, 271.654f));
	p = game(SPS_BOX, SPS_W, SQUARE, NH + OVER, RH, &rows);
	assert(rows == 1);
	p = game(SPS_BOX, SPS_W, CAR_ASPECT_LANDSCAPE, NH, RH, &rows);
	assert(rows == 3 && near(p.sel_top, 68.616f) && near(p.caption_top, 224.833f));
	p = game(SPS_BOX, SPS_W, CAR_ASPECT_PORTRAIT, NH, RH, &rows);
	assert(rows == 2);

	p = game(BRICK_BOX, BRICK_W, SQUARE, SNH, SRH, &rows);
	assert(near(p.g.w, 161.872f) && near(p.g.h, 161.872f) && near(p.sel_top, 38.0f) && near(p.caption_top, 215.872f));
	p = game(BRICK_BOX, BRICK_W, CAR_ASPECT_LANDSCAPE, SNH, SRH, &rows);
	assert(rows == 2 && near(p.g.w, 286.720f) && near(p.g.h, 134.010f));
}

static void shift(void) {
	int rows;
	CarPlace p = game(SPS_BOX, SPS_W, CAR_ASPECT_LANDSCAPE, NH, RH, &rows);
	assert(near(Car_shift(&p, Car_captionH(NH, RH, 1)), 22.094f));
	assert(near(Car_shift(&p, 0), 0)); // not measured yet
	p = game(BP_BOX, BP_W, SQUARE, NH, RH, &rows);
	assert(near(Car_shift(&p, Car_captionH(NH, RH, 1)), 0)); // a one-row reserve never moves
	assert(near(Car_shift(&p, 10), 0));
}

static void side_top(void) {
	int rows;
	CarPlace p = game(BP_BOX, BP_W, SQUARE, NH, RH, &rows);
	assert(near(Car_cardTop(&p, 1), 61.859f));
	assert(near(Car_sideTop(0, 100, 0.2f), 7.5f));	// the drop wins
	assert(near(Car_sideTop(0, 100, 0.95f), 2.5f)); // the bottom limit wins
}

static void reach(void) {
	int rows;
	CarPlace p = game(BP_BOX, BP_W, SQUARE, NH, RH, &rows);
	assert(Car_reach(&p.g, 286.72f) == 4);
	const CarGeom portrait = {141.176f, 211.765f, 0.75f, 14.118f, 0.8f};
	assert(Car_reach(&portrait, 398.222f) == 6);
}

static void window(void) {
	int first, last;
	Car_window(2.5f, 10, 4, &first, &last);
	assert(first == 0 && last == 6);
	Car_window(0, 0, 4, &first, &last);
	assert(last < first);
	Car_window(9, 10, 6, &first, &last);
	assert(first == 4 && last == 9);
	// drawn far to near: the farthest from pos first, the nearest (the selection) last
	int order[8];
	int n = Car_farToNear(2.25f, 0, 5, order, 8);
	assert(n == 6 && order[0] == 5 && order[1] == 0 && order[2] == 4 && order[3] == 1 && order[4] == 3 &&
		   order[5] == 2);
	assert(Car_farToNear(3, 0, 9, order, 4) == 4); // at most max, from first on
	assert(Car_farToNear(3, 5, 4, order, 8) == 0); // none
	// capped to the pool: the items nearest pos kept, the far end trimmed first
	first = 0, last = 20;
	Car_windowCap(4, 6, &first, &last);
	assert(first == 1 && last == 6);
	first = 0, last = 5;
	Car_windowCap(2, 16, &first, &last);
	assert(first == 0 && last == 5); // within the cap: as it was
	first = 0, last = -1;
	Car_windowCap(0, 16, &first, &last);
	assert(last < first); // none stays none
}

static bool order_is(const int* order, int n, const int* want) {
	for (int i = 0; i < n; i++)
		if (order[i] != want[i])
			return false;
	return true;
}

// The items within reach (4) of pos, capped to the nearest, far to near, and the window's ends.
static void window_order(void) {
	int order[CAR_ORDER_MAX], first, last;
	// no items: none; one: it, whatever the cap
	assert(Car_windowOrder(2.5f, 0, 4, 2, order, CAR_ORDER_MAX, &first, &last) == 0 && last < first);
	assert(Car_windowOrder(9.9f, 1, 4, 16, order, CAR_ORDER_MAX, &first, &last) == 1 && first == 0 && last == 0);
	assert(order[0] == 0);
	// at the start: the window 0..3; a cap below it keeps the nearest
	assert(Car_windowOrder(0, 10, 4, 16, order, CAR_ORDER_MAX, &first, &last) == 4 && first == 0 && last == 3);
	assert(order_is(order, 4, (const int[]){3, 2, 1, 0}));
	assert(Car_windowOrder(0, 10, 4, 2, order, CAR_ORDER_MAX, &first, &last) == 2 && first == 0 && last == 1);
	assert(order_is(order, 2, (const int[]){1, 0}));
	// mid-slide: the window 0..6, the farthest first; capped to 3, the far end trimmed first
	assert(Car_windowOrder(2.5f, 10, 4, 16, order, CAR_ORDER_MAX, &first, &last) == 7 && first == 0 && last == 6);
	assert(order_is(order, 7, (const int[]){6, 5, 0, 1, 4, 3, 2}));
	assert(Car_windowOrder(2.5f, 10, 4, 3, order, CAR_ORDER_MAX, &first, &last) == 3 && first == 1 && last == 3);
	assert(order_is(order, 3, (const int[]){1, 2, 3}));
	// near the end: the window 6..9
	assert(Car_windowOrder(9.9f, 10, 4, 16, order, CAR_ORDER_MAX, &first, &last) == 4 && first == 6 && last == 9);
	assert(order_is(order, 4, (const int[]){6, 7, 8, 9}));
	assert(Car_windowOrder(9.9f, 10, 4, 2, order, CAR_ORDER_MAX, NULL, NULL) == 2 && order_is(order, 2, (const int[]){8, 9}));
	// at most max, from the window's first on
	assert(Car_windowOrder(2.5f, 10, 4, 16, order, 3, &first, &last) == 3 && first == 0 && last == 6);
	assert(order_is(order, 3, (const int[]){0, 1, 2}));
}

static CarLeft brick_left(float aspect, float share, float side_min, float over_h) {
	return Car_leftPlace(BRICK_BOX, BRICK_W, aspect, 20, 20, SNH, RH, share, side_min, over_h);
}

static void left_place(void) {
	CarLeft l = brick_left(SQUARE, CAR_LEFT_SQUARE_SHARE, CAR_LEFT_SIDE_MIN, 0);
	assert(near(l.sel_w, 219.819f) && near(l.sel_h, 219.819f) && near(l.sel_top, 30.091f) && near(l.side, 0.6177f));
	assert(near(l.caption_left, 255.819f) && l.caption_rows == 1 && l.name_lines == 2 && !l.under);
	assert(near(CarLeft_rowTop(&l), 114.117f) && near(CarLeft_captionBottom(&l), 100.617f));
	l = brick_left(SQUARE, CAR_LEFT_SQUARE_SHARE, CAR_LEFT_SIDE_MIN, OVER);
	assert(near(l.side, 0.517f) && near(CarLeft_captionBottom(&l), 122.711f));

	l = brick_left(CAR_ASPECT_PORTRAIT, 1, CAR_LEFT_SIDE_MIN, 0);
	assert(near(l.sel_w, 170) && near(l.sel_h, 255) && near(l.sel_top, 12.5f) && near(l.side, 0.645f));

	l = brick_left(CAR_ASPECT_LANDSCAPE, 1, CAR_LEFT_SIDE_MIN, 0);
	assert(l.under && near(l.sel_w, 383.161f) && near(l.sel_h, 179.086f) && near(l.sel_top, 23.034f));
	assert(near(l.side, 0.65f) && near(l.caption_left, 20) && near(l.caption_top, 223.155f) && l.name_lines == 1);
	l = brick_left(CAR_ASPECT_LANDSCAPE, 1, CAR_LEFT_SIDE_MIN, OVER);
	assert(l.under && near(l.sel_w, 342.980f) && near(l.sel_h, 160.306f) && near(l.caption_top, 202.165f));

	l = brick_left(4.0f / 3.0f, 1, CAR_LEFT_MIX_SIDE_MIN, 0); // Mix
	assert(!l.under && near(l.sel_w, 238.933f) && near(l.sel_h, 179.2f) && near(l.sel_top, 50.4f));
	assert(near(l.side, 0.531f));
	l = brick_left(4.0f / 3.0f, 1, CAR_LEFT_MIX_SIDE_MIN, OVER);
	assert(near(l.side, 0.408f));

	l = brick_left(0.8f, CAR_LEFT_CUTOUT_SHARE, CAR_LEFT_SIDE_MIN, 0); // 3D box
	assert(near(l.sel_w, 179.52f) && near(l.sel_h, 224.4f) && near(l.sel_top, 27.8f) && near(l.side, 0.586f));
}

static void left_items(void) {
	CarLeft l = brick_left(SQUARE, CAR_LEFT_SQUARE_SHARE, CAR_LEFT_SIDE_MIN, 0);
	assert(near(CarLeft_itemLeft(&l, -1), -127.792f));
	assert(near(CarLeft_itemLeft(&l, 0.5f), 137.909f));
	assert(near(CarLeft_itemLeft(&l, 1), 255.819f));
	assert(near(CarLeft_itemLeft(&l, 2), 403.611f));
	assert(near(CarLeft_itemTop(&l, 1), 114.117f));
	assert(!CarLeft_visible(&l, -2) && CarLeft_visible(&l, -1));
	assert(CarLeft_reach(&l) == 4);
	assert(CarLeft_moreAfter(&l, 0, 3) && !CarLeft_moreAfter(&l, 0, 2));
	assert(!CarLeft_moreBefore(&l, 0, 5) && CarLeft_moreBefore(&l, 2, 5));
	assert(near(CarLeft_dim(&l, 0.5f), 0.3f) && near(CarLeft_dim(&l, -2), 0.6f));
}

static void peek(void) {
	assert(fabsf(Car_leftPeekScale(0.65f, 200, 300, CAR_LEFT_SIDE_MIN) - 0.62f) < 0.006f);
	assert(near(Car_leftPeekScale(0.65f, 100, 10, CAR_LEFT_SIDE_MIN), 0.65f)); // none found: the cap
}

static void text(void) {
	CarText t = Car_centredText(true);
	assert(near(t.name_dp, 16) && near(t.info_dp, 12));
	t = Car_centredText(false);
	assert(near(t.name_dp, 19.2f) && near(t.info_dp, 14.4f));
	t = Car_leftText();
	assert(near(t.name_dp, 19.2f) && near(t.info_dp, 14.4f));
	t = Car_stackText();
	assert(near(t.name_dp, 19.2f) && near(t.info_dp, 14.4f));
}

static void greys(void) {
	assert(!Car_unselectedGreys(UNSELECTED_ART_ROW_FOCUS, true));
	assert(Car_unselectedGreys(UNSELECTED_ART_ROW_FOCUS, false));
	assert(!Car_unselectedGreys(UNSELECTED_ART_FULL_COLOUR, true));
	assert(!Car_unselectedGreys(UNSELECTED_ART_FULL_COLOUR, false));
	assert(Car_unselectedGreys(UNSELECTED_ART_GREYSCALE, true));
	assert(Car_unselectedGreys(UNSELECTED_ART_GREYSCALE, false));
}

static void card_aspect(void) {
	assert(near(Car_cardAspect(CAROUSEL_ART_SQUARE), 1));
	assert(near(Car_cardAspect(CAROUSEL_ART_LANDSCAPE), 920.0f / 430.0f));
	assert(near(Car_cardAspect(CAROUSEL_ART_PORTRAIT), 2.0f / 3.0f));
	// a cut-out's place in a card row (Home's stat cards) is square
	assert(near(Car_cardAspect(CAROUSEL_ART_BOX3D), 1));
	assert(near(Car_cardAspect(CAROUSEL_ART_WHEEL), 1));
}

int main(void) {
	side_scale();
	item();
	card_in_room();
	game_place();
	shift();
	side_top();
	reach();
	window();
	window_order();
	left_place();
	left_items();
	peek();
	text();
	greys();
	card_aspect();
	printf("test_carousel_place: all passed\n");
	return 0;
}
