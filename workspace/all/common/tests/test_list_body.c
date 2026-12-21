// ListBody (nextui/list_body.c): the framed List's body geometry per device, its px scroll, the window it writes back,
// the rows a scroll shows and whether rows lie past the body's end.
#include "../../nextui/list_body.h"
#include <assert.h>
#include <stdio.h>

// px per dp: FIXED_SCALE * 30 / 42 (NX_DP's factor)
#define BRICK_PPD (3.0f * 30 / 42)
#define BP_PPD (2.5f * 30 / 42)
#define SPS_PPD (2.25f * 30 / 42)

static ListBody brick(void) {
	ListBody b;
	ListBody_compute(768, BRICK_PPD, 84, 84, &b);
	return b;
}

static void compute(void) {
	ListBody b;
	ListBody_compute(768, BRICK_PPD, 84, 84, &b);
	assert(b.top == 84 && b.bottom == 684 && b.view == 600);
	assert(b.pitch == 77 && b.pill_h == 65 && b.rows == 7 && b.fade == 43);
	ListBody_compute(768, BRICK_PPD, 84, 0, &b); // no bottom row: the body ends 12 dp over the screen's bottom
	assert(b.top == 84 && b.bottom == 742 && b.view == 658 && b.rows == 8);
	ListBody_compute(768, BRICK_PPD, 0, 0, &b); // no top or bottom row: 12 dp from both edges
	assert(b.top == 26 && b.bottom == 742 && b.view == 716 && b.rows == 9);

	ListBody_compute(768, BP_PPD, 70, 70, &b);
	assert(b.top == 70 && b.bottom == 698 && b.view == 628);
	assert(b.pitch == 64 && b.pill_h == 54 && b.rows == 9 && b.fade == 36);
	ListBody_compute(768, BP_PPD, 70, 0, &b);
	assert(b.bottom == 747 && b.rows == 10);

	ListBody_compute(720, SPS_PPD, 63, 63, &b);
	assert(b.top == 63 && b.bottom == 657 && b.view == 594);
	assert(b.pitch == 58 && b.pill_h == 49 && b.rows == 10 && b.fade == 32);
	ListBody_compute(720, SPS_PPD, 63, 0, &b);
	assert(b.bottom == 701 && b.rows == 11);

	ListBody_compute(200, BRICK_PPD, 84, 84, &b); // a body shorter than a pitch still holds one row
	assert(b.rows == 1);
}

static void scroll(void) {
	// count 20, pitch 77, viewport 600, clear 43, margin 1: max scroll 940
	assert(ListBody_scroll(20, 77, 0, 600, 0, 1, 43) == 0);
	assert(ListBody_scroll(20, 77, 5, 600, 0, 1, 43) == 0);	 // row 6 (the margin) still shows
	assert(ListBody_scroll(20, 77, 6, 600, 0, 1, 43) == 16); // the least move that brings row 7 in
	assert(ListBody_scroll(20, 77, 7, 600, 16, 1, 43) == 93);
	assert(ListBody_scroll(20, 77, 6, 600, 93, 1, 43) == 93);	// up inside the view: unchanged
	assert(ListBody_scroll(20, 77, 1, 600, 93, 1, 43) == 0);	// row 0 (the margin) back in, flush on the top
	assert(ListBody_scroll(20, 77, 19, 600, 93, 1, 43) == 940); // the end clamp wins over clear
	assert(ListBody_scroll(20, 77, 18, 600, 940, 1, 43) == 940);
	assert(ListBody_scroll(20, 77, 12, 600, 940, 1, 43) == 847); // row 11 brought in from above
	assert(ListBody_scroll(5, 77, 4, 600, 0, 1, 43) == 0);		 // a list that fits never scrolls
	assert(ListBody_scroll(0, 77, 0, 600, 0, 1, 43) == 0);
	assert(ListBody_scroll(20, 77, 5, 100, 0, 1, 43) == 374); // too short for the margin: centred
	assert(ListBody_scroll(20, 77, 6, 600, 0, 0, 0) == 0);	  // no margin, no clear: row 6 already shows whole
}

// One follow, then its scroll and window; the selection always lies in the window it writes back.
static void follows(const ListBody* b, int count, int sel, int* s, int* start, int* end, int want_s, int want_start,
					int want_end) {
	ListBody_follow(b, count, sel, s, start, end);
	assert(*s == want_s && *start == want_start && *end == want_end);
	assert(count <= 0 || (*start <= sel && sel < *end));
}

// The window is the whole rows fully in view: start = ceil(scroll / pitch), rows long, ending at most on the last row.
static void follow(void) {
	ListBody b = brick();
	int s = 0, start = 0, end = 7;
	follows(&b, 20, 6, &s, &start, &end, 16, 1, 8);		// row 0 partly scrolled off: the window starts on row 1
	follows(&b, 20, 7, &s, &start, &end, 93, 2, 9);		// the window the scroll implies: the scroll is kept
	start = 13, end = 20;								// a step moved the window: the scroll restarts from it
	follows(&b, 20, 19, &s, &start, &end, 940, 13, 20); // the end: rows 13..19 fully in view
	follows(&b, 20, 12, &s, &start, &end, 847, 11, 18);
	start = 0, end = 7; // a wrap to the top
	follows(&b, 20, 0, &s, &start, &end, 0, 0, 7);
	start = 10, end = 17; // a jump put the selection on top: from 770 px, not from 0
	follows(&b, 20, 10, &s, &start, &end, 693, 9, 16);
	s = 0, start = 0, end = 5;
	follows(&b, 5, 4, &s, &start, &end, 0, 0, 5);
	s = 77, start = 3, end = 4;
	follows(&b, 0, 0, &s, &start, &end, 0, 0, 0);
	// a body shorter than a pitch: the centred row is never whole, the window is the selection's row
	ListBody tiny = {.top = 0, .bottom = 60, .view = 60, .pitch = 77, .pill_h = 65, .rows = 1, .fade = 43};
	s = 0, start = 0, end = 1;
	follows(&tiny, 20, 5, &s, &start, &end, 393, 5, 6);
}

static void shown(void) {
	ListBody b = brick();
	int first = -1, end = -1;
	ListBody_shown(&b, 20, 0, &first, &end);
	assert(first == 0 && end == 8); // row 7 partly shown
	ListBody_shown(&b, 20, 93, &first, &end);
	assert(first == 1 && end == 9);
	ListBody_shown(&b, 20, 940, &first, &end);
	assert(first == 12 && end == 20);
	ListBody_shown(&b, 5, 0, &first, &end);
	assert(first == 0 && end == 5);
	ListBody_shown(&b, 0, 0, &first, &end);
	assert(first == 0 && end == 0);
}

static void more_below(void) {
	ListBody b = brick();
	assert(!ListBody_moreBelow(&b, 20, 940));
	assert(ListBody_moreBelow(&b, 20, 939));
	assert(ListBody_moreBelow(&b, 8, 0));
	assert(!ListBody_moreBelow(&b, 7, 0));
}

int main(void) {
	compute();
	scroll();
	follow();
	shown();
	more_below();
	printf("test_list_body: ok\n");
	return 0;
}
