// Host test for pad_tap.h: PAD_tappedBtn's tap filter. A SELECT that took part in a combo (SELECT + LEFT / RIGHT steps
// the page's layout in nextui) is not a tap, so it does not also open the Game Switcher.
#include <assert.h>
#include <stdio.h>

#include "../pad_tap.h"

int main(void) {
	// a quick release without a combo: a tap
	assert(PadTap_isTap(1000, 1100, false, 250));
	assert(PadTap_isTap(1000, 1249, false, 250));
	// a combo used during the hold: never a tap, however quick
	assert(!PadTap_isTap(1000, 1100, true, 250));
	assert(!PadTap_isTap(1000, 1000, true, 250));
	// held for max_ms or longer: a hold, not a tap
	assert(!PadTap_isTap(1000, 1250, false, 250));
	assert(!PadTap_isTap(1000, 5000, false, 250));
	// SDL_GetTicks wrapping between press and release still measures the hold
	assert(PadTap_isTap(0xFFFFFFF0u, 0x00000010u, false, 250));
	assert(!PadTap_isTap(0xFFFFFF00u, 0x00000100u, false, 250));
	printf("test_select_combo: all passed\n");
	return 0;
}
