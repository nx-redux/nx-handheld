// Home's Grid on its unit grid (nextui/home_grid.h): the units per device, the bands under the top row, the packing,
// the scroll, the D-pad and the selection look.
#include "../../nextui/home_grid.h"
#include "config.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static int near(float a, float b) {
	return fabsf(a - b) < 0.01f;
}

static const HomeGridFrame BRICK = {1024, 768, 3.0f * 30 / 42, 3.0f * 12 / 14, 43, 84, 84, true, false};
static const HomeGridFrame BRICK_PRO = {1024, 768, 2.5f * 30 / 42, 2.5f * 12 / 14, 36, 70, 70, false, false};
static const HomeGridFrame SMART_PRO_S = {1280, 720, 2.25f * 30 / 42, 2.25f * 12 / 14, 32, 63, 63, false, false};

// Continue, This month, Most played, two pins and a shelf game.
static const HomeGridItem ITEMS6[] = {
	{HOME_TILE_CONTINUE, 0},
	{HOME_TILE_MONTH, 0},
	{HOME_TILE_MOST, 0},
	{HOME_TILE_GAME, 0},
	{HOME_TILE_GAME, 1},
	{HOME_TILE_SHELF, 0},
};

static void rect_is(const HomeGrid* g, int k, float x, float y, float w, float h) {
	const HomeRect* r = &g->tiles[k].r;
	if (!(near(r->x, x) && near(r->y, y) && near(r->w, w) && near(r->h, h))) {
		printf("tile %d: %.3f %.3f %.3f %.3f\n", k, r->x, r->y, r->w, r->h);
		assert(0);
	}
}

static void brick_units(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK, ITEMS6, 6, &g);
	// the most even columns whose unit is still 56 dp
	assert(g.b.cols == 6 && near(g.b.unit, 134.905f) && near(g.b.gap, 25.714f));
	assert(near(g.b.name_top, 84) && near(g.b.name_row, 51.429f) && near(g.b.reason_row, 41.143f)); // 20 and 16 sp
	assert(near(g.b.name_foot, 185.143f) && near(g.b.top, 206.571f));
	assert(near(g.b.view_top, 185.143f) && near(g.b.view_bottom, 684));
	assert(near(g.b.tile_h, 295.524f) && near(g.b.pitch, 321.238f));
	assert(near(g.b.fade, 42.857f) && near(g.b.ring_out, 10.714f));
}

static void brick_pack(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK, ITEMS6, 6, &g);
	assert(g.n == 6 && g.rows == 3);
	rect_is(&g, 0, 43, 206.571f, 616.762f, 295.524f); // Continue, two thirds of the width
	assert(g.row[0] == 0 && g.units[0] == 4);
	assert(g.row[1] == 0 && g.col[1] == 4);
	rect_is(&g, 1, 685.476f, 206.571f, 295.524f, 295.524f); // This month beside it
	assert(g.row[2] == 1 && g.col[2] == 0);
	rect_is(&g, 2, 43, 527.810f, 295.524f, 295.524f);
	assert(g.row[3] == 1 && g.col[3] == 2 && g.row[4] == 1 && g.col[4] == 4);
	assert(near(g.tiles[3].r.x, 364.238f) && near(g.tiles[4].r.x, 685.476f));
	assert(g.row[5] == 2 && g.col[5] == 0 && near(g.tiles[5].r.y, 849.048f));
	for (int k = 0; k < 6; k++)
		assert(g.tiles[k].kind == ITEMS6[k].kind && g.tiles[k].ref == ITEMS6[k].ref);
}

static void brick_scroll(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK, ITEMS6, 6, &g);
	assert(near(g.scroll_end, 514.143f));
	assert(near(HomeGrid_scrollFor(&g, 0), 0) && near(HomeGrid_scrollFor(&g, 1), 0));
	assert(near(HomeGrid_scrollFor(&g, 2), 241.000f));
	assert(near(HomeGrid_scrollFor(&g, 4), 241.000f));
	assert(near(HomeGrid_scrollFor(&g, 5), 514.143f)); // the last row: clamped to the end
	assert(HomeGrid_moreBelowEnd(0, g.scroll_end));
	assert(!HomeGrid_moreBelowEnd(514.143f, g.scroll_end));
	assert(HomeGrid_moreBelowEnd(0, 1) && !HomeGrid_moreBelowEnd(0.5f, 1) && !HomeGrid_moreBelowEnd(0, 0));
	// Continue alone: clear of the bottom fade, no scroll
	HomeGrid_compute(&BRICK, ITEMS6, 1, &g);
	assert(g.rows == 1 && near(g.scroll_end, 0));
}

static void brick_dropped_row(void) {
	HomeGridFrame f = BRICK;
	f.bottom_row = 0;
	HomeGrid g;
	HomeGrid_compute(&f, ITEMS6, 6, &g);
	assert(near(g.b.view_bottom, 742.286f) && near(g.scroll_end, 455.857f));
}

