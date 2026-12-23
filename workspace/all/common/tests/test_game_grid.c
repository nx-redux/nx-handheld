// The game lists' Grid on Home's Grid frame (nextui/game_grid.h): the cells per device, the scroll, the rows a frame
// draws, the D-pad and the name line's parts.
#include "../../nextui/game_grid.h"
#include "../../nextui/grid_step.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int near(float a, float b) {
	return fabsf(a - b) < 0.01f;
}

#define BRICK_DP (3.0f * 30 / 42)
#define BRICK_SP (3.0f * 12 / 14)
#define BRICK_PRO_DP (2.5f * 30 / 42)
#define BRICK_PRO_SP (2.5f * 12 / 14)
#define SPS_DP (2.25f * 30 / 42)
#define SPS_SP (2.25f * 12 / 14)

static const HomeGridFrame BRICK = {1024, 768, BRICK_DP, BRICK_SP, 43, 84, 84, true, false, false};
static const HomeGridFrame BRICK_WIDE = {1024, 768, BRICK_DP, BRICK_SP, 43, 84, 84, true, true, false};
static const HomeGridFrame BRICK_PRO = {1024, 768, BRICK_PRO_DP, BRICK_PRO_SP, 36, 70, 70, true, false, false};
static const HomeGridFrame BRICK_PRO_WIDE = {1024, 768, BRICK_PRO_DP, BRICK_PRO_SP, 36, 70, 70, true, true, false};
static const HomeGridFrame SPS = {1280, 720, SPS_DP, SPS_SP, 32, 63, 63, true, false, false};
static const HomeGridFrame SPS_WIDE = {1280, 720, SPS_DP, SPS_SP, 32, 63, 63, true, true, false};

static void rect_is(const GameGrid* g, int i, float x, float y, float w, float h) {
	HomeRect r = GameGrid_rect(g, i);
	if (!(near(r.x, x) && near(r.y, y) && near(r.w, w) && near(r.h, h))) {
		printf("tile %d: %.3f %.3f %.3f %.3f\n", i, r.x, r.y, r.w, r.h);
		assert(0);
	}
}

static void units(void) {
	GameGrid g;
	GameGrid_compute(&BRICK, 15, &g);
	assert(g.b.cols == 6 && near(g.b.unit, 134.905f) && near(g.b.gap, 25.714f));
	assert(g.units == 2 && g.across == 3 && near(g.tile_w, 295.524f) && near(g.b.tile_h, 295.524f));
	assert(near(g.b.pitch, 321.238f) && near(g.b.name_foot, 185.143f) && near(g.b.top, 206.571f));
	assert(near(g.b.view_bottom, 684) && near(g.edge, 43));
	assert(g.n == 15 && g.rows == 5 && near(g.scroll_end, 1156.619f));

	GameGrid_compute(&BRICK_WIDE, 15, &g);
	assert(g.b.cols == 8 && near(g.b.unit, 94.75f) && g.units == HOMEGRID_WIDE_UNITS && g.across == 2);
	assert(near(g.tile_w, 456.143f) && near(g.b.tile_h, 215.214f) && near(g.b.pitch, 240.929f));
	assert(g.rows == 8 && near(g.scroll_end, 1477.857f));

	GameGrid_compute(&BRICK_PRO, 15, &g);
	assert(g.b.cols == 8 && near(g.b.unit, 100.25f) && near(g.b.gap, 21.429f) && g.across == 4);
	assert(near(g.tile_w, 221.929f) && near(g.b.tile_h, 221.929f) && near(g.b.pitch, 243.357f));
	assert(near(g.b.name_foot, 154.286f) && near(g.b.top, 172.143f) && near(g.b.view_bottom, 698));
	assert(g.rows == 4 && near(g.scroll_end, 470.786f));

	GameGrid_compute(&BRICK_PRO_WIDE, 15, &g);
	assert(g.across == 2 && near(g.tile_w, 465.286f) && near(g.b.tile_h, 221.929f) && near(g.scroll_end, 1444.214f));

	GameGrid_compute(&SPS, 15, &g);
	assert(g.b.cols == 10 && near(g.b.unit, 104.243f) && near(g.b.gap, 19.286f) && g.across == 5);
	assert(near(g.tile_w, 227.771f) && near(g.b.pitch, 247.057f));
	assert(near(g.b.name_foot, 138.857f) && near(g.b.top, 154.929f) && near(g.b.view_bottom, 657));
	assert(g.rows == 3 && near(g.scroll_end, 259.993f));

	GameGrid_compute(&SPS_WIDE, 15, &g);
	assert(g.b.cols == 12 && near(g.b.unit, 83.655f) && g.across == 3);
	assert(near(g.tile_w, 392.476f) && near(g.b.tile_h, 186.595f) && near(g.b.pitch, 205.881f));
	assert(g.rows == 5 && near(g.scroll_end, 548.226f));
}

