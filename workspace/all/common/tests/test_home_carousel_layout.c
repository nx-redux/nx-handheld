// Home's Carousel items and D-pad (nextui/home_carousel_layout.h).
#include "../../nextui/home_carousel_layout.h"
#include <assert.h>
#include <stdio.h>

static void assertRow(const HomeCarRow* r, HomeCarKind kind, int ref) {
	assert(r->kind == kind && r->ref == ref);
}

static void rows_full(void) {
	HomeCarIn in = {true, true, true, 2, 3};
	HomeCarRow r[HOMECAR_MAX];
	int n = HomeCar_rows(&in, r, HOMECAR_MAX);
	assert(n == 9);
	assertRow(&r[0], HOMECAR_ALL, 0);
	assertRow(&r[1], HOMECAR_MOST, 0);
	assertRow(&r[2], HOMECAR_MONTH, 0);
	assertRow(&r[3], HOMECAR_CONTINUE, 0);
	assertRow(&r[4], HOMECAR_PIN, 0);
	assertRow(&r[5], HOMECAR_PIN, 1);
	for (int i = 0; i < 3; i++)
		assertRow(&r[6 + i], HOMECAR_SHELF, i);
	assert(HomeCar_initial(r, n) == 3);
}

static void rows_no_time(void) {
	HomeCarIn in = {true, true, false, 1, 0};
	HomeCarRow r[HOMECAR_MAX];
	int n = HomeCar_rows(&in, r, HOMECAR_MAX);
	assert(n == 4);
	assertRow(&r[0], HOMECAR_ALL, 0);
	assertRow(&r[1], HOMECAR_MONTH, 0);
	assertRow(&r[2], HOMECAR_CONTINUE, 0);
	assertRow(&r[3], HOMECAR_PIN, 0);
	assert(HomeCar_initial(r, n) == 2);
}

static void rows_fresh(void) {
	HomeCarIn in = {false, false, false, 0, 0};
	HomeCarRow r[HOMECAR_MAX];
	int n = HomeCar_rows(&in, r, HOMECAR_MAX);
	assert(n == 2);
	assertRow(&r[0], HOMECAR_ALL, 0);
	assertRow(&r[1], HOMECAR_PICK, 0);
	assert(HomeCar_initial(r, n) == 1);
}

// No Continue: no stat cards, whatever the stats say.
static void rows_stats_no_continue(void) {
	HomeCarIn in = {true, false, true, 0, 2};
	HomeCarRow r[HOMECAR_MAX];
	int n = HomeCar_rows(&in, r, HOMECAR_MAX);
	assert(n == 4);
	assertRow(&r[0], HOMECAR_ALL, 0);
	assertRow(&r[1], HOMECAR_PICK, 0);
	assertRow(&r[2], HOMECAR_SHELF, 0);
	assertRow(&r[3], HOMECAR_SHELF, 1);
}

static void rows_cap(void) {
	HomeCarIn in = {true, true, true, 16, 12};
	HomeCarRow r[HOMECAR_MAX];
	assert(HomeCar_rows(&in, r, HOMECAR_MAX) == HOMECAR_MAX);
	assert(HomeCar_rows(&in, r, 5) == 5);
	assertRow(&r[4], HOMECAR_PIN, 0);
	assert(HomeCar_initial(r, 0) == 0);
}

static void assertMove(HomeCarMove m, HomeCarAct act, int v) {
	assert(m.act == act);
	if (act == HOMECAR_TO)
		assert(m.index == v);
	if (act == HOMECAR_SWITCH_TAB)
		assert(m.dir == v);
}

