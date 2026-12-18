#include "../../nextui/stack_model.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static int near(float a, float b, float e) {
	return fabsf(a - b) <= e;
}

// The two screens: px per dp (FIXED_SCALE · 30/42), the 28-logical bars (tab row and hint bar) and the body between.
// Brick 1024×768 at scale 3: 84 px bars, a 600 px body = 280 dp, 477.9 dp wide.
// Smart Pro S 1280×720 at scale 2: 56 px bars, a 608 px body = 425.6 dp, 896 dp wide.
#define BRICK_PD (3 * 30.0f / 42.0f)
#define SPS_PD (2 * 30.0f / 42.0f)
#define BRICK_W (1024 / BRICK_PD)
#define BRICK_BODY (600 / BRICK_PD)
#define SPS_W (1280 / SPS_PD)
#define SPS_BODY (608 / SPS_PD)

// The stack math cases below use a fixed stack (330 x 100, s 0.5, gap 16, cap 26) as their example; the Consoles stack
// itself is sized by the logo slot (console_sizes) and placed by what each item draws (reach, reach_dy).
static const StackSizes SAMPLE = {330, 100, 0.5f, 16, 26};
// Two more shapes for the same math: a wide slot with no room under it, and a tall one whose neighbours shrink to 0.6.
static const StackSizes WIDE = {400, 100, 0.5f, 14, 0};
static const StackSizes TALL = {150, 140, 0.6f, 10, 0};

static int px(float dp, float pd) {
	return Stack_round(dp * pd);
}

// The measured 14 dp count line at full size.
#define LINE_H 18.564f

// The Consoles stack: the logo slot of the horizontal row on the same body, s 0.5, gap 16, cap the count's room.
static void console_sizes(void) {
	StackSizes b = Stack_consoleSizes(280, 477.867f, true, LINE_H); // Brick
	assert(near(b.item_w, 220.948f, 1e-3f) && near(b.item_h, 87.040f, 1e-3f));
	assert(near(b.scale, 0.5f, 1e-6f) && near(b.gap, 16, 1e-6f) && near(b.cap, 26.564f, 1e-3f));
	StackSizes p = Stack_consoleSizes(351.68f, 573.44f, false, LINE_H); // Brick Pro
	assert(near(p.item_w, 264, 1e-3f) && near(p.item_h, 104, 1e-3f) && near(p.cap, 26.564f, 1e-3f));
	StackSizes s = Stack_consoleSizes(369.6f, 796.444f, false, LINE_H); // Smart Pro S
	assert(near(s.item_w, 264, 1e-3f) && near(s.item_h, 104, 1e-3f));
	// the selected logo and its count centred as one block on the box middle
	assert(near(Stack_selectionY(280, b.cap), 126.718f, 1e-3f));
	assert(near(Stack_selectionY(351.68f, p.cap), 162.558f, 1e-3f));
	assert(near(Stack_selectionY(369.6f, s.cap), 171.518f, 1e-3f));
	// no count line: no room under the selection
	assert(Stack_consoleSizes(280, 477.867f, true, 0).cap == 0);
	// a narrow body: the width held to body - 2 x the side margin
	StackSizes nb = Stack_consoleSizes(351.68f, 200, false, LINE_H);
	assert(nb.item_w <= 200 - 2 * STACK_GUTTER_DP + 1e-3f);
	// the content scale: the held width over the full logo slot's, so on the targets the horizontal row's
	assert(near(b.k, 0.66954f, 1e-4f) && near(b.k, Cut_menuRow(CUT_MENU_LOGO, 280, 477.867f, true).k, 1e-6f));
	assert(near(p.k, 0.8f, 1e-5f) && near(p.k, Cut_menuRow(CUT_MENU_LOGO, 351.68f, 573.44f, false).k, 1e-6f));
	assert(near(s.k, 0.8f, 1e-5f) && near(s.k, Cut_menuRow(CUT_MENU_LOGO, 369.6f, 796.444f, false).k, 1e-6f));
	// on a narrow body the held width's, so the logo and its pad shrink with the slot: at 80 dp the side margins hold
	// the slot to 40 dp, narrower than the row's 43.5 dp
	assert(near(nb.k, nb.item_w / CUT_LOGO_SPEC_W, 1e-6f));
	StackSizes tiny = Stack_consoleSizes(351.68f, 80, false, LINE_H);
	assert(near(tiny.item_w, 40, 1e-4f) && near(tiny.k, 40 / CUT_LOGO_SPEC_W, 1e-6f));
	assert(tiny.k < Cut_menuRow(CUT_MENU_LOGO, 351.68f, 80, false).k);
}