static void cells(void) {
	GameGrid g;
	GameGrid_compute(&BRICK, 15, &g);
	rect_is(&g, 4, 364.238f, 527.810f, 295.524f, 295.524f);
	rect_is(&g, 14, 685.476f, 1491.524f, 295.524f, 295.524f);
	assert(GameGrid_row(&g, 14) == 4 && GameGrid_col(&g, 14) == 2);

	GameGrid_compute(&BRICK_WIDE, 15, &g);
	rect_is(&g, 4, 43, 688.429f, 456.143f, 215.214f);

	GameGrid_compute(&BRICK_PRO, 15, &g);
	rect_is(&g, 14, 522.714f, 902.214f, 221.929f, 221.929f);

	GameGrid_compute(&SPS_WIDE, 15, &g);
	rect_is(&g, 4, 443.762f, 360.810f, 392.476f, 186.595f);
}

static void scroll(void) {
	GameGrid g;
	GameGrid_compute(&BRICK, 15, &g);
	assert(near(GameGrid_scrollFor(&g, 2), 0));
	assert(near(GameGrid_scrollFor(&g, 5), 241.0f));
	assert(near(GameGrid_scrollFor(&g, 8), 562.238f));
	assert(near(GameGrid_scrollFor(&g, 11), 883.476f));
	assert(near(GameGrid_scrollFor(&g, 14), 1156.619f)); // clamped to the end
	assert(near(GameGrid_scrollFor(&g, -1), 0) && near(GameGrid_scrollFor(&g, 15), 0));
	assert(HomeGrid_moreBelowEnd(0, g.scroll_end) && !HomeGrid_moreBelowEnd(1156.619f, g.scroll_end));

	GameGrid_compute(&BRICK_WIDE, 15, &g);
	assert(near(GameGrid_scrollFor(&g, 2), 120.536f) && near(GameGrid_scrollFor(&g, 4), 361.464f));

	GameGrid_compute(&BRICK_PRO, 15, &g);
	assert(near(GameGrid_scrollFor(&g, 6), 100.321f) && near(GameGrid_scrollFor(&g, 14), 470.786f));

	GameGrid_compute(&SPS, 15, &g);
	assert(near(GameGrid_scrollFor(&g, 7), 117.943f) && near(GameGrid_scrollFor(&g, 12), 259.993f));

	GameGrid_compute(&SPS_WIDE, 15, &g);
	assert(near(GameGrid_scrollFor(&g, 5), 56.179f));

	GameGrid_compute(&BRICK, 0, &g);
	assert(g.rows == 0 && near(g.scroll_end, 0) && near(GameGrid_scrollFor(&g, 0), 0));
	GameGrid_compute(&BRICK, -3, &g);
	assert(g.n == 0 && g.rows == 0);
	GameGrid_compute(&BRICK, 1, &g);
	assert(g.rows == 1 && near(g.scroll_end, 0));
	GameGrid_compute(&BRICK, 3, &g);
	assert(g.rows == 1 && near(g.scroll_end, 0));
}

