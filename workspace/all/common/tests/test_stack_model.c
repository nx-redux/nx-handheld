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

// The stack math cases below use the former fixed Consoles stack (330 x 100, s 0.5, gap 16, cap 26, no side fade) as
// their example; the Consoles stack itself is now sized by the screen (slot_tables).
static const StackSizes OLD_CONSOLES = {330, 100, 0.5f, 16, 26, 0, 0, 0};

static int px(float dp, float pd) {
	return Stack_round(dp * pd);
}

static void slot_tables(void) {
	// both screens are wide enough: every slot keeps its spec size
	const float ws[2] = {BRICK_W, SPS_W};
	for (int i = 0; i < 2; i++) {
		StackSizes c = Stack_mainSizes(STACK_MAIN_CONSOLES, ws[i]); // by the screen: u = width / 960
		float u = ws[i] / 960;
		assert(near(c.item_w, 490 * u, 1e-3f) && near(c.item_h, 149 * u, 1e-3f) && near(c.scale, 0.5f, 1e-6f));
		assert(near(c.gap, fmaxf(30 * u, 16), 1e-4f) && near(c.cap, 26, 1e-6f) && near(c.side_alpha, 0.65f, 1e-6f));
		StackSizes l = Stack_mainSizes(STACK_MAIN_COLLECTIONS, ws[i]);
		assert(near(l.item_w, 400, 1e-4f) && near(l.item_h, 100, 1e-4f) && near(l.scale, 0.5f, 1e-6f));
		assert(near(l.gap, 14, 1e-6f) && near(l.cap, 0, 1e-6f));
		StackSizes t = Stack_mainSizes(STACK_MAIN_TOOLS, ws[i]);
		assert(near(t.item_w, 150, 1e-4f) && near(t.item_h, 140, 1e-4f) && near(t.scale, 0.6f, 1e-6f));
		assert(near(t.gap, 10, 1e-6f) && near(t.cap, 0, 1e-6f));
	}
	// in px, selected and neighbour (Brick, then SPS): the same at any UI scale
	StackSizes c = Stack_mainSizes(STACK_MAIN_CONSOLES, BRICK_W);
	assert(px(c.item_w, BRICK_PD) == 523 && px(c.item_h, BRICK_PD) == 159);
	assert(px(c.item_w * c.scale, BRICK_PD) == 261 && px(c.item_h * c.scale, BRICK_PD) == 79);
	StackSizes c2 = Stack_mainSizes(STACK_MAIN_CONSOLES, 1024 / (2 * 30.0f / 42.0f)); // the Brick screen at scale 2
	assert(px(c2.item_w, 2 * 30.0f / 42.0f) == 523 && px(c2.item_h, 2 * 30.0f / 42.0f) == 159);
	StackSizes cs = Stack_mainSizes(STACK_MAIN_CONSOLES, SPS_W);
	assert(px(cs.item_w, SPS_PD) == 653 && px(cs.item_h, SPS_PD) == 199);
	assert(px(cs.item_w * cs.scale, SPS_PD) == 327 && px(cs.item_h * cs.scale, SPS_PD) == 99);
	StackSizes l = Stack_mainSizes(STACK_MAIN_COLLECTIONS, BRICK_W);
	assert(px(l.item_w, BRICK_PD) == 857 && px(l.item_w * l.scale, BRICK_PD) == 429);
	assert(px(l.item_w, SPS_PD) == 571 && px(l.item_w * l.scale, SPS_PD) == 286);
	StackSizes t = Stack_mainSizes(STACK_MAIN_TOOLS, BRICK_W);
	assert(px(t.item_w, BRICK_PD) == 321 && px(t.item_h, BRICK_PD) == 300);
	assert(px(t.item_w * t.scale, BRICK_PD) == 193 && px(t.item_h * t.scale, BRICK_PD) == 180);
	assert(px(t.item_w, SPS_PD) == 214 && px(t.item_h, SPS_PD) == 200);
	assert(px(t.item_w * t.scale, SPS_PD) == 129 && px(t.item_h * t.scale, SPS_PD) == 120);
	// a narrow window: the width is held to body − 2 · the side margin (the height and the rest stay)
	StackSizes nc = Stack_mainSizes(STACK_MAIN_CONSOLES, 60);
	assert(near(nc.item_w, 60 - 2 * STACK_GUTTER_DP, 1e-4f) && near(nc.item_h, 149 * 60 / 960.0f, 1e-4f));
	StackSizes nl = Stack_mainSizes(STACK_MAIN_COLLECTIONS, 400);
	assert(near(nl.item_w, 400 - 2 * STACK_GUTTER_DP, 1e-4f));
	StackSizes nt = Stack_mainSizes(STACK_MAIN_TOOLS, 170);
	assert(near(nt.item_w, 170 - 2 * STACK_GUTTER_DP, 1e-4f) && near(nt.item_h, 140, 1e-4f));
	assert(Stack_mainSizes(STACK_MAIN_TOOLS, 20).item_w == 0);
}

