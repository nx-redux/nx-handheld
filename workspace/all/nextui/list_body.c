// The launcher's List body on the frame, from the top row's foot to the bottom row's top at one pitch, and the px
// scroll that keeps a row past the selection in view. The whole-row window the rest of the launcher keeps
// (Directory.start/end) is derived from the scroll, so steps, pages, jumps and reloads keep moving that window as they
// always have. Pure, host-tested.

#include "list_body.h"

static int imin(int a, int b) {
	return a < b ? a : b;
}
static int imax(int a, int b) {
	return a > b ? a : b;
}
static int clampi(int v, int lo, int hi) {
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

void ListBody_compute(int screen_h, float px_per_dp, int top_row, int bottom_row, ListBody* out) {
	ListBody b;
	int empty_edge = (int)(LISTBODY_EMPTY_EDGE_DP * px_per_dp + 0.5f);
	b.top = top_row > 0 ? top_row : empty_edge;
	b.bottom = bottom_row > 0 ? screen_h - bottom_row : screen_h - empty_edge;
	b.view = b.bottom - b.top;
	b.pitch = (int)(LISTBODY_PITCH_DP * px_per_dp + 0.5f);
	b.pill_h = (int)(b.pitch * LISTBODY_PILL_SHARE + 0.5f);
	b.rows = b.pitch > 0 ? imax(1, b.view / b.pitch) : 1;
	b.fade = (int)(LISTBODY_FADE_DP * px_per_dp + 0.5f);
	*out = b;
}

int ListBody_scroll(int count, int pitch, int sel, int viewport, int current, int margin, int clear) {
	if (count <= 0)
		return 0;
	int max = imax(0, count * pitch - viewport);
	int last = imin(sel + imax(margin, 0), count - 1);
	int first = imax(sel - imax(margin, 0), 0);
	int lo = imax((last + 1) * pitch, (sel + 1) * pitch + clear) - viewport;
	int hi = imin(first * pitch, sel * pitch - clear);
	// lo > hi: the margin rows and the clear don't fit the viewport together, so the selection sits in its middle
	int s = lo <= hi ? clampi(current, lo, hi) : sel * pitch - (viewport - pitch) / 2;
	return clampi(s, 0, max);
}

void ListBody_follow(const ListBody* b, int count, int sel, int* scroll, int* start, int* end) {
	if (count <= 0 || b->pitch <= 0) {
		*scroll = *start = *end = 0;
		return;
	}
	// a window the scroll no longer implies was moved by something else, which the scroll then follows
	int current = *start == (*scroll + b->pitch - 1) / b->pitch ? *scroll : *start * b->pitch;
	*scroll = ListBody_scroll(count, b->pitch, sel, b->view, current, LISTBODY_MARGIN, b->fade);
	// the first row fully in view, so the selection (kept whole by the scroll) lies in the window and rows can be
	// indexed by sel - start; a body shorter than a pitch never shows the selection whole, so its row is the window
	int first = imin((*scroll + b->pitch - 1) / b->pitch, sel);
	*end = imin(count, first + b->rows);
	*start = imax(0, *end - b->rows);
}

void ListBody_shown(const ListBody* b, int count, int scroll, int* first, int* end) {
	if (count <= 0 || b->pitch <= 0) {
		*first = *end = 0;
		return;
	}
	*first = imin(scroll / b->pitch, count);
	*end = imin(count, (scroll + b->view + b->pitch - 1) / b->pitch);
}

bool ListBody_moreBelow(const ListBody* b, int count, int scroll) {
	return count * b->pitch - scroll > b->view;
}