static void rows(void) {
	GameGrid g;
	int first, last;
	GameGrid_compute(&BRICK, 15, &g);
	GameGrid_rows(&g, 0, 84, 684, &first, &last);
	assert(first == 0 && last == 1);
	GameGrid_rows(&g, 241, 84, 684, &first, &last);
	assert(first == 0 && last == 2);
	// mid-scroll: row 0 is gone above the top row
	GameGrid_rows(&g, 562.238f, 84, 684, &first, &last);
	assert(first == 1 && last == 3);
	GameGrid_rows(&g, g.scroll_end, 84, 684, &first, &last);
	assert(first == 3 && last == 4);
	GameGrid_compute(&BRICK, 0, &g);
	GameGrid_rows(&g, 0, 84, 684, &first, &last);
	assert(first > last);
}

static void bands(void) {
	GameGrid g;
	HomeGridFrame f = BRICK;
	f.no_name = true; // nothing on the name line: the first row the ring's room under the top row
	GameGrid_compute(&f, 15, &g);
	assert(near(g.b.name_foot, 84) && near(g.b.view_top, 84) && near(g.b.top, 105.429f));
	assert(near(g.scroll_end, 1055.476f) && near(GameGrid_scrollFor(&g, 3), 190.429f));

	f = BRICK;
	f.bottom_row = 0;
	GameGrid_compute(&f, 15, &g);
	assert(near(g.b.view_bottom, 742.286f) && near(g.scroll_end, 1098.333f));
	assert(near(GameGrid_scrollFor(&g, 3), 211.857f));
}

static void step_is(const GameGrid* g, int from, HomeDir dir, int side, bool fresh, GridStepMove want,
					int to) {
	int i = from;
	// a list's grid: UP and DOWN wrap
	GridStepMove m = GridStep_move(g->n, g->across, &i, dir, (GridStepEnds){side, true}, fresh);
	if (m != want || i != to) {
		printf("step from %d dir %d side %d fresh %d: move %d index %d\n", from, dir, side, fresh, m, i);
		assert(0);
	}
}

static void step(void) {
	GameGrid g;
	GameGrid_compute(&BRICK, 15, &g);
	// the end of the first row
	step_is(&g, 2, HOME_DIR_RIGHT, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_STAY, 2);
	step_is(&g, 2, HOME_DIR_RIGHT, GRIDSTEP_SIDE_WRAP, true, GRIDSTEP_MOVED, 0);
	step_is(&g, 2, HOME_DIR_RIGHT, GRIDSTEP_SIDE_WRAP, false, GRIDSTEP_STAY, 2);
	step_is(&g, 2, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_NEXT, 2);
	step_is(&g, 2, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, false, GRIDSTEP_STAY, 2);
	// the list's first tile
	step_is(&g, 0, HOME_DIR_LEFT, GRIDSTEP_SIDE_WRAP, true, GRIDSTEP_MOVED, 14);
	step_is(&g, 0, HOME_DIR_LEFT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_PREV, 0);
	step_is(&g, 0, HOME_DIR_LEFT, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_STAY, 0);
	// within a row
	step_is(&g, 13, HOME_DIR_RIGHT, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_MOVED, 14);
	step_is(&g, 14, HOME_DIR_RIGHT, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_STAY, 14);
	step_is(&g, 4, HOME_DIR_LEFT, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_MOVED, 3);
	// up and down a column, wrapping on a fresh press only
	step_is(&g, 4, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_MOVED, 7);
	step_is(&g, 4, HOME_DIR_UP, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_MOVED, 1);
	step_is(&g, 1, HOME_DIR_UP, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_MOVED, 13);
	step_is(&g, 1, HOME_DIR_UP, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_STAY, 1);
	step_is(&g, 13, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_MOVED, 1);
	step_is(&g, 13, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_STAY, 13);

	// a short last row: the last tile when the column's spot is empty
	GameGrid_compute(&BRICK, 14, &g);
	step_is(&g, 2, HOME_DIR_UP, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_MOVED, 13);
	step_is(&g, 11, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_MOVED, 13);

	// one row: up and down stay
	GameGrid_compute(&BRICK, 2, &g);
	step_is(&g, 0, HOME_DIR_UP, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_STAY, 0);
	step_is(&g, 1, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_STAY, 1);

	GameGrid_compute(&BRICK, 0, &g);
	step_is(&g, 0, HOME_DIR_RIGHT, GRIDSTEP_SIDE_WRAP, true, GRIDSTEP_STAY, 0);
	step_is(&g, 0, HOME_DIR_DOWN, GRIDSTEP_SIDE_WRAP, true, GRIDSTEP_STAY, 0);
	// empty root tab still switches tabs on a fresh LEFT/RIGHT press
	step_is(&g, 0, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_NEXT, 0);
	step_is(&g, 0, HOME_DIR_LEFT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_PREV, 0);
	step_is(&g, 0, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, false, GRIDSTEP_STAY, 0);
}