// The sample stack (Brick Pro slot 264 x 104): logos drawn 40 and 60 tall, a logo-less console, a logo filling the slot.
static StackReach sample[4];
static void sampleInit(void) {
	sample[0] = Stack_logoReach(40, LINE_H);
	sample[1] = Stack_logoReach(60, LINE_H);
	sample[2] = Stack_slotReach(104);
	sample[3] = Stack_logoReach(104, LINE_H);
}
static StackReach sampleReach(int i, void* ctx) {
	(void)ctx;
	return sample[i];
}

static void reach(void) {
	sampleInit();
	StackReach* r = sample;
	assert(near(Stack_reachUp(&r[1], 0.5f), 15, 1e-4f));
	assert(near(Stack_reachDown(&r[1], 1), 56.564f, 1e-3f));	// 30 + 8 + the line
	assert(near(Stack_reachDown(&r[1], 0.5f), 33.586f, 1e-3f)); // 15 + 4 + the line grown back to 11 dp
	assert(near(Stack_reachDown(&r[2], 0.5f), 26, 1e-4f));		// a logo-less console: its slot, no count
	// a logo that failed to decode (aspect 0) is spaced as half its slot: 52 of the 104, then its count
	StackReach fail = Stack_logoReach(Cut_logoDrawnH(264, 104, 0), LINE_H);
	assert(near(fail.up, 26, 1e-6f) && near(fail.down, 26, 1e-6f) && near(fail.line, LINE_H, 1e-6f));
	assert(near(Stack_reachDown(&fail, 0.5f), 31.586f, 1e-3f)); // 13 + 4 + the line grown back to 11 dp
	// the pad centred on the logo and its count: half the count's room below the slot's centre
	assert(near(Stack_padDy(&r[1]), 13.282f, 1e-3f) && near(Stack_padDy(&r[2]), 0, 1e-6f));
	// a 0.6-tall pad fitted in the 2.8 h x 1.8 h box (291.2 x 187.2): 174.72 tall, 10 dp clear each way
	StackReach p = Stack_withPad(r[1], 174.72f);
	assert(near(p.pad_up, 84.078f, 1e-3f) && near(p.pad_down, 110.642f, 1e-3f));
	assert(near(p.up, r[1].up, 1e-6f) && near(p.down, r[1].down, 1e-6f) && near(p.line, r[1].line, 1e-6f));
}

static int dyIs(int i, float pos, const StackSizes* s, float want) {
	return near(Stack_reachDy(i, pos, 4, s, sampleReach, NULL), want, 2e-3f);
}

static void reach_dy(void) {
	sampleInit();
	StackSizes s = {264, 104, 0.5f, 16, 26.564f};
	// at rest on the first: 16 dp from each item's count (or slot) to the next mark
	assert(dyIs(0, 0, &s, 0) && dyIs(1, 0, &s, 77.564f) && dyIs(2, 0, &s, 153.15f) && dyIs(3, 0, &s, 221.15f));
	assert(dyIs(0, 1, &s, -74.586f) && dyIs(1, 1, &s, 0) && dyIs(2, 1, &s, 98.564f) && dyIs(3, 1, &s, 166.564f));
	// between two rests each centre moves linearly
	assert(dyIs(0, 0.5f, &s, -37.293f) && dyIs(1, 0.5f, &s, 38.782f) && dyIs(2, 0.5f, &s, 125.857f) &&
		   dyIs(3, 0.5f, &s, 193.857f));
	// the gap: the selection's count bottom to the next logo's top
	float dy0 = Stack_reachDy(0, 0, 4, &s, sampleReach, NULL), dy1 = Stack_reachDy(1, 0, 4, &s, sampleReach, NULL);
	assert(near((dy1 - Stack_reachUp(&sample[1], 0.5f)) - (dy0 + Stack_reachDown(&sample[0], 1)), 16, 1e-3f));
	// the selection's pad reaches further than its logo and count: it takes their place in both steps
	sample[1] = Stack_withPad(sample[1], 174.72f);
	assert(dyIs(0, 1, &s, -128.664f) && dyIs(1, 1, &s, 0) && dyIs(2, 1, &s, 152.642f) && dyIs(3, 1, &s, 220.642f));
	// a side item never shows its pad: at rest on the first, the second is placed by its logo and count
	assert(dyIs(1, 0, &s, 77.564f));
	// Stack_centreAt is the same placement from the selection block's centre
	assert(near(Stack_centreAt(1, 1, 0.5f, 16, sampleReach, NULL), -13.282f, 1e-3f));
	// one item: centred as at rest
	assert(near(Stack_reachDy(0, 0, 1, &s, sampleReach, NULL), 0, 1e-4f));
	sampleInit();
}

