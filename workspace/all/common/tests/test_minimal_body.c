// MinBody (nextui/minimal_body.c): the Minimal's band and names per device, the selection's line, the distance ladder,
// the selected name's fill and grow, the names a frame draws, whether names lie past either edge, and the tag's size
// and place.
#include "../../nextui/minimal_body.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

// px per dp: FIXED_SCALE * 30 / 42 (NX_DP's factor)
#define BRICK_PPD (3.0f * 30 / 42)
#define BP_PPD (2.5f * 30 / 42)
#define SPS_PPD (2.25f * 30 / 42)

static bool near(float a, float b) {
	return fabsf(a - b) < 0.01f;
}

static MinBody brick(void) {
	MinBody b;
	MinBody_compute(1024, 768, BRICK_PPD, 30, 84, 84, &b);
	return b;
}

static void compute(void) {
	MinBody b = brick();
	assert(b.top == 84 && b.bottom == 684 && b.x == 43 && b.row_w == 901);
	assert(b.name_px == 64 && b.grown_px == 67 && b.pitch == 69 && b.fade == 43);
	assert(near(b.line, 282.0f) && near(b.reach_up, 232.5f) && near(b.reach_down, 436.5f));
	assert(near(b.exponent, 1.45652f));
	MinBody_compute(1024, 768, BRICK_PPD, 30, 84, 0, &b); // no bottom row: the band ends 12 dp over the screen's bottom
	assert(b.top == 84 && b.bottom == 742);
	assert(near(b.line, 301.14f) && near(b.reach_down, 475.36f) && near(b.exponent, 1.59732f));
	MinBody_compute(1024, 768, BRICK_PPD, 30, 0, 0, &b); // no top or bottom row: 12 dp from both edges
	assert(b.top == 26 && b.bottom == 742);
	assert(near(b.line, 26 + 0.33f * (742 - 26)));

	MinBody_compute(1024, 768, BP_PPD, 38, 70, 70, &b);
	assert(b.top == 70 && b.bottom == 698 && b.x == 36 && b.row_w == 915);
	assert(b.name_px == 68 && b.grown_px == 71 && b.pitch == 71 && b.fade == 36);
	assert(near(b.line, 277.24f) && near(b.reach_up, 242.74f) && near(b.reach_down, 456.26f));
	assert(near(b.exponent, 1.48155f));
	MinBody_compute(1024, 768, BP_PPD, 38, 70, 0, &b);
	assert(b.bottom == 747);

	MinBody_compute(1280, 720, SPS_PPD, 38, 63, 63, &b);
	assert(b.top == 63 && b.bottom == 657 && b.x == 32 && b.row_w == 1169);
	assert(b.name_px == 61 && b.grown_px == 63 && b.pitch == 64 && b.fade == 32);
	assert(near(b.line, 259.02f) && near(b.reach_up, 228.02f) && near(b.reach_down, 429.98f));
	assert(near(b.exponent, 1.55461f));
	MinBody_compute(1280, 720, SPS_PPD, 38, 63, 0, &b);
	assert(b.bottom == 701);
}

static void anchor(void) {
	assert(near(MinBody_anchor(84, 684, 34.5f), 282.0f));
	assert(near(MinBody_anchor(84, 150, 34.5f), 118.5f)); // a short band: never above half a pitch under the top
}

static void ladder(void) {
	assert(near(MinBody_outlineAlpha(0, 100, 2), 0.5f));
	assert(near(MinBody_outlineAlpha(100, 100, 2), 0.14f));
	assert(near(MinBody_outlineAlpha(150, 100, 1), 0.14f)); // past the reach: the floor
	assert(near(MinBody_outlineAlpha(-50, 100, 1), 0.32f));
	assert(near(MinBody_outlineAlpha(50, 100, 2), 0.23f));
	assert(MinBody_outlineAlpha(10, 0, 2) == 0.0f);
	assert(near(MinBody_exponent(2), 1.0f));
	assert(near(MinBody_exponent(4), 1.0f));
	assert(near(MinBody_exponent(6), 1.5f));
	assert(near(MinBody_exponent(8.8f), 2.2f));
	assert(near(MinBody_exponent(20), 2.2f));
	assert(near(MinBody_reach(198, 69), 232.5f));
}

static void fill_and_scale(void) {
	assert(near(MinBody_fill(0, 0, true), 1.0f));
	assert(near(MinBody_fill(1, 0.25f, true), 0.25f));
	assert(near(MinBody_fill(3, 0, true), 0.0f));
	assert(near(MinBody_fill(0, 0, false), 0.0f));
	assert(near(MinBody_scale(0, 0, true), 1.04f));
	assert(near(MinBody_scale(0, 0.5f, true), 1.02f));
	assert(near(MinBody_scale(0, 0, false), 1.0f));
}