// The Consoles and Collections tabs' grid: UP and DOWN stop at the ends, LEFT and RIGHT switch tab or, with no tab to
// switch to, wrap within the row.
static void step_rows_stop(void) {
	static const struct {
		int from;
		HomeDir dir;
		int side;
		bool fresh;
		GridStepMove want;
		int to;
	} T[] = {
		{1, HOME_DIR_UP, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_STAY, 1},
		{11, HOME_DIR_DOWN, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_STAY, 11},
		{1, HOME_DIR_DOWN, GRIDSTEP_SIDE_TAB, false, GRIDSTEP_MOVED, 6},
		{11, HOME_DIR_UP, GRIDSTEP_SIDE_TAB, false, GRIDSTEP_MOVED, 6},
		{0, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, false, GRIDSTEP_MOVED, 1},
		{8, HOME_DIR_DOWN, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_MOVED, 11}, // the short last row: its last tile
		{4, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_NEXT, 4},
		{5, HOME_DIR_LEFT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_PREV, 5},
		{11, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, false, GRIDSTEP_STAY, 11},
		{9, HOME_DIR_RIGHT, GRIDSTEP_SIDE_WRAP_ROW, true, GRIDSTEP_MOVED, 5},
		{5, HOME_DIR_LEFT, GRIDSTEP_SIDE_WRAP_ROW, true, GRIDSTEP_MOVED, 9},
		{11, HOME_DIR_RIGHT, GRIDSTEP_SIDE_WRAP_ROW, true, GRIDSTEP_MOVED, 10},
		{10, HOME_DIR_LEFT, GRIDSTEP_SIDE_WRAP_ROW, true, GRIDSTEP_MOVED, 11},
		{10, HOME_DIR_LEFT, GRIDSTEP_SIDE_WRAP_ROW, false, GRIDSTEP_STAY, 10},
	};
	for (size_t k = 0; k < sizeof(T) / sizeof(T[0]); k++) { // 5 + 5 + 2
		int i = T[k].from;
		GridStepMove m = GridStep_move(12, 5, &i, T[k].dir, (GridStepEnds){T[k].side, false}, T[k].fresh);
		assert(m == T[k].want && i == T[k].to);
	}
	int i = 0;
	GridStepEnds wrap = {GRIDSTEP_SIDE_WRAP_ROW, false};
	assert(GridStep_move(0, 2, &i, HOME_DIR_RIGHT, wrap, true) == GRIDSTEP_STAY);
}

