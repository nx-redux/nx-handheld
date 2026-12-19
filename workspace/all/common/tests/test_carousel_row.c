// CarRow (nextui/carousel_row.c): a game row's place across, per device, a card's rect, a cut-out's size, reach and
// view test, and the caption's place.
#include "../../nextui/carousel_row.h"
#include "../../common/menustyle_model.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

// Line heights, dp: the caption font's line is 1.326 of its size (centred 18 / 14.4, left-anchored 16 / 14.4).
#define NH (18 * 1.326f)
#define RH (14.4f * 1.326f)
#define LNH (16 * 1.326f)
#define LRH (14.4f * 1.326f)
#define BAR 39.2f // the box's top: the top row's height
#define BP_PD (2.5f * 30.0f / 42.0f)
#define BRICK_PD (3.0f * 30.0f / 42.0f)
static const float pd[3] = {BRICK_PD, BP_PD, 2.25f * 30.0f / 42.0f};

// Each device's box (the screen less its top and bottom rows) and width, dp.
static const float box[3] = {280.0f, 351.68f, 369.6f}, body[3] = {477.867f, 573.44f, 796.444f};

static bool near(float a, float b) {
	return fabsf(a - b) < 0.001f;
}

// A row placed: centred cards rows, w, h, sel_top, caption_top, reach; centred cut-outs rows, slot w, h, row_h,
// cap_gap, scale; left-anchored cards caption_rows, sel_w, sel_h, side, caption_left, reach; left-anchored cut-outs
// caption_rows, room_w, sel_h, side, caption_left, sel_top; then over_h, and the aspect (centred) or under (left).
typedef struct {
	int dev, art, left, over;
	float v[8];
	int full_w, full_h; // px: the full size rounded half up
} Place;
static const Place places[] = {
	{0, 4, 0, 0, {1.0000f, 156.0376f, 156.0376f, 38.0000f, 210.0376f, 4.0000f, 0.0000f, 1.0000f}, 334, 334},
	{0, 4, 0, 1, {1.0000f, 133.9432f, 133.9432f, 38.0000f, 187.9432f, 4.0000f, 22.0944f, 1.0000f}, 287, 287},
	{0, 4, 1, 0, {1.0000f, 219.8187f, 219.8187f, 0.6177f, 255.8187f, 4.0000f, 0.0000f, 0.0000f}, 471, 471},
	{0, 4, 1, 1, {1.0000f, 219.8187f, 219.8187f, 0.5172f, 255.8187f, 4.0000f, 22.0944f, 0.0000f}, 471, 471},
	{0, 0, 0, 0, {1.0000f, 143.3600f, 180.0376f, 180.0376f, 22.0000f, 0.7500f, 0.0000f, 0.8000f}, 307, 386},
	{0, 0, 0, 1, {1.0000f, 143.3600f, 157.9432f, 157.9432f, 22.0000f, 0.7500f, 22.0944f, 0.8000f}, 307, 338},
	{0, 0, 1, 0, {1.0000f, 238.9333f, 224.4000f, 0.5856f, 215.5200f, 27.8000f, 0.0000f, 0.0000f}, 512, 481},
	{0, 0, 1, 1, {1.0000f, 238.9333f, 224.4000f, 0.5271f, 215.5200f, 27.8000f, 22.0944f, 0.0000f}, 512, 481},
	{1, 4, 0, 0, {1.0000f, 211.7647f, 211.7647f, 45.9765f, 273.7411f, 4.0000f, 0.0000f, 1.0000f}, 378, 378},
	{1, 4, 0, 1, {1.0000f, 205.6232f, 205.6232f, 38.0000f, 259.6232f, 4.0000f, 22.0944f, 1.0000f}, 367, 367},
	{1, 4, 1, 0, {1.0000f, 263.7824f, 263.7824f, 0.6500f, 299.7824f, 4.0000f, 0.0000f, 0.0000f}, 471, 471},
	{1, 4, 1, 1, {1.0000f, 263.7824f, 263.7824f, 0.5977f, 299.7824f, 4.0000f, 22.0944f, 0.0000f}, 471, 471},
	{1, 0, 0, 0, {1.0000f, 172.0320f, 195.0000f, 195.0000f, 22.0000f, 0.7500f, 0.0000f, 0.8000f}, 307, 348},
	{1, 0, 0, 1, {1.0000f, 172.0320f, 195.0000f, 195.0000f, 22.0000f, 0.7500f, 22.0944f, 0.8000f}, 307, 348},
	{1, 0, 1, 0, {1.0000f, 286.7200f, 287.4784f, 0.5550f, 265.9827f, 32.1008f, 0.0000f, 0.0000f}, 512, 513},
	{1, 0, 1, 1, {1.0000f, 286.7200f, 287.4784f, 0.5509f, 265.9827f, 32.1008f, 22.0944f, 0.0000f}, 512, 513},
	{2, 4, 0, 0, {2.0000f, 211.7647f, 211.7647f, 43.8893f, 271.6540f, 4.0000f, 0.0000f, 1.0000f}, 340, 340},
	{2, 4, 0, 1, {1.0000f, 211.7647f, 211.7647f, 43.8893f, 271.6540f, 4.0000f, 22.0944f, 1.0000f}, 340, 340},
	{2, 4, 1, 0, {1.0000f, 317.0320f, 317.0320f, 0.6150f, 353.0320f, 5.0000f, 0.0000f, 0.0000f}, 510, 510},
	{2, 4, 1, 1, {1.0000f, 317.0320f, 317.0320f, 0.6150f, 353.0320f, 5.0000f, 22.0944f, 0.0000f}, 510, 510},
	{2, 0, 0, 0, {2.0000f, 221.0000f, 195.0000f, 195.0000f, 22.0000f, 0.7500f, 0.0000f, 0.8000f}, 355, 313},
	{2, 0, 0, 1, {1.0000f, 221.0000f, 195.0000f, 195.0000f, 22.0000f, 0.7500f, 22.0944f, 0.8000f}, 355, 313},
	{2, 0, 1, 0, {1.0000f, 398.2222f, 303.2480f, 0.6200f, 278.5984f, 33.1760f, 0.0000f, 0.0000f}, 640, 487},
	{2, 0, 1, 1, {1.0000f, 398.2222f, 303.2480f, 0.6200f, 278.5984f, 33.1760f, 22.0944f, 0.0000f}, 640, 487},
};