static void offsets_on_y(void) {
	StackSizes c = OLD_CONSOLES;				// h 100, s 0.5, g 16, cap 26
	float first = 50 + 16 + 25, step = 50 + 16; // 91, then 66
	StackItem a = Stack_item(&c, 5, 5);
	assert(near(a.dy, 0, 1e-4f) && near(a.scale, 1, 1e-6f) && near(a.alpha, 1, 1e-6f) && a.visible);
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
	// Tools: h 140, s 0.6, g 10 → 122, then 94
	StackSizes t = Stack_mainSizes(STACK_MAIN_TOOLS, BRICK_W);
	assert(near(Stack_item(&t, 1, 0).dy, 122, 1e-3f) && near(Stack_item(&t, 2, 0).dy, 216, 1e-3f));
	assert(near(Stack_item(&t, 1, 0).scale, 0.6f, 1e-6f));
	// Collections: h 100, s 0.5, g 14, no cap → 89, then 64
	StackSizes l = Stack_mainSizes(STACK_MAIN_COLLECTIONS, BRICK_W);
	assert(near(Stack_item(&l, 3, 1).dy, 89 + 64, 1e-3f) && near(Stack_item(&l, 0, 1).dy, -89, 1e-3f));
}

// The Consoles stack with a pad behind the selection (docs/controller-art.md): its reach is the larger of the item's
// own and the pad's half ± its offset plus 10 dp; only the steps next to the selection grow, further steps don't.
static void pad_reach(void) {
	StackSizes c = OLD_CONSOLES;				  // h 100, s 0.5, g 16, cap 26
	assert(c.extra_up == 0 && c.extra_down == 0); // no pad: today's offsets (offsets_on_y)
	// a 2:1 pad in 2.6 h x 1.7 h (260 x 170) draws 260 x 130; centred 13 below the item (the logo and its count)
	float up, down;
	Stack_padExtra(&c, 130, 13, 10, &up, &down);
	assert(near(up, 65 - 13 + 10 - 50, 1e-4f) && near(down, 65 + 13 + 10 - 76, 1e-4f)); // 12 and 12
	// a pad inside the item's own reach adds nothing
	Stack_padExtra(&c, 60, 13, 10, &up, &down);
	assert(up == 0 && down == 0);
	Stack_padExtra(&c, 130, 13, 10, &c.extra_up, &c.extra_down);
	float first = 50 + 16 + 25, step = 50 + 16;
	assert(near(Stack_item(&c, 4, 5).dy, -(first + 12), 1e-3f) && near(Stack_item(&c, 3, 5).dy, -(first + 12 + step), 1e-3f));
	assert(near(Stack_item(&c, 6, 5).dy, first + 12 + 26, 1e-3f) && near(Stack_item(&c, 7, 5).dy, first + 12 + step + 26, 1e-3f));
	// half a step in: the room eases in with the offset, as the cap's
	assert(near(Stack_item(&c, 5.5f, 5).dy, (first + 12) / 2 + 13, 1e-3f));
}