// No cap on the count: a list of any length keeps its rows, its scroll end and its wrap.
static void huge(void) {
	GameGrid g;
	int n = 100000, last = n - 1;
	GameGrid_compute(&BRICK, n, &g);
	assert(g.n == n && g.rows == 33334 && GameGrid_row(&g, last) == 33333 && GameGrid_col(&g, last) == 0);
	assert(GameGrid_scrollFor(&g, last) == g.scroll_end && g.scroll_end > 0);
	assert(HomeGrid_moreBelowEnd(0, g.scroll_end) && !HomeGrid_moreBelowEnd(g.scroll_end, g.scroll_end));
	int first_row, last_row;
	GameGrid_rows(&g, g.scroll_end, 84, 684, &first_row, &last_row);
	assert(first_row > 0 && last_row == g.rows - 1);
	step_is(&g, last, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_MOVED, 0);
	step_is(&g, last, HOME_DIR_DOWN, GRIDSTEP_SIDE_STOP, false, GRIDSTEP_STAY, last);
	step_is(&g, 2, HOME_DIR_UP, GRIDSTEP_SIDE_STOP, true, GRIDSTEP_MOVED, last); // the last row's empty spot
}

// The Tools tab's one-row name line, as Home's on a wide screen: the tiles' bands under it.
static const HomeGridFrame BRICK_TOOLS = {1024, 768, BRICK_DP, BRICK_SP, 43, 84, 84, false, false, false};
static const HomeGridFrame BRICK_PRO_TOOLS = {1024, 768, BRICK_PRO_DP, BRICK_PRO_SP, 36, 70, 70, false, false, false};
static const HomeGridFrame SPS_TOOLS = {1280, 720, SPS_DP, SPS_SP, 32, 63, 63, false, false, false};

static void tools_columns(void) {
	// as many rows as fit, the fewest columns that hold every tool, never under a square (7 on 6 x 3: 3, 3, 1)
	assert(GameGrid_toolsColumns(7, 6, 3) == 3);
	assert(GameGrid_toolsColumns(7, 5, 2) == 4);
	assert(GameGrid_toolsColumns(9, 5, 2) == 5);
	assert(GameGrid_toolsColumns(2, 10, 4) == 2); // two tools a row, not a column
	assert(GameGrid_toolsColumns(1, 5, 2) == 1);
	// more than fit: every column, the rest scrolls
	assert(GameGrid_toolsColumns(11, 5, 2) == 5);
	assert(GameGrid_toolsColumns(0, 5, 2) == 5 && GameGrid_toolsColumns(3, 0, 2) == 1);
	// rows_fit <= 0 clamps to 1 row: 4 tools need 4 columns, not 3
	assert(GameGrid_toolsColumns(4, 6, 0) == 4 && GameGrid_toolsColumns(4, 6, -2) == 4);
}

static void tools_rows_fit(void) {
	// the room less the bottom fade and the ring's overhang, whole tiles a gap apart; one at least
	float tile = 68 * BRICK_DP, gap = 8 * BRICK_DP, fade = 25 * BRICK_DP;
	assert(GameGrid_toolsRowsFit(684 - 165.429f, tile, gap, fade) == 2);
	assert(GameGrid_toolsRowsFit(2 * tile + gap + fade, tile, gap, fade) == 2);
	assert(GameGrid_toolsRowsFit(2 * tile + gap + fade - 1, tile, gap, fade) == 1);
	assert(GameGrid_toolsRowsFit(10, tile, gap, fade) == 1);
}

static void tools_is(const HomeGridFrame* f, int n, int across, float edge, float top, int rows, float end, float tile,
					 float gap) {
	GameGrid g;
	GameGrid_computeTools(f, n, &g);
	if (!(g.across == across && near(g.edge, edge) && near(g.b.top, top) && g.rows == rows && near(g.scroll_end, end))) {
		printf("tools n %d: across %d edge %.3f top %.3f rows %d end %.3f\n", n, g.across, g.edge, g.b.top, g.rows,
			   g.scroll_end);
		assert(0);
	}
	assert(g.n == n && g.units == 2 && g.b.cols == 2 * across && near(g.b.gap, gap));
	assert(near(g.tile_w, tile) && near(g.b.tile_h, tile) && near(g.b.pitch, tile + gap));
	// the block's last tile ends as far from the right margin as its first starts from the left
	HomeRect last = GameGrid_rect(&g, across - 1);
	assert(near(f->screen_w - f->edge - (last.x + last.w), edge - f->edge));
}

