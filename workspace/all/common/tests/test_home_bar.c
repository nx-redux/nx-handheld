// Home's pinned tools on the bottom row (nextui/home_bar.h): the squares' sizes scaled to the row, how many fit
// beside the hints, the "+N" place, the place nearest an x.
#include "../../nextui/home_bar.h"
#include <assert.h>
#include <stdio.h>

// The Brick: 1024 x 768, the row 84 px, 3 x 30 / 42 px per dp, the margin 43.
#define BRICK_PX_PER_DP (3.0f * 30 / 42)

static void brick_sizes(void) {
	HomeBar b;
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 3, &b);
	assert(b.sq == 61 && b.gap == 15 && b.ring_gap == 6 && b.ring == 4 && b.radius == 11);
	assert(b.room == 429);
	assert(b.y == 695);
	assert(b.n == 3 && b.more == 0);
	assert(b.x[0] == 43 && b.x[1] == 119 && b.x[2] == 195);
	// the selection ring stays inside the row
	assert(b.sq + 2 * (b.ring_gap + b.ring) <= 84);
}

// The Smart Pro S: 1280 x 720, the row 63 px, 2.25 x 30 / 42 px per dp, the margin 32; 15 places.
static void smart_pro_s(void) {
	const float px_per_dp = 2.25f * 30 / 42;
	HomeBar b;
	HomeBar_compute(1280, 720, 63, px_per_dp, 32, 3, &b);
	assert(b.sq == 46 && b.gap == 11 && b.ring_gap == 4 && b.ring == 3 && b.radius == 9);
	assert(b.room == 321 && b.y == 665);
	assert(b.n == 3 && b.more == 0);
	assert(b.x[0] == 32 && b.x[1] == 89 && b.x[2] == 146);
	assert(b.sq + 2 * (b.ring_gap + b.ring) <= 63);
	HomeBar_compute(1280, 720, 63, px_per_dp, 32, 16, &b);
	assert(b.n == 15 && b.more == 2);
}

// (1024 - 2 x 43 - 429 + 15) / (61 + 15) = 6 places
static void brick_fit(void) {
	HomeBar b;
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 6, &b);
	assert(b.n == 6 && b.more == 0);
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 9, &b);
	assert(b.n == 6 && b.more == 4);
	assert(HomeBar_tool(&b, 5) == -1);
	assert(HomeBar_tool(&b, 4) == 4);
	assert(HomeBar_tool(&b, 0) == 0);
}

// The place of a tool: its own, or the "+N" place (the last) for a tool behind it.
static void place_of(void) {
	HomeBar b;
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 9, &b);
	assert(b.n == 6 && b.more == 4);
	assert(HomeBar_placeOf(&b, 2) == 2);
	assert(HomeBar_placeOf(&b, 5) == 5); // behind "+N", the last place
	assert(HomeBar_placeOf(&b, 8) == 5);
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 0, &b);
	assert(HomeBar_placeOf(&b, 0) == -1);
}

static void none(void) {
	HomeBar b;
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 0, &b);
	assert(b.n == 0 && b.more == 0);
	assert(HomeBar_nearest(&b, 500) == -1);
}

// The places' centres are 73, 149 and 225.
static void nearest(void) {
	HomeBar b;
	HomeBar_compute(1024, 768, 84, BRICK_PX_PER_DP, 43, 3, &b);
	assert(HomeBar_nearest(&b, 0) == 0);
	assert(HomeBar_nearest(&b, 149) == 1);
	assert(HomeBar_nearest(&b, 1000) == 2);
	assert(HomeBar_nearest(&b, 111) == 0); // halfway between 0's and 1's: the left one
	assert(HomeBar_nearest(&b, 112) == 1);
}

// Too narrow for any place beside the hints: one, the "+N" for every tool.
static void narrow_one_place(void) {
	HomeBar b;
	HomeBar_compute(400, 768, 84, BRICK_PX_PER_DP, 43, 1, &b);
	assert(b.n == 1 && b.more == 0);
	HomeBar_compute(400, 768, 84, BRICK_PX_PER_DP, 43, 4, &b);
	assert(b.n == 1 && b.more == 4);
	assert(HomeBar_tool(&b, 0) == -1);
	// degenerate zero row height does not divide by zero
	HomeBar_compute(1024, 768, 0, BRICK_PX_PER_DP, 43, 2, &b);
	assert(b.n == 1 && b.more == 2);
}

int main(void) {
	brick_sizes();
	smart_pro_s();
	brick_fit();
	place_of();
	none();
	nearest();
	narrow_one_place();
	printf("test_home_bar: all passed\n");
	return 0;
}