static void brickpro_smartpro(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK_PRO, ITEMS6, 6, &g);
	assert(g.b.cols == 8 && near(g.b.unit, 100.250f) && near(g.b.top, 137.857f) && near(g.b.view_bottom, 698));
	assert(near(g.b.reason_row, 0)); // one line
	assert(g.rows == 2);
	assert(g.row[0] == 0 && g.col[0] == 0 && g.row[1] == 0 && g.col[1] == 4 && g.row[2] == 0 && g.col[2] == 6);
	assert(g.row[3] == 1 && g.row[4] == 1 && g.row[5] == 1);
	assert(near(g.scroll_end, 0));

	HomeGrid_compute(&SMART_PRO_S, ITEMS6, 6, &g);
	assert(g.b.cols == 10 && near(g.b.unit, 104.243f) && near(g.b.top, 124.071f) && near(g.b.name_foot, 108.000f));
	assert(g.rows == 2);
	assert(g.row[3] == 0 && g.col[3] == 8);
	assert(g.row[4] == 1 && g.row[5] == 1);
	assert(near(g.scroll_end, 0));
}

static void brick_landscape(void) {
	HomeGridFrame f = BRICK;
	f.landscape = true; // 8 columns: two landscape tiles across
	HomeGrid g;
	HomeGrid_compute(&f, ITEMS6, 6, &g);
	assert(g.b.cols == 8 && near(g.b.unit, 94.750f));
	assert(near(g.tiles[0].r.w, 456.143f) && near(g.tiles[0].r.h, 215.214f));
	assert(g.row[1] == 0 && g.col[1] == 4 && near(g.tiles[1].r.x, 524.857f));
	assert(g.row[2] == 1 && g.col[2] == 0);
	for (int k = 0; k < 6; k++)
		assert(g.units[k] == HOMEGRID_WIDE_UNITS);
	assert(HomeGrid_units(HOME_TILE_GAME, true) == 4 && HomeGrid_units(HOME_TILE_GAME, false) == 2);
	assert(HomeGrid_units(HOME_TILE_CONTINUE, false) == 4);

	f = SMART_PRO_S;
	f.landscape = true; // 12 columns: three across
	HomeGrid_compute(&f, ITEMS6, 6, &g);
	assert(g.b.cols == 12 && near(g.b.unit, 83.655f));
	assert(g.row[0] == 0 && g.row[1] == 0 && g.row[2] == 0 && g.col[2] == 8 && g.row[3] == 1);
}

static void step_is(const HomeGrid* g, int from, HomeDir dir, bool tools, bool fresh, HomeGridMove want, int to) {
	int index = from;
	HomeGridMove got = HomeGrid_step(g, &index, dir, tools, fresh);
	if (got != want || index != to) {
		printf("step from %d dir %d: move %d index %d (want %d %d)\n", from, dir, got, index, want, to);
		assert(0);
	}
}

static void step(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK, ITEMS6, 6, &g);
	// Continue's centre 351.38 is 160.62 from Most played's and the first pin's: the tie goes left
	step_is(&g, 0, HOME_DIR_DOWN, false, true, HOMEGRID_MOVED, 2);
	step_is(&g, 1, HOME_DIR_DOWN, false, true, HOMEGRID_MOVED, 4);
	step_is(&g, 3, HOME_DIR_DOWN, false, true, HOMEGRID_MOVED, 5);
	step_is(&g, 2, HOME_DIR_UP, false, true, HOMEGRID_MOVED, 0);
	step_is(&g, 3, HOME_DIR_UP, false, true, HOMEGRID_MOVED, 0);
	step_is(&g, 4, HOME_DIR_UP, false, true, HOMEGRID_MOVED, 1);
	step_is(&g, 0, HOME_DIR_RIGHT, false, true, HOMEGRID_MOVED, 1);
	step_is(&g, 1, HOME_DIR_RIGHT, false, true, HOMEGRID_TAB_NEXT, 1);
	step_is(&g, 0, HOME_DIR_LEFT, false, true, HOMEGRID_TAB_PREV, 0);
	step_is(&g, 2, HOME_DIR_RIGHT, false, true, HOMEGRID_MOVED, 3);
	step_is(&g, 4, HOME_DIR_RIGHT, false, true, HOMEGRID_TAB_NEXT, 4);
	step_is(&g, 4, HOME_DIR_LEFT, false, true, HOMEGRID_MOVED, 3);
	// no tools: the grid wraps on a fresh press
	step_is(&g, 5, HOME_DIR_DOWN, false, true, HOMEGRID_MOVED, 0);
	step_is(&g, 0, HOME_DIR_UP, false, true, HOMEGRID_MOVED, 5);
	step_is(&g, 5, HOME_DIR_DOWN, false, false, HOMEGRID_STAY, 5);
	// tools: the bar
	step_is(&g, 5, HOME_DIR_DOWN, true, true, HOMEGRID_TO_BAR, 5);
	step_is(&g, 0, HOME_DIR_UP, true, true, HOMEGRID_TO_BAR, 0);
	step_is(&g, 0, HOME_DIR_UP, true, false, HOMEGRID_STAY, 0);
	// out of range
	step_is(&g, 6, HOME_DIR_DOWN, false, true, HOMEGRID_STAY, 6);
}