static void tools(void) {
	GameGrid g;
	GameGrid_computeTools(&BRICK_TOOLS, 7, &g);
	// Home's one-row bands: the name line and the view are Home's, the tiles the Tools tab's
	assert(near(g.b.name_foot, 144) && near(g.b.view_top, 144) && near(g.b.view_bottom, 684));
	assert(near(g.b.unit, 64.286f));
	rect_is(&g, 0, 194.857f, 270.429f, 145.714f, 145.714f);
	rect_is(&g, 6, 520.571f, 433.286f, 145.714f, 145.714f);

	// Brick: 5 across and 2 rows fit (tile 145.714 px, gap 17.143 px)
	tools_is(&BRICK_TOOLS, 1, 1, 439.143f, 351.857f, 1, 0, 145.714f, 17.143f);
	tools_is(&BRICK_TOOLS, 4, 2, 357.714f, 270.429f, 2, 0, 145.714f, 17.143f);
	tools_is(&BRICK_TOOLS, 7, 4, 194.857f, 270.429f, 2, 0, 145.714f, 17.143f);
	tools_is(&BRICK_TOOLS, 9, 5, 113.429f, 270.429f, 2, 0, 145.714f, 17.143f);
	tools_is(&BRICK_TOOLS, 14, 5, 113.429f, 189.0f, 3, 0, 145.714f, 17.143f); // 3 rows fit: centred, no scroll
	tools_is(&BRICK_TOOLS, 30, 5, 113.429f, 165.429f, 6, 495.0f, 145.714f, 17.143f);
	// Brick Pro: 7 across, 3 rows (tile 121.429 px, gap 14.286 px)
	tools_is(&BRICK_PRO_TOOLS, 1, 1, 451.286f, 357.214f, 1, 0, 121.429f, 14.286f);
	tools_is(&BRICK_PRO_TOOLS, 7, 3, 315.571f, 221.5f, 3, 0, 121.429f, 14.286f);
	tools_is(&BRICK_PRO_TOOLS, 14, 5, 179.857f, 221.5f, 3, 0, 121.429f, 14.286f);
	tools_is(&BRICK_PRO_TOOLS, 30, 7, 44.143f, 137.857f, 5, 148.786f, 121.429f, 14.286f);
	// Smart Pro S: 10 across, 4 rows (tile 109.286 px, gap 12.857 px)
	tools_is(&SPS_TOOLS, 4, 2, 524.286f, 274.821f, 2, 0, 109.286f, 12.857f);
	tools_is(&SPS_TOOLS, 7, 3, 463.214f, 213.75f, 3, 0, 109.286f, 12.857f);
	tools_is(&SPS_TOOLS, 14, 4, 402.143f, 152.679f, 4, 0, 109.286f, 12.857f);
	tools_is(&SPS_TOOLS, 30, 8, 157.857f, 152.679f, 4, 0, 109.286f, 12.857f);

	// none: empty grid keeps the Brick tools column count, zero rows, Home's top
	GameGrid_computeTools(&BRICK_TOOLS, 0, &g);
	assert(g.n == 0 && g.rows == 0 && g.across == 5 && near(g.b.top, 165.429f) && g.scroll_end == 0);
	// the D-pad and the scroll are the game grid's on these tiles
	GameGrid_computeTools(&BRICK_TOOLS, 7, &g);
	step_is(&g, 3, HOME_DIR_RIGHT, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_TAB_NEXT, 3);
	step_is(&g, 3, HOME_DIR_DOWN, GRIDSTEP_SIDE_TAB, true, GRIDSTEP_MOVED, 6);
	assert(GameGrid_scrollFor(&g, 6) == 0);
	// Tools Grid with empty top row: tool name centres in the top bar (84 px), name_foot stays at 84 px, grid centres higher
	HomeGridFrame tf = BRICK_TOOLS;
	tf.top_row_empty = true;
	tf.bottom_row = 0;
	GameGrid_computeTools(&tf, 14, &g);
	assert(near(g.b.name_top, (84.0f - g.b.name_row) / 2.0f));
	assert(near(g.b.name_foot, 84.0f) && near(g.b.view_top, 84.0f));
	assert(g.across == 5 && g.rows == 3 && near(g.scroll_end, 0));
	assert(g.b.top > 84.0f + HOMEGRID_NAME_GAP_DP * tf.px_per_dp);
}