static void step_across(void) {
	assertMove(HomeCar_step(2, 5, HOME_DIR_LEFT, 5, 8, 0, false), HOMECAR_TO, 1);
	assertMove(HomeCar_step(0, 5, HOME_DIR_LEFT, 5, 8, 0, false), HOMECAR_SWITCH_TAB, -1);
	assertMove(HomeCar_step(4, 5, HOME_DIR_RIGHT, 5, 8, 0, false), HOMECAR_SWITCH_TAB, 1);
	assertMove(HomeCar_step(3, 5, HOME_DIR_RIGHT, 5, 8, 0, false), HOMECAR_TO, 4);
	// into the tools: their middle square, the left of two
	assertMove(HomeCar_step(2, 5, HOME_DIR_UP, 5, 8, 0, false), HOMECAR_TO, 6);
	assertMove(HomeCar_step(2, 5, HOME_DIR_DOWN, 5, 8, 0, false), HOMECAR_TO, 6);
	assertMove(HomeCar_step(2, 5, HOME_DIR_UP, 5, 9, 0, false), HOMECAR_TO, 7);
	assertMove(HomeCar_step(2, 5, HOME_DIR_DOWN, 5, 4, 0, false), HOMECAR_STAY, 0);
	// on the tools
	assertMove(HomeCar_step(6, 5, HOME_DIR_LEFT, 5, 8, 2, false), HOMECAR_TO, 5);
	assertMove(HomeCar_step(5, 5, HOME_DIR_LEFT, 5, 8, 2, false), HOMECAR_SWITCH_TAB, -1);
	assertMove(HomeCar_step(8, 5, HOME_DIR_RIGHT, 5, 8, 2, false), HOMECAR_SWITCH_TAB, 1);
	assertMove(HomeCar_step(6, 5, HOME_DIR_RIGHT, 5, 8, 2, false), HOMECAR_TO, 7);
	assertMove(HomeCar_step(6, 5, HOME_DIR_UP, 5, 8, 2, false), HOMECAR_TO, 2);
	assertMove(HomeCar_step(6, 5, HOME_DIR_DOWN, 5, 8, 9, false), HOMECAR_TO, 4); // back kept in the row
}

static void step_vertical(void) {
	assertMove(HomeCar_step(0, 5, HOME_DIR_UP, 5, 8, 0, true), HOMECAR_STAY, 0);
	assertMove(HomeCar_step(2, 5, HOME_DIR_UP, 5, 8, 0, true), HOMECAR_TO, 1);
	assertMove(HomeCar_step(2, 5, HOME_DIR_DOWN, 5, 8, 0, true), HOMECAR_TO, 3);
	assertMove(HomeCar_step(4, 5, HOME_DIR_DOWN, 5, 8, 0, true), HOMECAR_TO, 5);
	assertMove(HomeCar_step(4, 5, HOME_DIR_DOWN, 5, 4, 0, true), HOMECAR_STAY, 0);
	assertMove(HomeCar_step(2, 5, HOME_DIR_LEFT, 5, 8, 0, true), HOMECAR_SWITCH_TAB, -1);
	assertMove(HomeCar_step(2, 5, HOME_DIR_RIGHT, 5, 8, 0, true), HOMECAR_SWITCH_TAB, 1);
	// on the tools
	assertMove(HomeCar_step(5, 5, HOME_DIR_UP, 5, 8, 3, true), HOMECAR_TO, 3);
	assertMove(HomeCar_step(5, 5, HOME_DIR_DOWN, 5, 8, 3, true), HOMECAR_STAY, 0);
	assertMove(HomeCar_step(6, 5, HOME_DIR_LEFT, 5, 8, 3, true), HOMECAR_TO, 5);
	assertMove(HomeCar_step(5, 5, HOME_DIR_LEFT, 5, 8, 3, true), HOMECAR_SWITCH_TAB, -1);
	assertMove(HomeCar_step(8, 5, HOME_DIR_RIGHT, 5, 8, 3, true), HOMECAR_SWITCH_TAB, 1);
}

int main(void) {
	rows_full();
	rows_no_time();
	rows_fresh();
	rows_stats_no_continue();
	rows_cap();
	step_across();
	step_vertical();
	puts("test_home_carousel_layout: all passed");
	return 0;
}
