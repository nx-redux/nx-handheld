// Per-device layout profile: the layout choices that differ by device, picked from a fixed table per UIDevice and
// never from screen-size thresholds. The Brick takes the small-screen layouts (Home Grid's two-line name line, the
// full-width Layout panel, fewer options rows in one column), the Brick Pro and the Smart Pro family the regular ones.
// A new per-device choice is a field here, not a screen class.
// Header-only, pure (no SDL): host-tested by tests/test_layout_profile.c.
#ifndef UI_LAYOUT_PROFILE_H
#define UI_LAYOUT_PROFILE_H

#include <stdbool.h>
#include "ui_scale.h"

typedef struct {
	// The small-screen layouts (the Brick only).
	bool small_screen;
	// Rows the options menu shows in one column before it splits into two; group label rows count as rows.
	int menu_rows_one_column;
	// The Layout panel's width in dp (the caller keeps it within the screen less the margins); unused on a small screen,
	// where the panel is the screen width less the margins.
	int layout_panel_w_dp;
	// The Minimal's name size in dp: 38 on the Brick Pro and the Smart Pro family; 30 on the Brick, whose band is shorter
	// than 8 pitches of the regular size, so a short band still shows enough names.
	float minimal_name_dp;
	// The Carousel's selected card at the left inset (the Brick only, as its other small-screen layouts): a centred card
	// with its caption under it would leave the Brick's short box a card too small to read.
	bool carousel_left_anchored;
} UILayoutProfile;

static inline UILayoutProfile UILayout_profile(UIDevice d) {
	UILayoutProfile p = {
		.small_screen = false, .menu_rows_one_column = 11, .layout_panel_w_dp = 300, .minimal_name_dp = 38};
	switch (d) {
	case UI_DEVICE_BRICK:
		p.small_screen = true;
		p.menu_rows_one_column = 9;
		p.minimal_name_dp = 30;
		p.carousel_left_anchored = true;
		break;
	case UI_DEVICE_BRICKPRO:
		break;
	default: // the Smart Pro family
		break;
	}
	return p;
}

#endif