static void name_shown(void) {
	assert(!GameGrid_nameShown(false, false, false, false, false, false));
	assert(GameGrid_nameShown(true, false, false, false, false, false));
	assert(!GameGrid_nameShown(false, false, false, true, false, false)); // the console: the Games tab's only
	assert(GameGrid_nameShown(false, false, true, false, false, false));
	assert(GameGrid_nameShown(false, true, false, true, false, false));
	assert(GameGrid_nameShown(false, false, false, false, true, false));
	assert(GameGrid_nameShown(false, false, false, false, false, true));
}

static void name(void) {
	GameGridName out;
	GameGridNameIn all = {"Tetris", "3 / 15", "Game Boy", "Today - 1h 5m"};
	GameGrid_name(&all, &out);
	assert(!strcmp(out.head, "Tetris") && !strcmp(out.tail, " \xc2\xb7 3 / 15"));
	assert(!strcmp(out.lead, "Game Boy \xc2\xb7 ") && !strcmp(out.facts, "Today - 1h 5m"));

	GameGridNameIn place = {"", "3 / 15", "", ""};
	GameGrid_name(&place, &out);
	assert(!strcmp(out.head, "") && !strcmp(out.tail, "3 / 15") && !strcmp(out.lead, ""));

	GameGridNameIn console = {"Tetris", "", "Game Boy", ""};
	GameGrid_name(&console, &out);
	assert(!strcmp(out.tail, "") && !strcmp(out.lead, "Game Boy"));

	// a long name is cut on a whole character: 254 bytes then a two-byte e-acute leaves it out
	char longname[300];
	memset(longname, 'a', 254);
	strcpy(longname + 254, "\xc3\xa9tail");
	GameGridNameIn cut = {longname, "", "", ""};
	GameGrid_name(&cut, &out);
	assert(strlen(out.head) == 254 && out.head[253] == 'a');
	// the separator is cut on a whole character too: a console filling lead keeps its space, not half the dot
	char longconsole[200];
	memset(longconsole, 'c', 157);
	longconsole[157] = '\0';
	GameGridNameIn sep = {"", "", longconsole, "1h"};
	GameGrid_name(&sep, &out);
	assert(strlen(out.lead) == 158 && !strcmp(out.lead + 157, " "));
	// a console cut short of a whole character ends lead: the separator's space never follows the cut
	memset(longconsole, 'c', 158);
	strcpy(longconsole + 158, "\xc3\xa9x");
	GameGridNameIn cutsep = {"", "", longconsole, "1h"};
	GameGrid_name(&cutsep, &out);
	assert(strlen(out.lead) == 158 && out.lead[157] == 'c');

	GameGridNameIn none = {NULL, NULL, NULL, NULL};
	GameGrid_name(&none, &out);
	assert(!out.head[0] && !out.tail[0] && !out.lead[0] && !out.facts[0]);
}

int main(void) {
	units();
	cells();
	scroll();
	rows();
	bands();
	step();
	step_rows_stop();
	huge();
	tools_columns();
	tools_rows_fit();
	tools();
	name_shown();
	name();
	printf("test_game_grid: ok\n");
	return 0;
}
