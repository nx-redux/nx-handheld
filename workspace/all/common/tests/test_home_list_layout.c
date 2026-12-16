// Home's List and Minimal rows (nextui/home_list_layout.h): the row order with the shelves, the selection clamp, the
// outlined reason tag and the Minimal's glide.
#include "../../nextui/home_list_layout.h"
#include <assert.h>
#include <stdio.h>

// Continue, then the games in pin order.
static void row_order(void) {
	assert(HomeList_count(0, 0) == 1);
	assert(HomeList_count(3, 0) == 4);
	HomeListItem it = HomeList_item(0, 3, 0);
	assert(it.kind == HOMELIST_CONTINUE && it.ref == 0);
	it = HomeList_item(1, 3, 0);
	assert(it.kind == HOMELIST_GAME && it.ref == 0);
	it = HomeList_item(3, 3, 0);
	assert(it.kind == HOMELIST_GAME && it.ref == 2);
	// out of range reads as the nearest row
	it = HomeList_item(9, 1, 0);
	assert(it.kind == HOMELIST_GAME && it.ref == 0);
	it = HomeList_item(-1, 1, 0);
	assert(it.kind == HOMELIST_CONTINUE);
}

static void clamp(void) {
	assert(HomeList_clampSel(4, 2, 0) == 2);
	assert(HomeList_clampSel(-3, 2, 0) == 0);
	assert(HomeList_clampSel(1, 2, 0) == 1);
	assert(HomeList_clampSel(5, 0, 0) == 0);
}

// The shelves' games after the pins.
static void rows_with_shelves(void) {
	assert(HomeList_count(3, 5) == 9);
	assert(HomeList_count(0, 0) == 1);
	assert(HomeList_count(-1, -1) == 1);
	HomeListItem it = HomeList_item(0, 3, 5);
	assert(it.kind == HOMELIST_CONTINUE && it.ref == 0);
	it = HomeList_item(1, 3, 5);
	assert(it.kind == HOMELIST_GAME && it.ref == 0);
	it = HomeList_item(3, 3, 5);
	assert(it.kind == HOMELIST_GAME && it.ref == 2);
	it = HomeList_item(4, 3, 5);
	assert(it.kind == HOMELIST_SHELF && it.ref == 0);
	it = HomeList_item(8, 3, 5);
	assert(it.kind == HOMELIST_SHELF && it.ref == 4);
	it = HomeList_item(99, 3, 5);
	assert(it.kind == HOMELIST_SHELF && it.ref == 4);
	it = HomeList_item(-1, 3, 5);
	assert(it.kind == HOMELIST_CONTINUE && it.ref == 0);
	it = HomeList_item(1, 0, 2);
	assert(it.kind == HOMELIST_SHELF && it.ref == 0);
	assert(HomeList_clampSel(12, 3, 5) == 8);
	assert(HomeList_clampSel(-2, 3, 5) == 0);
}

// The outlined tag on each device: Brick, Brick Pro, Smart Pro S.
static void outline_tag_is(float ppd, int th, int text_w, int pad_x, int pad_y, int line, int gap, int w, int h) {
	HomeListOutlineTag t = HomeList_outlineTag(ppd, th, text_w);
	if (t.pad_x != pad_x || t.pad_y != pad_y || t.line != line || t.gap != gap || t.w != w || t.h != h) {
		printf("outlineTag(%f, %d, %d): %d %d %d %d %d %d\n", ppd, th, text_w, t.pad_x, t.pad_y, t.line, t.gap, t.w,
			   t.h);
		assert(0);
	}
}

static void outline_tag(void) {
	outline_tag_is(3.0f * 30 / 42, 48, 100, 17, 2, 2, 26, 134, 52);
	outline_tag_is(2.5f * 30 / 42, 41, 90, 14, 2, 2, 21, 118, 45);
	outline_tag_is(2.25f * 30 / 42, 36, 80, 13, 2, 2, 19, 106, 40);
	HomeListOutlineTag t = HomeList_outlineTag(3.0f * 30 / 42, 48, 0);
	assert(t.w == 2 * t.pad_x);
}

static int near(float a, float b) {
	return a - b < 0.0001f && b - a < 0.0001f;
}
static void minimal_glide(void) {
	HomeMinGlide g;
	HomeMin_glideStart(&g, 1, 2.0f, 1000);
	// a stalled frame (100 ms) moves at most 0.05 s worth, at the speed reached
	float v = MIN_GLIDE_V0 + (MIN_GLIDE_MAX - MIN_GLIDE_V0) * 100.0f / MIN_GLIDE_RAMP_MS;
	assert(near(HomeMin_glideStep(&g, 1100, 10), 2.0f + v * 0.05f));
	HomeMin_glideStart(&g, 1, 2.0f, 1000);
	HomeMin_glideStep(&g, 1016, 10);
	assert(g.v < MIN_GLIDE_MAX && g.pos > 2.0f);
	for (unsigned t = 1032; t < 1000 + MIN_GLIDE_RAMP_MS + 100; t += 16)
		HomeMin_glideStep(&g, t, 100);
	assert(near(g.v, MIN_GLIDE_MAX));
	// clamped at the ends
	HomeMin_glideStart(&g, -1, 0.2f, 0);
	HomeMin_glideStep(&g, 50, 10);
	assert(near(g.pos, 0.0f));
	HomeMin_glideStart(&g, 1, 8.9f, 0);
	HomeMin_glideStep(&g, 50, 10);
	assert(near(g.pos, 9.0f));
	// let go: the next whole name ahead, never back
	unsigned ms;
	g = (HomeMinGlide){1, 6.2f, 20.0f, 0, 0};
	assert(HomeMin_glideSettle(&g, 10, &ms) == 7 && g.dir == 0);
	assert(ms == 120); // 3 x 0.8 / 20 s
	g = (HomeMinGlide){-1, 6.58f, 12.0f, 0, 0};
	assert(HomeMin_glideSettle(&g, 10, &ms) == 6 && ms >= MIN_SETTLE_MIN_MS && ms <= MIN_SETTLE_MAX_MS);
	g = (HomeMinGlide){1, 4.0f, 12.0f, 0, 0};
	assert(HomeMin_glideSettle(&g, 10, &ms) == 4 && ms == MIN_SETTLE_MIN_MS);
	g = (HomeMinGlide){1, 9.0f, 24.0f, 0, 0};
	assert(HomeMin_glideSettle(&g, 10, &ms) == 9);
	assert(near(HomeMin_easeOut(0), 0.0f) && near(HomeMin_easeOut(1), 1.0f) && HomeMin_easeOut(0.5f) > 0.5f);
}

int main(void) {
	row_order();
	clamp();
	rows_with_shelves();
	outline_tag();
	minimal_glide();
	printf("test_home_list_layout: all passed\n");
	return 0;
}