static void offsets_on_y(void) {
	StackSizes c = SAMPLE;						// h 100, s 0.5, g 16, cap 26
	float first = 50 + 16 + 25, step = 50 + 16; // 91, then 66
	StackItem a = Stack_item(&c, 5, 5);
	assert(near(a.dy, 0, 1e-4f) && near(a.scale, 1, 1e-6f) && a.visible);
	StackItem up1 = Stack_item(&c, 4, 5), up2 = Stack_item(&c, 3, 5);
	assert(near(up1.dy, -first, 1e-3f) && near(up2.dy, -(first + step), 1e-3f)); // above: no cap
	StackItem dn1 = Stack_item(&c, 6, 5), dn2 = Stack_item(&c, 7, 5);
	assert(near(dn1.dy, first + 26, 1e-3f) && near(dn2.dy, first + step + 26, 1e-3f)); // below: + cap
	assert(near(dn1.scale, 0.5f, 1e-6f) && near(dn2.scale, 0.5f, 1e-6f));
	// half a step: the size halfway to s, the offset and the cap's room half in (dd = 0.5)
	StackItem h = Stack_item(&c, 5.5f, 5);
	assert(near(h.scale, 0.75f, 1e-6f) && near(h.dy, first / 2 + 13, 1e-3f));
	StackItem hu = Stack_item(&c, 4.5f, 5);
	assert(near(hu.dy, -first / 2, 1e-3f) && near(hu.scale, 0.75f, 1e-6f));
	// Tall: h 140, s 0.6, g 10 → 122, then 94
	StackSizes t = TALL;
	assert(near(Stack_item(&t, 1, 0).dy, 122, 1e-3f) && near(Stack_item(&t, 2, 0).dy, 216, 1e-3f));
	assert(near(Stack_item(&t, 1, 0).scale, 0.6f, 1e-6f));
	// Wide: h 100, s 0.5, g 14, no cap → 89, then 64
	StackSizes l = WIDE;
	assert(near(Stack_item(&l, 3, 1).dy, 89 + 64, 1e-3f) && near(Stack_item(&l, 0, 1).dy, -89, 1e-3f));
}

static void visibility(void) {
	StackSizes c = SAMPLE;
	assert(!Stack_item(&c, 4, 0).visible && !Stack_item(&c, -4, 0).visible); // hidden from 4 on
	assert(Stack_item(&c, 3.99f, 0).visible);
	assert(near(Stack_item(&c, 3.5f, 0).d, 3.5f, 1e-6f) && near(Stack_item(&c, 0, 2).d, 2, 1e-6f));
	StackSizes t = TALL;
	assert(!Stack_item(&t, 6, 0).visible); // d 6: hidden
}

static void selection_centre(void) {
	// y = body/2 − cap/2 (dp from the body top), and its px on each screen (floor(v + 0.5))
	assert(near(Stack_selectionY(280, 26), 127, 1e-4f));
	assert(near(Stack_selectionY(280, 0), 140, 1e-4f));
	StackSizes c = SAMPLE;
	assert(84 + px(Stack_selectionY(BRICK_BODY, c.cap), BRICK_PD) == 356); // Brick: 84 + 272
	assert(56 + px(Stack_selectionY(SPS_BODY, c.cap), SPS_PD) == 341);	   // SPS: 56 + 285
	StackSizes t = TALL;
	assert(84 + px(Stack_selectionY(BRICK_BODY, t.cap), BRICK_PD) == 384); // the body's middle
	assert(56 + px(Stack_selectionY(SPS_BODY, t.cap), SPS_PD) == 360);
	// Consoles, Brick: the neighbour under the selection at 127 + 91 + 26 = 244 dp → 84 + 523 px
	assert(84 + px(Stack_selectionY(BRICK_BODY, c.cap) + Stack_item(&c, 1, 0).dy, BRICK_PD) == 84 + 523);
}