static void name_y(void) {
	MinBody b = brick();
	assert(near(MinBody_nameY(&b, 0, 0, true), 247.5f));
	assert(near(MinBody_nameY(&b, 1, 0, true), 319.26f)); // under the selection's grow
	assert(near(MinBody_nameY(&b, 1, 0, false), 316.5f)); // unlit: no grow
	assert(near(MinBody_nameY(&b, 0, 0.5f, true), 213.0f));
	assert(near(MinBody_nameY(&b, 1, 0.5f, true), 283.38f));
	assert(near(MinBody_nameY(&b, 2, 0.5f, true), 353.76f));
	assert(near(MinBody_nameY(&b, 5, 2, true), 457.26f));
	assert(near(MinBody_nameY(&b, 0, 2, true), 109.5f));
	// a glide through a whole position moves every name continuously
	assert(fabsf(MinBody_nameY(&b, 2, 0.999f, true) - MinBody_nameY(&b, 2, 1, true)) < 0.5f);
	assert(fabsf(MinBody_nameY(&b, 2, 1.001f, true) - MinBody_nameY(&b, 2, 1, true)) < 0.5f);
	// a position pulled past the first name (a glide's overshoot) grows no row before it
	assert(near(MinBody_nameY(&b, 0, -0.5f, true), 282.0f));
}

static void alpha(void) {
	MinBody b = brick();
	assert(fabsf(MinBody_alpha(&b, 0, 0, true) - 1.0f) < 0.001f);
	assert(fabsf(MinBody_alpha(&b, 1, 0, true) - 0.4171f) < 0.001f);
	assert(fabsf(MinBody_alpha(&b, 0, 0, false) - 0.5f) < 0.001f); // unlit: outlined at the ladder's ceiling
	assert(fabsf(MinBody_alpha(&b, 0, 2, true) - 0.2370f) < 0.001f);
	assert(fabsf(MinBody_alpha(&b, 9, 0, true) - 0.14f) < 0.001f);
	assert(fabsf(MinBody_alpha(&b, 0, 0.5f, true) - 0.7125f) < 0.001f);
	assert(fabsf(MinBody_alpha(&b, 1, 0.5f, true) - 0.7289f) < 0.001f);
}

static void window(void) {
	MinBody b = brick();
	int first = -1, end = -1;
	MinBody_window(&b, 0, 20, &first, &end);
	assert(first == 0 && end == 8);
	MinBody_window(&b, 10, 20, &first, &end);
	assert(first == 6 && end == 18);
	MinBody_window(&b, 19, 20, &first, &end);
	assert(first == 15 && end == 20);
	MinBody_window(&b, 0, 3, &first, &end);
	assert(first == 0 && end == 3);
	MinBody_window(&b, 0, 0, &first, &end);
	assert(first == 0 && end == 0);
}

static void more(void) {
	MinBody b = brick();
	assert(!MinBody_moreAbove(&b, 0, true));
	assert(!MinBody_moreAbove(&b, 2, true));
	assert(MinBody_moreAbove(&b, 3, true));
	assert(!MinBody_moreBelow(&b, 1, 0, true));
	assert(!MinBody_moreBelow(&b, 6, 0, true));
	assert(MinBody_moreBelow(&b, 7, 0, true));
	assert(!MinBody_moreBelow(&b, 7, 6, true));
}

static void name_room(void) {
	MinBody b = brick();
	assert(MinBody_nameRoom(&b, 0) == 901);
	assert(MinBody_nameRoom(&b, 160) == 741);
	assert(MinBody_nameRoom(&b, 2000) == 0); // a tag wider than the row leaves the name no room, never less
}

static void tag(void) {
	MinBodyTag t = MinBody_tag(BRICK_PPD, 100);
	assert(t.text_px == 28 && t.pad_x == 17 && t.pad_y == 4 && t.ring == 2 && t.gap == 26 && t.w == 134 && t.h == 51);
	t = MinBody_tag(BP_PPD, 90);
	assert(t.text_px == 23 && t.pad_x == 14 && t.pad_y == 4 && t.ring == 2 && t.gap == 21 && t.w == 118 && t.h == 44);
	t = MinBody_tag(SPS_PPD, 80);
	assert(t.text_px == 21 && t.pad_x == 13 && t.pad_y == 3 && t.ring == 2 && t.gap == 19 && t.w == 106 && t.h == 38);
}

static void tag_at(void) {
	MinBodyTag t = MinBody_tag(BRICK_PPD, 100);
	int tx = -1, ty = -1;
	MinBody_tagAt(43, 247.5f, 1.0f, 300, 60, 64, &t, &tx, &ty);
	assert(tx == 369 && ty == 266);
	MinBody_tagAt(43, 247.5f, 1.04f, 300, 60, 64, &t, &tx, &ty);
	assert(tx == 382 && ty == 268);
}

int main(void) {
	compute();
	anchor();
	ladder();
	fill_and_scale();
	name_y();
	alpha();
	window();
	more();
	name_room();
	tag();
	tag_at();
	printf("test_minimal_body: all passed\n");
	return 0;
}
