// The game lists' Grid on Home's Grid frame (nextui/game_grid.h): the cells per device, the scroll, the rows a frame
// draws, the D-pad and the name line's parts.
#include "../../nextui/game_grid.h"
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

static void step_is(const GameGrid* g, int from, HomeDir dir, GameGridEnds ends, bool fresh, GameGridMove want,
					int to) {
	int i = from;
	GameGridMove m = GameGrid_step(g, &i, dir, ends, fresh);
	if (m != want || i != to) {
		printf("step from %d dir %d ends %d fresh %d: move %d index %d\n", from, dir, ends, fresh, m, i);
		assert(0);
	}
}

static void step(void) {
	GameGrid g;
	GameGrid_compute(&BRICK, 15, &g);
	// the end of the first row
	step_is(&g, 2, HOME_DIR_RIGHT, GAMEGRID_ENDS_STOP, true, GAMEGRID_STAY, 2);
	step_is(&g, 2, HOME_DIR_RIGHT, GAMEGRID_ENDS_WRAP, true, GAMEGRID_MOVED, 0);
	step_is(&g, 2, HOME_DIR_RIGHT, GAMEGRID_ENDS_WRAP, false, GAMEGRID_STAY, 2);
	step_is(&g, 2, HOME_DIR_RIGHT, GAMEGRID_ENDS_TAB, true, GAMEGRID_TAB_NEXT, 2);
	step_is(&g, 2, HOME_DIR_RIGHT, GAMEGRID_ENDS_TAB, false, GAMEGRID_STAY, 2);
	// the list's first tile
	step_is(&g, 0, HOME_DIR_LEFT, GAMEGRID_ENDS_WRAP, true, GAMEGRID_MOVED, 14);
	step_is(&g, 0, HOME_DIR_LEFT, GAMEGRID_ENDS_TAB, true, GAMEGRID_TAB_PREV, 0);
	step_is(&g, 0, HOME_DIR_LEFT, GAMEGRID_ENDS_STOP, true, GAMEGRID_STAY, 0);
	// within a row
	step_is(&g, 13, HOME_DIR_RIGHT, GAMEGRID_ENDS_STOP, false, GAMEGRID_MOVED, 14);
	step_is(&g, 14, HOME_DIR_RIGHT, GAMEGRID_ENDS_STOP, true, GAMEGRID_STAY, 14);
	step_is(&g, 4, HOME_DIR_LEFT, GAMEGRID_ENDS_STOP, false, GAMEGRID_MOVED, 3);
	// up and down a column, wrapping on a fresh press only
	step_is(&g, 4, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, false, GAMEGRID_MOVED, 7);
	step_is(&g, 4, HOME_DIR_UP, GAMEGRID_ENDS_STOP, false, GAMEGRID_MOVED, 1);
	step_is(&g, 1, HOME_DIR_UP, GAMEGRID_ENDS_STOP, true, GAMEGRID_MOVED, 13);
	step_is(&g, 1, HOME_DIR_UP, GAMEGRID_ENDS_STOP, false, GAMEGRID_STAY, 1);
	step_is(&g, 13, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, true, GAMEGRID_MOVED, 1);
	step_is(&g, 13, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, false, GAMEGRID_STAY, 13);

	// a short last row: the last tile when the column's spot is empty
	GameGrid_compute(&BRICK, 14, &g);
	step_is(&g, 2, HOME_DIR_UP, GAMEGRID_ENDS_STOP, true, GAMEGRID_MOVED, 13);
	step_is(&g, 11, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, true, GAMEGRID_MOVED, 13);

	// one row: up and down stay
	GameGrid_compute(&BRICK, 2, &g);
	step_is(&g, 0, HOME_DIR_UP, GAMEGRID_ENDS_STOP, true, GAMEGRID_STAY, 0);
	step_is(&g, 1, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, true, GAMEGRID_STAY, 1);

	GameGrid_compute(&BRICK, 0, &g);
	step_is(&g, 0, HOME_DIR_RIGHT, GAMEGRID_ENDS_WRAP, true, GAMEGRID_STAY, 0);
	step_is(&g, 0, HOME_DIR_DOWN, GAMEGRID_ENDS_WRAP, true, GAMEGRID_STAY, 0);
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
	step_is(&g, last, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, true, GAMEGRID_MOVED, 0);
	step_is(&g, last, HOME_DIR_DOWN, GAMEGRID_ENDS_STOP, false, GAMEGRID_STAY, last);
	step_is(&g, 2, HOME_DIR_UP, GAMEGRID_ENDS_STOP, true, GAMEGRID_MOVED, last); // the last row's empty spot
}

static void name_shown(void) {
	assert(!GameGrid_nameShown(false, false, false, false, false, false));
	assert(GameGrid_nameShown(true, false, false, false, false, false));
	assert(!GameGrid_nameShown(false, false, true, true, false, false)); // place and console: the Games tab's only
	assert(GameGrid_nameShown(false, true, true, false, false, false));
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
	huge();
	name_shown();
	name();
	printf("test_game_grid: ok\n");
	return 0;
}