static void edge_fade(void) {
	assert(near(Stack_edgeAlpha(0, 280, 20), 0, 1e-6f));
	assert(near(Stack_edgeAlpha(10, 280, 20), 0.5f, 1e-6f));
	assert(near(Stack_edgeAlpha(5, 280, 20), 0.15625f, 1e-6f)); // smoothstep: 3 · 0.25² − 2 · 0.25³
	assert(near(Stack_edgeAlpha(20, 280, 20), 1, 1e-6f));
	assert(near(Stack_edgeAlpha(140, 280, 20), 1, 1e-6f));
	assert(near(Stack_edgeAlpha(275, 280, 20), 0.15625f, 1e-6f));
	assert(near(Stack_edgeAlpha(-3, 280, 20), 0, 1e-6f) && near(Stack_edgeAlpha(290, 280, 20), 0, 1e-6f));
	assert(near(Stack_edgeAlpha(5, 280, 0), 1, 1e-6f)); // no fade
}

static void rounding(void) {
	assert(Stack_round(196.5f) == 197 && Stack_round(2.5f) == 3 && Stack_round(2.49f) == 2);
	assert(Stack_round(-0.5f) == 0 && Stack_round(-0.51f) == -1);
}

static void navigation(void) {
	StackNav v;
	// UP/DOWN step; past an end a fresh press wraps, a held one stops
	v = Stack_navigate(5, 2, STACK_KEY_UP, false, true);
	assert(v.action == STACK_NAV_MOVE && v.sel == 1);
	v = Stack_navigate(5, 2, STACK_KEY_DOWN, false, false);
	assert(v.action == STACK_NAV_MOVE && v.sel == 3);
	v = Stack_navigate(5, 4, STACK_KEY_DOWN, true, true);
	assert(v.action == STACK_NAV_MOVE && v.sel == 0);
	v = Stack_navigate(5, 4, STACK_KEY_DOWN, false, false);
	assert(v.action == STACK_NAV_NONE && v.sel == 4);
	// UP on the first item wraps to the last on a fresh press (main menu too); held, it stops
	v = Stack_navigate(5, 0, STACK_KEY_UP, true, true);
	assert(v.action == STACK_NAV_MOVE && v.sel == 4);
	v = Stack_navigate(5, 0, STACK_KEY_UP, false, true);
	assert(v.action == STACK_NAV_NONE && v.sel == 0);
	v = Stack_navigate(1, 0, STACK_KEY_UP, true, true); // one item: nothing to wrap to
	assert(v.action == STACK_NAV_NONE);
	// an empty tab: UP and DOWN do nothing
	v = Stack_navigate(0, 0, STACK_KEY_DOWN, true, true);
	assert(v.action == STACK_NAV_NONE && v.sel == 0);
	v = Stack_navigate(0, 0, STACK_KEY_UP, true, true);
	assert(v.action == STACK_NAV_NONE);
	// game list: UP on the first item wraps too (fresh)
	v = Stack_navigate(5, 0, STACK_KEY_UP, true, false);
	assert(v.action == STACK_NAV_MOVE && v.sel == 4);
	v = Stack_navigate(0, 0, STACK_KEY_UP, true, false);
	assert(v.action == STACK_NAV_NONE);
	// main menu: LEFT/RIGHT switch tab on a fresh press only, from any item (empty tab too)
	v = Stack_navigate(5, 3, STACK_KEY_LEFT, true, true);
	assert(v.action == STACK_NAV_SWITCH_TAB && v.dir == -1 && v.sel == 3);
	v = Stack_navigate(5, 3, STACK_KEY_RIGHT, true, true);
	assert(v.action == STACK_NAV_SWITCH_TAB && v.dir == 1);
	v = Stack_navigate(0, 0, STACK_KEY_RIGHT, true, true);
	assert(v.action == STACK_NAV_SWITCH_TAB && v.dir == 1);
	v = Stack_navigate(5, 3, STACK_KEY_RIGHT, false, true); // held: nothing
	assert(v.action == STACK_NAV_NONE && v.sel == 3);
	// game list: LEFT/RIGHT do nothing
	v = Stack_navigate(5, 3, STACK_KEY_LEFT, true, false);
	assert(v.action == STACK_NAV_NONE && v.sel == 3);
	// an out-of-range selection is clamped first
	v = Stack_navigate(5, 9, STACK_KEY_UP, true, true);
	assert(v.action == STACK_NAV_MOVE && v.sel == 3);
}