static void fields(const CarRowGeo* c, float v[8]) {
	if (!c->left && !c->cut)
		v[0] = c->rows, v[1] = c->place.g.w, v[2] = c->place.g.h, v[3] = c->place.sel_top, v[4] = c->place.caption_top,
		v[5] = c->reach;
	else if (!c->left)
		v[0] = c->rows, v[1] = c->slot.g.w, v[2] = c->slot.g.h, v[3] = c->slot.row_h, v[4] = c->slot.cap_gap,
		v[5] = c->slot.g.scale;
	else if (!c->cut)
		v[0] = c->lp.caption_rows, v[1] = c->lp.sel_w, v[2] = c->lp.sel_h, v[3] = c->lp.side, v[4] = c->lp.caption_left,
		v[5] = c->reach;
	else
		v[0] = c->lp.caption_rows, v[1] = c->lp.room_w, v[2] = c->lp.sel_h, v[3] = c->lp.side,
		v[4] = c->lp.caption_left, v[5] = c->lp.sel_top;
	v[6] = c->over_h, v[7] = c->left ? c->lp.under : c->aspect;
}

static CarRowGeo placed(int dev, int art, bool left, bool over) {
	CarRowGeo c;
	CarText text = left ? Car_leftText() : Car_centredText(false);
	CarRow_place(&c, art, !MenuStyle_carouselArtIsCard(art), box[dev], body[dev], left, text, left ? LNH : NH,
				 left ? LRH : RH, over);
	return c;
}

// The Brick, Brick Pro and Smart Pro S, a card (Square) and a cut-out (3D box) Art type, centred and left-anchored,
// with and without the line over the name.
static void place(void) {
	for (size_t k = 0; k < sizeof(places) / sizeof(places[0]); k++) {
		const Place* p = &places[k];
		CarRowGeo c = placed(p->dev, p->art, p->left, p->over);
		assert(c.art == p->art && c.cut == (p->art == CAROUSEL_ART_BOX3D) && c.left == p->left);
		assert(near(c.box, box[p->dev]));
		float v[8];
		fields(&c, v);
		for (int i = 0; i < 8; i++)
			assert(near(v[i], p->v[i]));
		// the selected card, or the room a cut-out is fitted into
		float w, h;
		CarRow_fullSize(&c, &w, &h);
		assert(near(w, p->v[1]) && near(h, p->v[2]));
		assert((int)floorf(w * pd[p->dev] + 0.5f) == p->full_w && (int)floorf(h * pd[p->dev] + 0.5f) == p->full_h);
		// a cut-out row's reach comes with its pictures' widths
		if (c.cut)
			assert(c.reach == 0);
	}
}

