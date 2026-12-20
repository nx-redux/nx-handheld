// Host unit tests for autoart_model.c: layout-to-slot-mask mapping, neighbor ordering,
// and the per-session LRU tried-mask cache.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "autoart_model.h"
#include "carousel_place.h"
#include "config.h"

static void test_mask_minimal(void) {
	assert(AutoArt_maskForLayout(AUTOART_VIEW_MINIMAL, GAME_LIST_ART_SCREENSHOT, HOME_GRID_ART_SQUARE,
								 CAROUSEL_ART_SQUARE, true, true) == 0);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_MINIMAL, GAME_LIST_ART_MIX, HOME_GRID_ART_LANDSCAPE,
								 CAROUSEL_ART_PORTRAIT, false, false) == 0);
}

static void test_mask_list(void) {
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_NONE, 0, 0, false, false) == 0);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_NONE, 0, 0, false, true) == ARTMASK_INFO);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_SCREENSHOT, 0, 0, false, false) ==
		   ARTMASK_BACKGROUND);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_SCREENSHOT, 0, 0, false, true) ==
		   (ARTMASK_BACKGROUND | ARTMASK_INFO));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_BOXART2D, 0, 0, false, false) == ARTMASK_BOX2D);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_BOXART3D, 0, 0, false, false) == ARTMASK_BOX3D);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_WHEEL, 0, 0, false, false) == ARTMASK_WHEEL);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_LIST, GAME_LIST_ART_MIX, 0, 0, false, false) == ARTMASK_MIX);
}

static void test_mask_grid(void) {
	assert(AutoArt_maskForLayout(AUTOART_VIEW_GRID, 0, HOME_GRID_ART_SQUARE, 0, false, false) == ARTMASK_SQUARE);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_GRID, 0, HOME_GRID_ART_SQUARE, 0, false, true) ==
		   (ARTMASK_SQUARE | ARTMASK_INFO));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_GRID, 0, HOME_GRID_ART_LANDSCAPE, 0, false, false) == ARTMASK_LANDSCAPE);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_GRID, 0, HOME_GRID_ART_LANDSCAPE, 0, false, true) ==
		   (ARTMASK_LANDSCAPE | ARTMASK_INFO));
}

static void test_mask_carousel(void) {
	// Card styles without backdrop download only the card slot (+ info if enabled)
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_SQUARE, false, false) == ARTMASK_SQUARE);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_SQUARE, false, true) ==
		   (ARTMASK_SQUARE | ARTMASK_INFO));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_LANDSCAPE, false, false) ==
		   ARTMASK_LANDSCAPE);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_PORTRAIT, false, false) ==
		   ARTMASK_PORTRAIT);

	// Enabling backdrop adds ARTMASK_BACKGROUND
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_SQUARE, true, false) ==
		   (ARTMASK_SQUARE | ARTMASK_BACKGROUND));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_PORTRAIT, true, true) ==
		   (ARTMASK_PORTRAIT | ARTMASK_BACKGROUND | ARTMASK_INFO));

	// Cut-out styles respect car_backdrop too
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_BOX3D, false, false) == ARTMASK_BOX3D);
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_BOX3D, true, false) ==
		   (ARTMASK_BOX3D | ARTMASK_BACKGROUND));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_BOX2D, true, false) ==
		   (ARTMASK_BOX2D | ARTMASK_BACKGROUND));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_WHEEL, true, false) ==
		   (ARTMASK_WHEEL | ARTMASK_BACKGROUND));
	assert(AutoArt_maskForLayout(AUTOART_VIEW_CAROUSEL, 0, 0, CAROUSEL_ART_MIX, true, true) ==
		   (ARTMASK_MIX | ARTMASK_BACKGROUND | ARTMASK_INFO));
}

static void test_neighbor_order(void) {
	int out[8];

	// Middle of list, radius 2: selected, +1, -1, +2, -2
	int n = AutoArt_neighborOrder(5, 10, 2, out, 8);
	assert(n == 5);
	assert(out[0] == 5 && out[1] == 6 && out[2] == 4 && out[3] == 7 && out[4] == 3);

	// Middle of list, radius 1: selected, +1, -1
	n = AutoArt_neighborOrder(5, 10, 1, out, 8);
	assert(n == 3);
	assert(out[0] == 5 && out[1] == 6 && out[2] == 4);

	// Start edge
	n = AutoArt_neighborOrder(0, 10, 2, out, 8);
	assert(n == 3);
	assert(out[0] == 0 && out[1] == 1 && out[2] == 2);

	// End edge
	n = AutoArt_neighborOrder(9, 10, 2, out, 8);
	assert(n == 3);
	assert(out[0] == 9 && out[1] == 8 && out[2] == 7);

	// Single item
	n = AutoArt_neighborOrder(0, 1, 2, out, 8);
	assert(n == 1 && out[0] == 0);

	// Invalid / empty
	assert(AutoArt_neighborOrder(0, 0, 2, out, 8) == 0);
	assert(AutoArt_neighborOrder(-1, 5, 2, out, 8) == 0);
	assert(AutoArt_neighborOrder(5, 5, 2, out, 8) == 0);

	// max_out truncation
	n = AutoArt_neighborOrder(5, 10, 2, out, 3);
	assert(n == 3 && out[0] == 5 && out[1] == 6 && out[2] == 4);
}

static void test_tried_lru(void) {
	AutoArtTried t;
	AutoArtTried_clear(&t);

	assert(AutoArtTried_get(&t, "/Roms/GBA/A.gba") == 0);
	AutoArtTried_mark(&t, "/Roms/GBA/A.gba", ARTMASK_SQUARE);
	assert(AutoArtTried_get(&t, "/Roms/GBA/A.gba") == ARTMASK_SQUARE);

	// Marking additional bits merges with existing mask
	AutoArtTried_mark(&t, "/Roms/GBA/A.gba", ARTMASK_INFO);
	assert(AutoArtTried_get(&t, "/Roms/GBA/A.gba") == (ARTMASK_SQUARE | ARTMASK_INFO));

	// Fill past AUTOART_TRIED_MAX and verify LRU eviction of oldest entry
	AutoArtTried_clear(&t);
	char p[64];
	for (int i = 0; i < AUTOART_TRIED_MAX; i++) {
		snprintf(p, sizeof(p), "/Roms/GBA/game_%03d.gba", i);
		AutoArtTried_mark(&t, p, ARTMASK_SQUARE);
	}
	// Touch game_000 so game_001 becomes the oldest
	AutoArtTried_mark(&t, "/Roms/GBA/game_000.gba", ARTMASK_INFO);
	AutoArtTried_mark(&t, "/Roms/GBA/game_new.gba", ARTMASK_PORTRAIT);

	assert(AutoArtTried_get(&t, "/Roms/GBA/game_000.gba") == (ARTMASK_SQUARE | ARTMASK_INFO));
	assert(AutoArtTried_get(&t, "/Roms/GBA/game_001.gba") == 0);
	assert(AutoArtTried_get(&t, "/Roms/GBA/game_new.gba") == ARTMASK_PORTRAIT);
}

int main(void) {
	test_mask_minimal();
	test_mask_list();
	test_mask_grid();
	test_mask_carousel();
	test_neighbor_order();
	test_tried_lru();
	printf("test_autoart_model: all passed\n");
	return 0;
}