// The game lists' stacks (landscape family, gutter 20): one margin max(20, round(0.1 W)) left of the stack and right of
// the caption, the caption 32 past the stack. Brick 477.867 x 280, Brick Pro 573.44 x 351.68, Smart Pro S 796.444 x
// 369.6 (dp).
#define GEOM_BRICK 477.867f, 280.0f, 20.0f
#define GEOM_BRICKPRO 573.44f, 351.68f, 20.0f
#define GEOM_SPS 796.444f, 369.6f, 20.0f
#define GEOM_BP_BODY 351.68f // the Brick Pro body's height (dp)
static int geom(StackGeom g, float w, float h, float cx, float cap_x, float cap_right) {
	return near(g.w, w, 1e-3f) && near(g.h, h, 1e-3f) && near(g.cx, cx, 1e-3f) && near(g.cap_x, cap_x, 1e-3f) &&
		   near(g.cap_right, cap_right, 1e-3f);
}

static void game_geometry(void) {
	// cards: the wide 340:240 card's room (want clamp(0.55 box, 100, 240)), the art type's shape inside it
	StackGeom g = Stack_carouselGeom(GEOM_BRICK, 1.0f, false);
	assert(geom(g, 154, 154, 125, 234, 48) && near(g.scale, 0.62f, 1e-6f) && g.gap == 16);
	assert(geom(Stack_carouselGeom(GEOM_BRICK, 920.0f / 430.0f, false), 218, 102, 157, 298, 48));
	assert(geom(Stack_carouselGeom(GEOM_BRICK, 2.0f / 3.0f, false), 103, 154, 99.5f, 183, 48));
	assert(geom(Stack_carouselGeom(GEOM_BRICKPRO, 1.0f, false), 193, 193, 153.5f, 282, 57));
	assert(geom(Stack_carouselGeom(GEOM_SPS, 1.0f, false), 203, 203, 181.5f, 315, 80));
	assert(geom(Stack_carouselGeom(GEOM_SPS, 920.0f / 430.0f, false), 289, 135, 224.5f, 401, 80));
	// the margin and the 96 dp caption floor on a narrow body (300 wide): the wide card capped to 112 x 79
	assert(geom(Stack_carouselGeom(300, 280, 20, 1.0f, false), 79, 79, 69.5f, 141, 30));
	// boxes: 3:4, want clamp(0.58 box, 110, 320) held to 0.3 W / 0.75; s 0.5, g 16
	g = Stack_boxGeom(GEOM_BRICK, false, false);
	assert(geom(g, 122, 162, 109, 202, 48) && near(g.scale, 0.5f, 1e-6f) && g.gap == 16);
	assert(geom(Stack_boxGeom(GEOM_BRICKPRO, false, false), 153, 204, 133.5f, 242, 57));
	assert(geom(Stack_boxGeom(GEOM_SPS, false, false), 161, 214, 160.5f, 273, 80));
	// Mix: the cards' column wide at the box's height
	assert(geom(Stack_boxGeom(GEOM_BRICK, true, false), 218, 162, 157, 298, 48));
	assert(geom(Stack_boxGeom(GEOM_BRICKPRO, true, false), 273, 204, 193.5f, 362, 57));
	assert(geom(Stack_boxGeom(GEOM_SPS, true, false), 288, 214, 224, 400, 80));
	// Wheel: the Landscape card's width, 2.5 : 1
	g = Stack_wheelGeom(GEOM_BRICK, false);
	assert(geom(g, 218, 87, 157, 298, 48) && near(g.scale, 0.5f, 1e-6f) && g.gap == 16);
	assert(geom(Stack_wheelGeom(GEOM_BRICKPRO, false), 275, 110, 194.5f, 364, 57));
	assert(geom(Stack_wheelGeom(GEOM_SPS, false), 290, 116, 225, 402, 80));

	// Right: mirrored, the caption column [Left's right margin, W - Left's cap_x]
	assert(geom(Stack_carouselGeom(GEOM_BRICK, 1.0f, true), 154, 154, 477.867f - 125, 48, 234));
	assert(geom(Stack_carouselGeom(GEOM_SPS, 1.0f, true), 203, 203, 796.444f - 181.5f, 80, 315));
	assert(geom(Stack_wheelGeom(GEOM_BRICK, true), 218, 87, 477.867f - 157, 48, 298));
	// a box's caption starts where Left's placeholder case is drawn (min(w, 0.72 h) wide, centred): 109 - 58.32
	assert(geom(Stack_boxGeom(GEOM_BRICK, false, true), 122, 162, 477.867f - 109, 50.68f, 202));
	assert(geom(Stack_boxGeom(GEOM_SPS, false, true), 161, 214, 796.444f - 160.5f, 160.5f - 77.04f, 273));
	// a Mix fills its slot: the plain mirror
	assert(geom(Stack_boxGeom(GEOM_BRICK, true, true), 218, 162, 477.867f - 157, 48, 298));
}