static bool rect_is(CarRowRect r, int x, int y, int w, int h) {
	return r.x == x && r.y == y && r.w == w && r.h == h;
}

// The Brick Pro's centred Square cards shifted 6 dp down, then the Brick's left-anchored Landscape ones.
static void card_rect(void) {
	CarRowGeo c = placed(1, CAROUSEL_ART_SQUARE, false, false);
	CarRowRect r;
	float a, dim;
	assert(CarRow_cardRect(&c, BP_PD, BAR, 1024, 0, 6, &r, &a, &dim) && rect_is(r, 323, 163, 378, 378));
	assert(near(a, 1) && near(dim, 0));
	assert(CarRow_cardRect(&c, BP_PD, BAR, 1024, 1, 6, &r, &a, &dim) && rect_is(r, 726, 238, 284, 284));
	assert(near(dim, 0.6f));
	assert(CarRow_cardRect(&c, BP_PD, BAR, 1024, -1, 6, &r, &a, &dim) && rect_is(r, 14, 238, 284, 284));
	// 2.5 steps out: off the screen either way
	assert(!CarRow_cardRect(&c, BP_PD, BAR, 1024, 2.5f, 6, &r, &a, &dim));
	assert(!CarRow_cardRect(&c, BP_PD, BAR, 1024, -2.5f, 6, &r, &a, &dim));
	// fading over the last step before the reach (4), on a screen wide enough to hold it; past it nothing
	assert(CarRow_cardRect(&c, BP_PD, BAR, 8192, 3.9f, 6, &r, &a, &dim) && near(a, 0.1f));
	assert(!CarRow_cardRect(&c, BP_PD, BAR, 1024, 6, 6, &r, &a, &dim));

	c = placed(0, CAROUSEL_ART_LANDSCAPE, true, false);
	assert(CarRow_cardRect(&c, BRICK_PD, BAR, 1024, 0, 0, &r, &a, &dim) && rect_is(r, 43, 133, 821, 384));
	assert(CarRow_cardRect(&c, BRICK_PD, BAR, 1024, 1, 0, &r, &a, &dim) && rect_is(r, 898, 268, 534, 249));
	assert(near(a, 1) && near(dim, 0.6f));
	assert(CarRow_cardRect(&c, BRICK_PD, BAR, 1024, -1, 0, &r, &a, &dim) && rect_is(r, -517, 268, 534, 249));
	assert(!CarRow_cardRect(&c, BRICK_PD, BAR, 1024, 2.5f, 0, &r, &a, &dim)); // out of the body
	assert(!CarRow_cardRect(&c, BRICK_PD, BAR, 1024, -2.5f, 0, &r, &a, &dim));
}

// The Brick Pro's 3D box row, centred and left-anchored, pictures of shapes 1, 0.75 and 1.33.
static void cut_out(void) {
	const float aspect[3] = {1, 0.75f, 1.33f};
	const float want_w[2][3] = {{172.032f, 146.25f, 172.032f}, {286.72f, 215.6088f, 286.72f}};
	const float want_h[2][3] = {{195, 195, 195}, {286.72f, 287.4784f, 215.5789f}};
	const float want_reach[2] = {4, 5};
	// in view at pos 0, 1, 1.5 and 2, items -1 .. 3 (of 3)
	const bool want_view[2][4][5] = {{{0, 1, 1, 1, 0}, {0, 1, 1, 1, 0}, {0, 1, 1, 1, 0}, {0, 1, 1, 1, 0}},
									 {{0, 1, 1, 1, 0}, {0, 1, 1, 1, 0}, {0, 0, 1, 1, 0}, {0, 0, 1, 1, 0}}};
	const float pos[4] = {0, 1, 1.5f, 2};
	for (int left = 0; left < 2; left++) {
		CarRowGeo c = placed(1, CAROUSEL_ART_BOX3D, left, false);
		float extent[3];
		for (int i = 0; i < 3; i++) {
			float h;
			CarRow_cutSize(&c, aspect[i], &extent[i], &h);
			assert(near(extent[i], want_w[left][i]) && near(h, want_h[left][i]));
		}
		c.reach = CarRow_cutReach(&c, extent, 3, body[1]);
		assert(c.reach == want_reach[left]);
		for (int p = 0; p < 4; p++)
			for (int i = -1; i <= 3; i++)
				assert(CarRow_cutInView(&c, extent, 3, i, pos[p], body[1]) == want_view[left][p][i + 1]);
	}
	// no items: the least reach
	CarRowGeo c = placed(1, CAROUSEL_ART_BOX3D, false, false);
	assert(CarRow_cutReach(&c, NULL, 0, body[1]) == CAR_REACH_MIN);
}

