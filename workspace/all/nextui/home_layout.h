#ifndef HOME_LAYOUT_H
#define HOME_LAYOUT_H

#include <stdbool.h>

#include "../common/nx_edge.h"

// What Home's layouts share: the tile and move types (home_grid.h's Grid, home_carousel_layout.h's row, the bottom
// row's tools), Home's units and margins, and a caption's baselines. Pure, host-tested by
// common/tests/test_home_layout.c.
//
// Home's units (the Carousel's, home.c px()): HOME_UNITS_PER_DP a dp on every screen, so the Brick is 1536 x 1152 of
// them and the Smart Pro S 2560 x 1440. The Grid places its tiles in screen px (home_grid.h) and keeps only the rect
// and tile types from here.

#define HOME_MAX_PINS 16

// Home's units per dp: 1.5 a px at the Brick's 3.0 (2.14 px a dp), 2 at the Smart Pro S's 2.25 (1.61): 45/14 on both
#define HOME_UNITS_PER_DP (45.0f / 14.0f)
// the content's left and right margin: the shared NX_EDGE_DP (16 dp) in whole units (51), the same px as 16 dp on every
// screen (Brick 34, Brick Pro 29, Smart Pro S 26)
#define HOME_EDGE ((float)(int)(NX_EDGE_DP * HOME_UNITS_PER_DP + 0.5f))
#define HOME_BOTTOM 34.0f // the Carousel's margin at either bar (Pick a game alone, from the hint bar)
#define HOME_RADIUS 24.0f // a tile's corners
#define HOME_RING 6.0f	  // the selected tile's ring, outside it (Layouts > Grid selection ring)
#define HOME_EDGE_W 2.0f  // a tile's edge, white 14%

typedef struct {
	float x, y, w, h;
} HomeRect; // page coordinates (y = 0 at the screen top, unscrolled)

typedef enum { HOME_TILE_CONTINUE,			   // Continue, or Pick a game
			   HOME_TILE_GAME,				   // a pinned game (ref: its index)
			   HOME_TILE_TOOL,				   // a pinned tool, on the bottom row (home_bar.h)
			   HOME_TILE_MONTH,				   // the This month card (home_grid.h)
			   HOME_TILE_MOST,				   // the Most played card (home_grid.h)
			   HOME_TILE_SHELF } HomeTileKind; // a shelf's game (home_grid.h; ref: the shelf item's index)
typedef struct {
	HomeTileKind kind;
	int ref;
	HomeRect r;
} HomeTile;

typedef enum { HOME_DIR_UP,
			   HOME_DIR_DOWN,
			   HOME_DIR_LEFT,
			   HOME_DIR_RIGHT } HomeDir;
typedef enum { HOME_MOVE_STAY,
			   HOME_MOVE_MOVED,
			   HOME_MOVE_EDGE_PREV, // past the left edge: the caller switches tab (a fresh press only)
			   HOME_MOVE_EDGE_NEXT } HomeMoveResult;

// A card caption's baselines above its bottom (px) when its info line is sub_px instead of sub_px0: the info line's
// offset and the gap up to the title both grow with it, so the lines keep their proportions.
void HomeLayout_captionBaselines(float sub_up, float title_up, float sub_px0, float sub_px, float* sub_out,
								 float* title_out);

#endif
