#include "../../nextui/icon_flat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 100
#define H 100
#define STRIDE 104 // rows are longer than the icon
static uint32_t px[H * STRIDE], was[H * STRIDE];

static void clear(void) {
	for (int i = 0; i < H * STRIDE; i++)
		px[i] = 0;
	for (int y = 0; y < H; y++)
		for (int x = W; x < STRIDE; x++)
			px[y * STRIDE + x] = 0xDEADBEEF;
}

static void fill(int x, int y, int w, int h, uint32_t c) {
	for (int j = y; j < y + h; j++)
		for (int i = x; i < x + w; i++)
			px[j * STRIDE + i] = c;
}

static bool run(void) {
	memcpy(was, px, sizeof(px));
	bool ok = IconFlat_argb(px, W, H, STRIDE);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < STRIDE; x++) {
			uint32_t p = px[y * STRIDE + x];
			if (!ok || x >= W)
				assert(p == was[y * STRIDE + x]);
			else
				assert((p & 0xFFFFFF) == 0xFFFFFF); // white all over
		}
	return ok;
}

static int alphaAt(int x, int y) {
	return px[y * STRIDE + x] >> 24;
}

int main(void) {
	// one colour: the same shape, soft edges kept, white
	uint32_t colours[] = {0xFFFFFF, 0x000000, 0xE06020};
	for (int i = 0; i < 3; i++) {
		clear();
		fill(20, 20, 60, 40, 0xFF000000 | colours[i]);
		fill(20, 60, 60, 1, 0x80000000 | colours[i]);
		assert(run());
		assert(alphaAt(50, 40) == 255 && alphaAt(50, 60) == 0x80 && alphaAt(5, 5) == 0);
	}

	// a square tile, dark or light: its background and its thin rim go, the drawing stays
	uint32_t tiles[][2] = {{0xFF0A0E12, 0xFFF5F0EA}, {0xFFF5F0EA, 0xFF0A0E12}, {0xFFFF4080, 0xFFFFFFFF}};
	for (int i = 0; i < 3; i++) {
		clear();
		fill(5, 5, 90, 90, tiles[i][1]);
		fill(6, 6, 88, 88, tiles[i][0]);
		fill(30, 30, 40, 20, tiles[i][1]);
		assert(run());
		assert(alphaAt(50, 40) == 255 && alphaAt(50, 70) == 0);
		assert(alphaAt(5, 50) == 0 && alphaAt(50, 5) == 0);
	}

	// not a square: the body stays, its details are cut out
	clear();
	fill(5, 25, 90, 50, 0xFFE8D8B0);
	fill(20, 40, 15, 15, 0xFFD05010);
	assert(run());
	assert(alphaAt(60, 50) == 255 && alphaAt(27, 47) == 0 && alphaAt(50, 10) == 0);

	// the margins: what's left is measured, faint pixels aside
	int x, y, w, h;
	fill(0, 0, 3, 3, 0x10FFFFFF);
	assert(IconFlat_bounds(px, W, H, STRIDE, &x, &y, &w, &h) && x == 5 && y == 25 && w == 90 && h == 50);
	clear();
	assert(!IconFlat_bounds(px, W, H, STRIDE, &x, &y, &w, &h));

	// nothing to see: left alone
	clear();
	assert(!run());
	clear();
	fill(0, 0, 100, 100, 0xFF102030);
	fill(50, 0, 1, 100, 0xFFFFFFFF); // a hairline is all there is, and the tile isn't of one colour...
	fill(0, 50, 100, 1, 0xFFFFFFFF);
	fill(0, 0, 100, 1, 0xFFFFFFFF);
	fill(0, 99, 100, 1, 0xFFFFFFFF);
	assert(!run());

	assert(!IconFlat_argb(NULL, 10, 10, 10));
	assert(!IconFlat_argb(px, 0, 10, 10));
	assert(!IconFlat_argb(px, ICON_FLAT_MAX_SIDE + 1, 1, ICON_FLAT_MAX_SIDE + 1));
	printf("test_icon_flat: ok\n");
	return 0;
}
