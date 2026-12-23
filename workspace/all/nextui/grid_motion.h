#ifndef GRID_MOTION_H
#define GRID_MOTION_H

// A Grid page's motion: the scroll easing to the selection's row and the selection's looks crossfading. Home's Grid, a
// list's (home_gridview.c) and the Consoles and Collections tabs' (gridview.c) each keep one, in their own unit.

#include "view_common.h"

#define GRIDMOTION_LOOK_MS 120 // the looks' crossfade

typedef struct {
	Uint32 scroll_ms; // the scroll's length, on UI_easeStandard
	float from, to;	  // the scroll, in the page's unit
	Tween scroll;
	Tween look; // GRIDMOTION_LOOK_MS
	// the tween began while its last one ran (a held D-pad's repeats)
	bool scroll_again, look_again;
} GridMotion;

float GridMotion_scroll(const GridMotion* m); // where the scroll is now
float GridMotion_look(const GridMotion* m);	  // the crossfade's progress, 1 once settled
// The scroll eases from where it is to target (no tween when it is there already, or with animations off)
void GridMotion_scrollTo(GridMotion* m, float target);
void GridMotion_startLook(GridMotion* m);
void GridMotion_focus(GridMotion* m, float target); // both: the selection moved, its row at target
void GridMotion_snap(GridMotion* m, float target);	// settled at target, both tweens off
// The frame's tick: true while either tween runs and on the settled frame as it clears
bool GridMotion_tick(GridMotion* m);

#endif // GRID_MOTION_H
