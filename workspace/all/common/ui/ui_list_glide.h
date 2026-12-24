#ifndef UI_LIST_GLIDE_H
#define UI_LIST_GLIDE_H

#include <stdbool.h>
#include <stdint.h>
#include "sdl.h"

// ---- Pill Animation (non-threaded, for main-loop driven apps) ----

typedef struct {
	int current_y;
	int target_y;
	int start_y;
	// Width glides alongside y: a snap to the new row's width while y is still
	// travelling reads as a jump, not a glide (short -> long titles especially).
	int current_w;
	int target_w;
	int start_w;
	uint32_t start_time; // SDL_GetTicks() when the current glide began
	bool active;
} PillAnimState;

void UI_pillAnimSetTarget(PillAnimState* state, int target_y, int target_w, bool animate);
int UI_pillAnimTick(PillAnimState* state);
bool UI_pillAnimIsActive(PillAnimState* state);

// ---- List Selection Glide ----
// Core wiring for the animated selection pill (PILL_ANIM_MS smoothstep,
// width morphs with y). Render-only: the caller keeps owning selection and
// input. List surfaces use the ListView widget (ui_listview.h), which
// drives this core. Per frame, BEFORE the row loop: call UI_listGlideDrawAtY with
// the selected row's target y and the band, then render every row with
// selected=false and tint its text with UI_listGlideRowSelected(&frame,
// row_y, item_h). Dirty-flag main loops must keep redrawing while
// UI_listGlideActive(&glide).

typedef struct {
	PillAnimState anim;	 // y + width glide state
	const void* list_id; // content identity last drawn (NULL = never)
	int prev_target_y;	 // last settled target (retarget detection)
} ListGlide;			 // zero-init = valid initial state

typedef struct {
	int pill_y;		// interpolated pill top for this frame
	bool animating; // true while mid-glide
} ListGlideFrame;

// Core (irregular row geometry, e.g. lists with header rows): glide toward
// target_y, clipped to the band [band_y, band_y+band_h). Snaps when
// list_id changes or allow_anim is false. pill_w <= 0 skips the draw.
ListGlideFrame UI_listGlideDrawAtY(ListGlide* g, SDL_Surface* screen,
								   const void* list_id, int target_y,
								   int band_y, int band_h,
								   int item_h, int pill_w, bool allow_anim);
// True when the pill covers the majority of the row at row_y — draw that
// row's text in the selected colour exactly then.
bool UI_listGlideRowSelected(const ListGlideFrame* f, int row_y, int item_h);
// For dirty-flag main loops: keep redrawing while true.
bool UI_listGlideActive(ListGlide* g);

#endif // UI_LIST_GLIDE_H