static void nearest(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK, ITEMS6, 6, &g);
	assert(HomeGrid_nearestInRow(&g, 1, 0) == 2);
	assert(HomeGrid_nearestInRow(&g, 1, 1000) == 4);
	assert(HomeGrid_nearestInRow(&g, 7, 0) == -1);
	assert(near(HomeGrid_centreX(&g, 0), 351.381f) && near(HomeGrid_centreX(&g, 1), 833.238f));
	assert(HomeGrid_find(&g, HOME_TILE_SHELF, 0) == 5);
	assert(HomeGrid_find(&g, HOME_TILE_GAME, 1) == 4);
	assert(HomeGrid_find(&g, HOME_TILE_MOST, 7) == 2); // any ref
	assert(HomeGrid_find(&g, HOME_TILE_GAME, 3) == -1);
}

static void looks(void) {
	assert(HomeGrid_artLevel(UNSELECTED_ART_ROW_FOCUS, true, false) == 256);
	assert(HomeGrid_artLevel(UNSELECTED_ART_ROW_FOCUS, true, true) == 256);
	assert(HomeGrid_artLevel(UNSELECTED_ART_ROW_FOCUS, false, true) == 256);
	assert(HomeGrid_artLevel(UNSELECTED_ART_ROW_FOCUS, false, false) == 154);
	assert(HomeGrid_artLevel(UNSELECTED_ART_FULL_COLOUR, false, false) == 256);
	assert(HomeGrid_artLevel(UNSELECTED_ART_GREYSCALE, true, false) == 256);
	assert(HomeGrid_artLevel(UNSELECTED_ART_GREYSCALE, false, true) == 115);
	assert(!HomeGrid_ringShown(UNSELECTED_ART_GREYSCALE, false));
	assert(HomeGrid_ringShown(UNSELECTED_ART_GREYSCALE, true));
	assert(HomeGrid_ringShown(UNSELECTED_ART_ROW_FOCUS, false));
	assert(HomeGrid_ringShown(UNSELECTED_ART_FULL_COLOUR, false));
}

static void empty_and_clamp(void) {
	HomeGrid g;
	HomeGrid_compute(&BRICK, ITEMS6, 0, &g);
	assert(g.n == 0 && g.rows == 0 && near(g.scroll_end, 0));
	assert(near(HomeGrid_scrollFor(&g, -1), 0));
	assert(!HomeGrid_moreBelowEnd(0, g.scroll_end));
	int index = 0;
	assert(HomeGrid_step(&g, &index, HOME_DIR_DOWN, false, true) == HOMEGRID_STAY);
	HomeGridItem many[40];
	for (int k = 0; k < 40; k++)
		many[k] = (HomeGridItem){HOME_TILE_GAME, k};
	HomeGrid_compute(&BRICK, many, 40, &g);
	assert(g.n == HOMEGRID_MAX && g.rows == 11); // three games a row
}

static void top_row_empty(void) {
	// Brick (two-line): row 1 centred in the 84 px top bar, row 2 directly under it, tiles move up
	HomeGridFrame f = BRICK;
	f.top_row_empty = true;
	HomeGrid g;
	HomeGrid_compute(&f, ITEMS6, 6, &g);
	assert(near(g.b.name_top, (84.0f - g.b.name_row) / 2.0f));
	assert(near(g.b.name_foot, g.b.name_top + g.b.name_row + g.b.reason_row + HOMEGRID_NAME_PAD_DP * f.px_per_dp));
	assert(g.b.name_foot > 84.0f && g.b.name_foot < 120.0f);
	assert(near(g.b.top, g.b.name_foot + HOMEGRID_NAME_GAP_DP * f.px_per_dp));

	// Smart Pro S (one-line): row 1 centred in the 63 px top bar, name_foot clamped to top_row so tiles clear icons
	f = SMART_PRO_S;
	f.top_row_empty = true;
	HomeGrid_compute(&f, ITEMS6, 6, &g);
	assert(near(g.b.name_top, (63.0f - g.b.name_row) / 2.0f));
	assert(near(g.b.reason_row, 0));
	assert(near(g.b.name_foot, 63.0f));
	assert(near(g.b.top, 63.0f + HOMEGRID_NAME_GAP_DP * f.px_per_dp));

	// no_name with top_row_empty: name_foot stays at top_row so tiles still clear the status icons
	f = BRICK;
	f.no_name = true;
	f.top_row_empty = true;
	HomeGrid_compute(&f, ITEMS6, 6, &g);
	assert(near(g.b.name_top, 84.0f) && near(g.b.name_foot, 84.0f) && near(g.b.name_row, 0));
}

int main(void) {
	brick_units();
	brick_pack();
	brick_scroll();
	brick_dropped_row();
	brickpro_smartpro();
	brick_landscape();
	step();
	nearest();
	looks();
	empty_and_clamp();
	top_row_empty();
	printf("test_home_grid: ok\n");
	return 0;
}
