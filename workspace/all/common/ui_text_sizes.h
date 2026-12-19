// Per-device text and layout sizes (current decisions: .dev/TEXT_SIZES.md). Each entry gives values for the Brick
// (3.2" 1024x768), Brick Pro (3.95" 1024x768) and Smart Pro family (4.96" 1280x720). Header-only and SDL-free:
// host-tested by tests/test_ui_scale.c.
#ifndef UI_TEXT_SIZES_H
#define UI_TEXT_SIZES_H

#include "ui_scale.h"

typedef struct {
	float brick, brickpro, smartpro;
} TextPx;

static inline float TextPx_for(TextPx t, UIDevice d) {
	return d == UI_DEVICE_BRICK ? t.brick : d == UI_DEVICE_BRICKPRO ? t.brickpro
																	: t.smartpro;
}

// Home / Grid name line: the name, and the reason under it on the Brick: 16 and 12 sp through NX_SP at each UI scale,
// on rows of 20 and 16 sp (home_grid.h HOMEGRID_NAME_ROW_SP)
#define TEXT_HOME_NAME ((TextPx){41, 34, 31})
#define TEXT_HOME_REASON ((TextPx){31, 26, 23})
// Main menu and app List rows: text size (font.large) and pitch (SCALE1(PILL_SIZE)); lists fit as many rows as the
// pitch allows (shrinking by up to 5%), with the selection pill matching row height when shorter than PILL_SIZE.
#define TEXT_MENU_LIST ((TextPx){48, 40, 36})
#define MENU_LIST_PITCH ((TextPx){90, 75, 68})
// The frame's List rows' names, 20.15 sp through NX_SP at each UI scale
#define TEXT_LIST_NAME ((TextPx){52, 43, 39})
// The List's reason tag, 14.5 sp (the name's 0.8 x 0.9) through NX_SP
#define TEXT_LIST_TAG ((TextPx){37, 31, 28})
// App main lists (Settings categories, tool menus): row cap at TEXT_MENU_LIST; 0 fits as many SCALE1(PILL_SIZE) rows
// as the body holds.
#define MENU_LIST_ROWS ((TextPx){0, 0, 0})
// Game Switcher List info line (play time and achievements, shown in the hint bar's row while button hints are hidden).
#define TEXT_LIST_INFO ((TextPx){33, 28, 26})
// Consoles and Collections Grid columns across (0: as many as the tile shape fits, shrunk by GRID_ROOT_SHRINK): on
// 4:3 panels both take two across at one size with the selected column centred while sliding (GridLayout_computeFit).
#define GRID_MENU_TABS_COLS ((TextPx){2, 2, 0})
// Music Player Now Playing lyrics max width as a fraction of screen width; 0 keeps single-line truncated lyrics (Brick
// has no vertical room below), otherwise lines wrap down to the spectrum.
#define MUSIC_LYRICS_WRAP_W ((TextPx){0, 0.8f, 0.8f})

#endif
