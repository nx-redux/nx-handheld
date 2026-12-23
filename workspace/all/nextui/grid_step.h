#ifndef GRID_STEP_H
#define GRID_STEP_H

#include <stdbool.h>

#include "home_layout.h" // HomeDir

// The D-pad on a grid of equal tiles placed row by row: a list's and the Tools tab's, the Consoles and Collections
// tabs'. (Home's own Grid mixes widths: HomeGrid_step.) Pure, host-tested (common/tests/test_game_grid.c).

// What a fresh press does past the grid's ends; a held key always stops there.
typedef struct {
	enum { GRIDSTEP_SIDE_STOP,
		   GRIDSTEP_SIDE_WRAP,	   // LEFT / RIGHT: on to the list's last / first tile
		   GRIDSTEP_SIDE_WRAP_ROW, // to the same row's other end
		   GRIDSTEP_SIDE_TAB } side;
	bool wrap_rows; // UP / DOWN off the first / last row: to the other end's row
} GridStepEnds;
typedef enum { GRIDSTEP_STAY,
			   GRIDSTEP_MOVED,
			   GRIDSTEP_TAB_PREV,
			   GRIDSTEP_TAB_NEXT } GridStepMove;
// n tiles, `across` a row. LEFT / RIGHT one tile within the row (RIGHT also stops at the last tile), UP / DOWN one row
// in the column, the last tile when that spot is empty. *index changes only on MOVED.
GridStepMove GridStep_move(int n, int across, int* index, HomeDir dir, GridStepEnds ends, bool fresh);

#endif // GRID_STEP_H
