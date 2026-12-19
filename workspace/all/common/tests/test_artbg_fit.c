// The List's fitted-picture box (nextui/artbg_fit.h): a share of the screen's width by 70% of its height, its right
// edge the margin in from the screen's, vertically centred.
#include "../../nextui/artbg_fit.h"
#include <assert.h>
#include <stdio.h>

static void box_is(ArtBgFitBox b, int x, int y, int w, int h) {
	assert(b.x == x && b.y == y && b.w == w && b.h == h);
}

int main(void) {
	// Brick 1024x768, the small screen's share, the 20 dp margin (43 px)
	box_is(ArtBg_fitBox(1024, 768, 43, ARTBG_FIT_BOX_W_SHARE_SMALL), 694, 115, 287, 538);
	// Smart Pro S 1280x720, the wider share, 32 px
	box_is(ArtBg_fitBox(1280, 720, 32, ARTBG_FIT_BOX_W_SHARE), 762, 108, 486, 504);
	// Brick Pro 1024x768, not a small screen: the wider share, its 36 px margin
	box_is(ArtBg_fitBox(1024, 768, 36, ARTBG_FIT_BOX_W_SHARE), 599, 115, 389, 538);
	// a box wider than the room left of the margin is held to it; a negative margin reads as none
	box_is(ArtBg_fitBox(100, 100, 90, 0.5f), 0, 15, 10, 70);
	box_is(ArtBg_fitBox(100, 100, -5, 0.5f), 50, 15, 50, 70);
	printf("test_artbg_fit: ok\n");
	return 0;
}