static void fades(void) {
	StackSizes c = OLD_CONSOLES;
	assert(near(Stack_item(&c, 1, 0).alpha, 0.5f, 1e-5f));			 // neighbour 1 at 50%
	assert(near(Stack_item(&c, 2, 0).alpha, 0.38f, 1e-5f));			 // then 0.12 less per step
	assert(near(Stack_item(&c, 3, 0).alpha, 0.26f, 1e-5f));			 //
	assert(near(Stack_item(&c, 0.5f, 0).alpha, 0.75f, 1e-5f));		 // 1 → 0.5 over the first step
	assert(near(Stack_item(&c, 3.5f, 0).alpha, 0.2f * 0.5f, 1e-5f)); // fading out over 3..4 (floor 0.2, halfway)
	assert(near(Stack_item(&c, 3.25f, 0).alpha, 0.23f * 0.75f, 1e-5f));
	assert(!Stack_item(&c, 4, 0).visible && !Stack_item(&c, -4, 0).visible); // hidden from 4 on
	assert(Stack_item(&c, 3.99f, 0).visible);
	assert(near(Stack_item(&c, 0, 2).alpha, Stack_item(&c, 4, 2).alpha, 1e-6f)); // the same both ways
	StackSizes t = Stack_mainSizes(STACK_MAIN_TOOLS, SPS_W);
	assert(near(Stack_item(&t, 6, 0).alpha, 0, 1e-6f) && !Stack_item(&t, 6, 0).visible); // d 6: hidden, alpha 0
	// Consoles: its neighbours at 0.65 x the curve (0.325 one step out), the selection unchanged, eased in over the step
	StackSizes cc = Stack_mainSizes(STACK_MAIN_CONSOLES, SPS_W);
	assert(near(Stack_item(&cc, 0, 0).alpha, 1, 1e-6f));
	assert(near(Stack_item(&cc, 1, 0).alpha, 0.325f, 1e-5f) && near(Stack_item(&cc, 2, 0).alpha, 0.38f * 0.65f, 1e-5f));
	assert(near(Stack_item(&cc, 0.5f, 0).alpha, 0.75f * 0.825f, 1e-5f));
}

static void selection_centre(void) {
	// y = body/2 − cap/2 (dp from the body top), and its px on each screen (floor(v + 0.5))
	assert(near(Stack_selectionY(280, 26), 127, 1e-4f));
	assert(near(Stack_selectionY(280, 0), 140, 1e-4f));
	StackSizes c = OLD_CONSOLES;
	assert(84 + px(Stack_selectionY(BRICK_BODY, c.cap), BRICK_PD) == 356); // Brick: 84 + 272
	assert(56 + px(Stack_selectionY(SPS_BODY, c.cap), SPS_PD) == 341);	   // SPS: 56 + 285
	StackSizes t = Stack_mainSizes(STACK_MAIN_TOOLS, BRICK_W);
	assert(84 + px(Stack_selectionY(BRICK_BODY, t.cap), BRICK_PD) == 384); // the body's middle
	assert(56 + px(Stack_selectionY(SPS_BODY, t.cap), SPS_PD) == 360);
	// Consoles, Brick: the neighbour under the selection at 127 + 91 + 26 = 244 dp → 84 + 523 px
	assert(84 + px(Stack_selectionY(BRICK_BODY, c.cap) + Stack_item(&c, 1, 0).dy, BRICK_PD) == 84 + 523);
}

