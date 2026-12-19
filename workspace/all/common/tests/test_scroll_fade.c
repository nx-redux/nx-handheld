// UI_scrollFadeKeep (common/ui/ui_scroll_fade.h): the List's and Minimal's edge fades.
#include "../ui/ui_scroll_fade.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
	// no band, or from the band's inner end in: the row as it is
	assert(UI_scrollFadeKeep(0, 0, UI_FADE_EASE_IN) == 255 && UI_scrollFadeKeep(5, -3, UI_FADE_LINEAR) == 255);
	assert(UI_scrollFadeKeep(45, 45, UI_FADE_EASE_IN) == 255 && UI_scrollFadeKeep(400, 45, UI_FADE_LINEAR) == 255);
	// past the outer edge: nothing
	assert(UI_scrollFadeKeep(-1, 45, UI_FADE_EASE_IN) == 0);
	// rising from the edge, never past 255, strong never above linear
	for (int h = 1; h <= 128; h++) {
		int last_s = -1, last_l = -1;
		for (int d = 0; d < h; d++) {
			int ks = UI_scrollFadeKeep(d, h, UI_FADE_EASE_IN), kl = UI_scrollFadeKeep(d, h, UI_FADE_LINEAR);
			assert(ks >= last_s && kl >= last_l && ks <= kl && kl <= 255 && ks >= 0);
			last_s = ks, last_l = kl;
		}
	}
	// sampled at the row centres: the first of 10 rows keeps 5% (linear) or 0.25% (strong, rounds to 1); half way
	// (row 4.5 of 10 rows, centre 0.5) a half and a quarter
	assert(UI_scrollFadeKeep(0, 10, UI_FADE_LINEAR) == 13 && UI_scrollFadeKeep(0, 10, UI_FADE_EASE_IN) == 1);
	assert(UI_scrollFadeKeep(1, 4, UI_FADE_LINEAR) == 96 && UI_scrollFadeKeep(1, 4, UI_FADE_EASE_IN) == 36); // t = 0.375
	assert(UI_scrollFadeKeep(3, 4, UI_FADE_EASE_IN) == 195);												 // t = 0.875
	// smoothstep: a half at the band's middle, flat at both ends (under linear near the edge, over it near the inside)
	assert(UI_scrollFadeKeep(4, 9, UI_FADE_SMOOTH) == 128);
	assert(UI_scrollFadeKeep(4, 10, UI_FADE_SMOOTH) == 108 && UI_scrollFadeKeep(5, 10, UI_FADE_SMOOTH) == 147);
	assert(UI_scrollFadeKeep(0, 10, UI_FADE_SMOOTH) == 2 && UI_scrollFadeKeep(9, 10, UI_FADE_SMOOTH) == 253);
	assert(UI_scrollFadeKeep(0, 10, UI_FADE_SMOOTH) < UI_scrollFadeKeep(0, 10, UI_FADE_LINEAR));
	assert(UI_scrollFadeKeep(9, 10, UI_FADE_SMOOTH) > UI_scrollFadeKeep(9, 10, UI_FADE_LINEAR));
	assert(UI_scrollFadeKeep(-1, 10, UI_FADE_SMOOTH) == 0 && UI_scrollFadeKeep(10, 10, UI_FADE_SMOOTH) == 255);
	for (int d = 0, last = -1; d < 43; d++) {
		int k = UI_scrollFadeKeep(d, 43, UI_FADE_SMOOTH);
		assert(k >= last && k <= 255);
		last = k;
	}
	printf("test_scroll_fade: ok\n");
	return 0;
}