static bool cut_is(CarRowCut p, float cx, float cy, float alpha) {
	return near(p.cx, cx) && near(p.cy, cy) && near(p.alpha, alpha);
}

// The Brick Pro's 3D box row (pictures of shapes 1, 0.75 and 1.33): a cut-out's scale, centre and alpha, centred (the
// body's middle 286.72 dp, the selected slot's top 20 dp in the box) and left-anchored.
static void cut_centre(void) {
	const float aspect[3] = {1, 0.75f, 1.33f};
	float extent[3], h[3];
	CarRowGeo c = placed(1, CAROUSEL_ART_BOX3D, false, false);
	for (int i = 0; i < 3; i++)
		CarRow_cutSize(&c, aspect[i], &extent[i], &h[i]);
	c.reach = CarRow_cutReach(&c, extent, 3, body[1]);
	// the selection: full size, in the middle, its slot's centre 97.5 dp under the slot's top
	assert(near(CarRow_cutScale(&c, 0), 1));
	assert(cut_is(CarRow_cutCentre(&c, extent, 3, 1, 1, extent[1], h[1], 1, BAR, 286.72f, 20), 286.72f, 156.7f, 1));
	// a step right: 0.75, half its width, the gap (240/17) and half the side item's out, its centre on the drop line
	assert(near(CarRow_cutScale(&c, 1), 0.75f));
	assert(cut_is(CarRow_cutCentre(&c, extent, 3, 2, 1, extent[2], h[2], 0.75f, BAR, 286.72f, 20), 438.4747f, 171.325f,
				  0.5f));
	// a step and a half left, between two rests: the taper's 0.75 * 0.8^0.5, the receded 0.44
	float s = CarRow_cutScale(&c, -1.5f);
	assert(near(s, 0.670820f));
	assert(cut_is(CarRow_cutCentre(&c, extent, 3, 0, 1.5f, extent[0], h[0], s, BAR, 286.72f, 20), 73.0685f, 171.325f,
				  0.44f));

	c = placed(1, CAROUSEL_ART_BOX3D, true, false);
	for (int i = 0; i < 3; i++)
		CarRow_cutSize(&c, aspect[i], &extent[i], &h[i]);
	c.reach = CarRow_cutReach(&c, extent, 3, body[1]);
	// the selection at the row's left (20 dp), standing on the selection's bottom; the body's middle and the slot's top
	// are a centred row's only
	assert(near(CarRow_cutScale(&c, 0), 1));
	assert(cut_is(CarRow_cutCentre(&c, extent, 3, 1, 1, extent[1], h[1], 1, BAR, 0, 0), 127.8044f, 215.04f, 1));
	// a step right: past the selection and the first gap (16), at the side scale 0.555, half faded
	assert(near(CarRow_cutScale(&c, 1), 0.555f));
	assert(cut_is(CarRow_cutCentre(&c, extent, 3, 2, 1, extent[2], h[2], 0.555f, BAR, 0, 0), 331.1736f, 298.9560f,
				  0.5f));
	// half a step left, between two rests: halfway to the side scale and alpha
	s = CarRow_cutScale(&c, -0.5f);
	assert(near(s, 0.7775f));
	assert(cut_is(CarRow_cutCentre(&c, extent, 3, 0, 0.5f, extent[0], h[0], s, BAR, 0, 0), 45.8976f, 247.3168f, 0.75f));
}

// The caption: centred from its top; left-anchored under the row (wide cards) or beside the selection, ending on the
// side items.
static void caption_rect(void) {
	CarRowGeo c = placed(1, CAROUSEL_ART_SQUARE, false, false);
	assert(rect_is(CarRow_captionRect(&c, BP_PD, BAR, c.place.caption_top + 6, 0, 300, 50), 36, 570, 300, 50));
	c = placed(0, CAROUSEL_ART_LANDSCAPE, true, false);
	assert(c.lp.under);
	assert(rect_is(CarRow_captionRect(&c, BRICK_PD, BAR, 0, c.lp.caption_left, 300, 50), 43, 562, 300, 50));
	c = placed(1, CAROUSEL_ART_BOX3D, true, false);
	assert(!c.lp.under);
	assert(rect_is(CarRow_captionRect(&c, BP_PD, BAR, 200, 130, 300, 50), 232, 282, 300, 50));
}

int main(void) {
	place();
	card_rect();
	cut_out();
	cut_centre();
	caption_rect();
	printf("test_carousel_row: all passed\n");
	return 0;
}