// A stand-in stack whose item i sits (i - pos) x step from the selection.
static float step_dy(int i, void* ctx) {
	float* c = ctx; // pos, step
	return (i - c[0]) * c[1];
}

// How far a game stack lays out: one past the first neighbour each way whose near edge (slot x its scale) is past the
// area's edge, never under 4, at most 24 + 1.
static void steps(void) {
	StackSizes card = {154, 154, 0.62f, 16, 0};
	// Brick Square (body 280, the selection at 140): 2 steps out lie past both edges -> 3, so 4
	float c[2] = {5, 0};
	assert(near(Stack_steps(&card, 20, 5, 140, 0, 280, NULL, NULL), 4, 1e-6f));
	// short items 50 apart (half 87 x 0.5 / 2): 3 steps still reach in, 4 don't -> 5
	StackSizes wheel = {218, 87, 0.5f, 16, 0};
	c[1] = 50;
	assert(near(Stack_steps(&wheel, 20, 5, 140, 0, 280, step_dy, c), 5, 1e-6f));
	// the area grown (a hidden title row 40 above, a hint bar 40 below): one more each way
	assert(near(Stack_steps(&wheel, 20, 5, 140, -40, 320, step_dy, c), 6, 1e-6f));
	// from the rounded position
	c[0] = 4.6f;
	assert(near(Stack_steps(&wheel, 20, 4.6f, 140, 0, 280, step_dy, c), 5, 1e-6f));
	// at most 24 steps out
	c[0] = 5, c[1] = 1;
	assert(near(Stack_steps(&wheel, 20, 5, 140, 0, 280, step_dy, c), 25, 1e-6f));
	// one item (or none): 4
	assert(near(Stack_steps(&wheel, 1, 0, 140, 0, 280, step_dy, c), 4, 1e-6f));
	// a card stack's item alpha: 1, fading out over the last step before reach
	assert(near(Stack_cardAlpha(0, 4), 1, 1e-6f) && near(Stack_cardAlpha(-3, 4), 1, 1e-6f));
	assert(near(Stack_cardAlpha(3.5f, 4), 0.5f, 1e-6f) && near(Stack_cardAlpha(4, 4), 0, 1e-6f));
	assert(near(Stack_cardAlpha(5, 5.5f), 0.5f, 1e-6f) && near(Stack_cardAlpha(9, 5.5f), 0, 1e-6f));
}

// A stack item's half height as drawn at scale, either way (ctx: the stack's sizes).
static void half_extent(int i, float scale, void* ctx, float* up, float* down) {
	(void)i;
	const StackSizes* s = ctx;
	*up = *down = s->item_h * scale / 2;
}

// An item reaching 400 dp down (a pad under it), only its half height up.
static void long_down_extent(int i, float scale, void* ctx, float* up, float* down) {
	half_extent(i, scale, ctx, up, down);
	*down = 400;
}

static int range_is(const StackSizes* s, int n, float pos, float top, float bottom, StackExtentFn extent, int first,
					int last) {
	float sel_y = Stack_selectionY(GEOM_BP_BODY, 0);
	float reach = Stack_steps(s, n, pos, sel_y, top, bottom, NULL, NULL);
	int f = -99, l = -99;
	Stack_visibleRange(s, n, pos, reach, sel_y, top, bottom, NULL, extent, (void*)s, &f, &l);
	return f == first && l == last;
}

