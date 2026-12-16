// Per-device layout profile: the layout choices that differ by device, picked from a fixed table per UIDevice and
// never from screen-size thresholds. The Brick takes the small-screen layouts, the Brick Pro and the Smart Pro family
// the regular ones. A new per-device choice is a field here, not a screen class. Header-only, pure (no SDL):
// host-tested by tests/test_layout_profile.c.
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
	// Home Grid's columns: the Brick's 4 give the small screen's look; 0 sizes them by the 56 dp unit rule.
	int home_grid_cols;
} UILayoutProfile;

static inline UILayoutProfile UILayout_profile(UIDevice d) {
	UILayoutProfile p = {
		.small_screen = false, .menu_rows_one_column = 11, .layout_panel_w_dp = 300, .home_grid_cols = 0};
	switch (d) {
	case UI_DEVICE_BRICK:
		p.small_screen = true;
		p.menu_rows_one_column = 9;
		p.home_grid_cols = 4;
		break;
	case UI_DEVICE_BRICKPRO:
		break;
	default: // the Smart Pro family
		break;
	}
	return p;
}

#endif