static void visible_range(void) {
	int f, l;
	StackSizes c = OLD_CONSOLES;
	Stack_visibleRange(&c, 0, 0, BRICK_BODY, &f, &l);
	assert(l < f);
	Stack_visibleRange(&c, 1, 0, BRICK_BODY, &f, &l);
	assert(f == 0 && l == 0);
	// Brick (280 dp), Consoles at 5: 4 (centre 36) and 6 (244) show; 3 (−30) and 7 (310) fall outside the body
	Stack_visibleRange(&c, 10, 5, BRICK_BODY, &f, &l);
	assert(f == 4 && l == 6);
	// SPS (425.6 dp, selection at 199.8): 2 (−23.2, its lower edge 1.8 inside) to 8 (448.8, its top 423.8 inside)
	StackSizes cs = OLD_CONSOLES;
	Stack_visibleRange(&cs, 10, 5, SPS_BODY, &f, &l);
	assert(f == 2 && l == 8);
	// at the ends: clamped to the list
	Stack_visibleRange(&cs, 10, 0, SPS_BODY, &f, &l);
	assert(f == 0 && l == 3);
	Stack_visibleRange(&cs, 10, 9, SPS_BODY, &f, &l);
	assert(f == 6 && l == 9);
	// Tools, Brick: centre 140, neighbours at 18 and 262 (half 42: both reach in), 2 steps (−76, 356) don't
	StackSizes t = Stack_mainSizes(STACK_MAIN_TOOLS, BRICK_W);
	Stack_visibleRange(&t, 10, 5, BRICK_BODY, &f, &l);
	assert(f == 4 && l == 6);
	// mid-slide the range follows pos
	Stack_visibleRange(&t, 10, 5.5f, BRICK_BODY, &f, &l);
	assert(f == 4 && l == 7);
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

// Consoles' "N games" belongs to its item: its top is 8 dp under the item's drawn logo, both scaled about the item's
// live centre, fading 1 − d over the step. Settled it is exactly 8 dp under the selected logo; during a slide it never
// sits on a logo (the outgoing one's count against the rising logo, the incoming one's against the next logo below).
#define COUNT_LINE_DP 24.0f // the 14 sp count's line (Brick ~50 px / 2.143, SPS ~34 px / 1.429), rounded up
static void count_on_item(void) {
	StackCount k = Stack_countOn(127, 1, 60, 8, 0);
	assert(near(k.top, 127 + 30 + 8, 1e-4f) && near(k.alpha, 1, 1e-6f) && near(k.scale, 1, 1e-6f));
	// Brick px, settled: centre 356, a 214 px logo, 8 dp = 17 px → 480 (the fixed-slot rule's own value)
	k = Stack_countOn(356, 1, 214, 17, 0);
	assert(Stack_round(k.top) == 356 + 107 + 17);
	assert(near(Stack_countOn(0, 1, 60, 8, 1).alpha, 0, 1e-6f) && near(Stack_countOn(0, 1, 60, 8, 0.25f).alpha, 0.75f, 1e-6f));
	assert(near(Stack_countOn(0, 0.5f, 60, 8, 1.5f).alpha, 0, 1e-6f));

	const float screens[2][2] = {{BRICK_W, BRICK_BODY}, {SPS_W, SPS_BODY}};
	const float share[3] = {1, 0.6f, 0.3f}; // a logo filling the slot's height, a mid one, a wide one
	for (int sc = 0; sc < 2; sc++) {
		StackSizes c = Stack_mainSizes(STACK_MAIN_CONSOLES, screens[sc][0]);
		const float drawn[3] = {c.item_h * share[0], c.item_h * share[1], c.item_h * share[2]};
		float sel_y = Stack_selectionY(screens[sc][1], c.cap);
		for (int a = 0; a < 3; a++) {
			for (int b = 0; b < 3; b++) {
				// DOWN from item 0 to item 1 (UP is the same positions in reverse): pos 0 → 1
				for (int step = 0; step <= 100; step++) {
					float pos = step / 100.0f;
					StackItem out = Stack_item(&c, 0, pos), in = Stack_item(&c, 1, pos), next = Stack_item(&c, 2, pos);
					float out_cy = sel_y + out.dy, in_cy = sel_y + in.dy, next_cy = sel_y + next.dy;
					StackCount co = Stack_countOn(out_cy, out.scale, drawn[a], 8, out.d);
					StackCount ci = Stack_countOn(in_cy, in.scale, drawn[b], 8, in.d);
					// the count follows its item's live position
					assert(near(co.top, out_cy + (drawn[a] / 2 + 8) * out.scale, 1e-3f));
					assert(near(ci.top, in_cy + (drawn[b] / 2 + 8) * in.scale, 1e-3f));
					float in_logo_top = in_cy - drawn[b] * in.scale / 2;
					float next_logo_top = next_cy - c.item_h * next.scale / 2; // the tallest logo below
					if (co.alpha > 0)
						assert(co.top + COUNT_LINE_DP * co.scale <= in_logo_top + 1e-3f);
					if (ci.alpha > 0)
						assert(ci.top + COUNT_LINE_DP * ci.scale <= next_logo_top + 1e-3f);
					// and never above its own logo's bottom
					assert(co.top >= out_cy + drawn[a] * out.scale / 2 && ci.top >= in_cy + drawn[b] * in.scale / 2);
				}
			}
		}
	}
}

int main(void) {
	slot_tables();
	offsets_on_y();
	pad_reach();
	fades();
	selection_centre();
	visible_range();
	edge_fade();
	rounding();
	navigation();
	count_on_item();
	game_geometry();
	steps();
	printf("test_stack_model: all passed\n");
	return 0;
}
