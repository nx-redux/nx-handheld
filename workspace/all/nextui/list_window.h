#ifndef LIST_WINDOW_H
#define LIST_WINDOW_H

#include <stdbool.h>

// The List's visible window [start, end) over `total` entries with `rows` rows on screen, and the selection that
// moves inside it. SDL-free so it can be host-tested (common/tests/test_list_window.c).
// `rows` is clamped to >= 1 inside (the callers always pass >= 1, so this changes nothing for them).
//
// A "valid" window is 0 <= start, end = start + min(total, rows) <= total -- what every builder below produces.

// 0 .. min(total, rows). launcher pathToStack / openDirectory stale-restore fallback.
void ListWindow_fromTop(int total, int rows, int* start, int* end);
// The window starts on sel, clamped to the list's end and to 0.
void ListWindow_selectAtTop(int total, int rows, int sel, int* start, int* end);
// Minimal scroll so sel shows: below the window it ends on sel, above it starts on sel, inside nothing moves.
// gamelist doRenameCollection (the caller keeps its `row >= 0 && row != selected` guard).
void ListWindow_reveal(int total, int rows, int sel, int* start, int* end);
// A rebuilt list: keep clamped into [0, total - 1] (0 when empty), window from the top, or ending on the selection
// when it would be below. Returns the clamped selection. Ignores the incoming window.
int ListWindow_reload(int total, int rows, int keep, int* start, int* end);
// One row up (delta < 0) or down (delta > 0), wrapping past an end only when may_wrap (a fresh press; a held key
// stops at the edge). Returns false when it stopped at the edge (or delta == 0 / total <= 0: no-op; the caller only
// steps a non-empty list), true when it stepped (sel may be unchanged: a one-row list wraps onto itself).
// gamelist GameList_handleInput UP/DOWN.
bool ListWindow_step(int total, int rows, int delta, bool may_wrap, int* sel, int* start, int* end);
// One page up (dir < 0) or down (dir > 0), stopping at the ends (no wrap). total <= 0 or dir == 0: no-op (the
// caller only pages a non-empty list). gamelist GameList_handleInput LEFT/RIGHT.
void ListWindow_page(int total, int rows, int dir, int* sel, int* start, int* end);
// The List's scroll fade (nx-mobile's NxList edgeMargin): the window [start, end) slid the least so `margin` rows stay
// in view past sel on both sides wherever the list goes on that way, so the selection never rests on a row fading out
// at an edge. The window keeps its size; one under 3 rows is left as it is (no room for a margin both ways, as
// nx-mobile's). Applied to the shown List at its render (gamelist.c), whatever set the window (a step, a page, a jump,
// a reload), so every builder above stays as it was.
void ListWindow_keepMargin(int total, int margin, int sel, int* start, int* end);

#endif
