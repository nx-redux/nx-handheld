#ifndef LIST_BODY_H
#define LIST_BODY_H

#include <stdbool.h>

#include "../common/nx_edge.h"

// The launcher's List body on the frame: rows at one pitch from the top row's foot to the bottom row's top, scrolled
// in px. SDL-free, host-tested (common/tests/test_list_body.c).

#define LISTBODY_PITCH_DP 36.0f
#define LISTBODY_PILL_SHARE 0.84f // the pill; 8% of the pitch clear above and below
#define LISTBODY_FADE_DP 20.0f
#define LISTBODY_EMPTY_EDGE_DP NX_EMPTY_ROW_EDGE_DP // the body's end over a dropped bottom row
#define LISTBODY_MARGIN 1							// rows kept in view past the selection

typedef struct {
	int top, bottom, view; // the top row's foot .. the bottom row's top; view = bottom - top
	int pitch, pill_h;	   // whole px: (int)(36 dp + 0.5), (int)(pitch * 0.84 + 0.5)
	int rows;			   // whole rows in view: max(1, view / pitch)
	int fade;			   // (int)(20 dp + 0.5)
} ListBody;

// top_row: the top row's height (0: dropped; the body then starts 12 dp under screen top).
// bottom_row: the bottom row's height (0: dropped; the body then ends 12 dp over screen_h).
void ListBody_compute(int screen_h, float px_per_dp, int top_row, int bottom_row, ListBody* out);
// The scroll (px) that keeps `margin` rows past `sel` in view and `clear` px past it either way, from `current`:
// unchanged while they show, else the least move that brings them in; centred when the viewport is too short; clamped
// to [0, max(0, count * pitch - viewport)]. count <= 0: 0.
int ListBody_scroll(int count, int pitch, int sel, int viewport, int current, int margin, int clear);
// The List's scroll at render: from *scroll while *start is still the window it implies (*start == ceil(*scroll /
// pitch)), else from *start * pitch (a step, page, jump or reload moved the window); ListBody_scroll with
// LISTBODY_MARGIN and clear b->fade. The window written back is the whole rows fully in view: *end = min(count,
// min(ceil(scroll / pitch), sel) + b->rows), *start = max(0, *end - b->rows), so start <= sel < end. count <= 0: all 0.
void ListBody_follow(const ListBody* b, int count, int sel, int* scroll, int* start, int* end);
// The rows a scroll shows, partly shown included: [*first, *end).
void ListBody_shown(const ListBody* b, int count, int scroll, int* first, int* end);
// Rows lie past the body's end: count * pitch - scroll > view. (Past its top: scroll > 0.)
bool ListBody_moreBelow(const ListBody* b, int count, int scroll);

#endif