// The items a stack draws: within reach of pos, trimmed to those with any of what they draw in the area.
static void visible_range(void) {
	// a 10-item card stack on the Brick Pro body (193 x 193, s 0.62, gap 16, the selection at 175.84)
	StackGeom g = Stack_carouselGeom(GEOM_BRICKPRO, 1.0f, false);
	StackSizes card = {g.w, g.h, g.scale, g.gap, 0};
	// the body: the selection and one neighbour each way
	assert(range_is(&card, 10, 0, 0, GEOM_BP_BODY, half_extent, 0, 1));
	assert(range_is(&card, 10, 3.5f, 0, GEOM_BP_BODY, half_extent, 3, 4));
	assert(range_is(&card, 10, 9, 0, GEOM_BP_BODY, half_extent, 8, 9));
	// the visible area grown into a hidden title row and hint bar (39.2 dp each): one more each way mid-slide
	assert(range_is(&card, 10, 0, -39.2f, GEOM_BP_BODY + 39.2f, half_extent, 0, 1));
	assert(range_is(&card, 10, 3.5f, -39.2f, GEOM_BP_BODY + 39.2f, half_extent, 2, 5));
	assert(range_is(&card, 10, 9, -39.2f, GEOM_BP_BODY + 39.2f, half_extent, 8, 9));
	// what an item draws below it keeps it while that reaches in: down to the reach's window (6)
	assert(range_is(&card, 10, 9, 0, GEOM_BP_BODY, long_down_extent, 6, 9));
	// the reach's window bounds it whatever the area: with a reach of 2 and an area that keeps every item, 4..6 at 5
	int f = -99, l = -99;
	Stack_visibleRange(&card, 10, 5, 2, Stack_selectionY(GEOM_BP_BODY, 0), -10000, 10000, NULL, half_extent, &card, &f,
					   &l);
	assert(f == 4 && l == 6);
	// no items: none; one item: it
	assert(range_is(&card, 0, 0, 0, GEOM_BP_BODY, half_extent, 0, -1));
	assert(range_is(&card, 1, 0, 0, GEOM_BP_BODY, half_extent, 0, 0));
}

// A cut-out stack's spacing by the drawn heights: the Brick Pro box stack (153 x 204, s 0.5, gap 16); past either end
// by the slot.
static void cut_dy(void) {
	StackGeom g = Stack_boxGeom(GEOM_BRICKPRO, false, false);
	StackSizes box = {g.w, g.h, g.scale, g.gap, 0};
	const float h[4] = {100, 60, 140, 80};
	const float want[3][6] = {{-169, 0, 81, 147, 218, 523},			  // i -1 .. 4 at pos 0
							  {-287, -71, 0, 81, 152, 405},			  // pos 1
							  {-346, -114, -50.5f, 40.5f, 129, 346}}; // pos 1.5
	const float pos[3] = {0, 1, 1.5f};
	for (int p = 0; p < 3; p++)
		for (int i = -1; i <= 4; i++)
			assert(near(Stack_cutDy(&box, h, 4, i, pos[p]), want[p][i + 1], 1e-4f));
	// no heights: every item by the slot
	assert(Stack_cutDy(&box, NULL, 4, 2, 0.5f) == Stack_item(&box, 2, 0.5f).dy);
}

// The caption beside a stack's selection: centred on it, kept inside the body (84 .. 684 px).
static void caption_y(void) {
	assert(Stack_captionY(300, 100, 84, 600) == 250);
	assert(Stack_captionY(300, 101, 84, 600) == 250);
	assert(Stack_captionY(100, 100, 84, 600) == 84);  // held at the top
	assert(Stack_captionY(650, 100, 84, 600) == 584); // held at the bottom
	assert(Stack_captionY(384, 700, 84, 600) == 84);  // taller than the body: its top on the body's
}

int main(void) {
	console_sizes();
	reach();
	reach_dy();
	offsets_on_y();
	visibility();
	selection_centre();
	edge_fade();
	rounding();
	navigation();
	game_geometry();
	steps();
	visible_range();
	cut_dy();
	caption_y();
	printf("test_stack_model: all passed\n");
	return 0;
}
