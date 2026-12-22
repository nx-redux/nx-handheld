// ListWindow (nextui/list_window.c): every op over every small list and window, then the named cases.
#include "../../nextui/list_window.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
	int selected, start, end;
} Dir;

static long checks = 0;

static int imin(int a, int b) {
	return a < b ? a : b;
}
static bool validFor(Dir d, int total, int rows) {
	checks++;
	return d.start >= 0 && d.end == d.start + imin(total, rows) && d.end <= total;
}
static bool shows(Dir d, int total, int rows) {
	return validFor(d, total, rows) && (total == 0 || (d.selected >= d.start && d.selected < d.end));
}

#define MAX_TOTAL 12
#define MAX_ROWS 8

/////////////////////////////// every list and window

static void exhaustive(void) {
	for (int total = 0; total <= MAX_TOTAL; total++) {
		for (int rows = 1; rows <= MAX_ROWS; rows++) {
			int last_start = total > rows ? total - rows : 0;
			Dir d = {0, 3, 9};
			ListWindow_fromTop(total, rows, &d.start, &d.end);
			assert(d.start == 0 && validFor(d, total, rows));
			// reload: keep anywhere, the incoming window ignored
			for (int keep = -3; keep <= total + 3; keep++) {
				d = (Dir){0, 5, 2};
				d.selected = ListWindow_reload(total, rows, keep, &d.start, &d.end);
				assert(d.selected == (keep < 0 || total == 0 ? 0 : imin(keep, total - 1)) && shows(d, total, rows));
			}
			// from every valid window, every selection in it
			for (int start = 0; start <= last_start; start++) {
				int end = start + imin(total, rows);
				for (int sel = 0; sel < total; sel++) {
					d = (Dir){sel, start, end};
					ListWindow_selectAtTop(total, rows, sel, &d.start, &d.end);
					assert(d.start == imin(sel, last_start) && shows(d, total, rows));
					d = (Dir){sel, start, end};
					ListWindow_reveal(total, rows, sel, &d.start, &d.end);
					assert(shows(d, total, rows));
					if (sel < start || sel >= end)
						continue;			  // a step or a page starts from a selection on screen
					assert(d.start == start); // already shown: nothing moves
					for (int up = 0; up <= 1; up++) {
						for (int fresh = 0; fresh <= 1; fresh++) {
							d = (Dir){sel, start, end};
							bool moved = ListWindow_step(total, rows, up ? -1 : 1, fresh, &d.selected, &d.start, &d.end);
							bool at_edge = up ? sel == 0 : sel == total - 1;
							assert(moved == !(at_edge && !fresh));
							int to = !moved ? sel : (sel + (up ? total - 1 : 1)) % total;
							assert(d.selected == to && shows(d, total, rows));
						}
						d = (Dir){sel, start, end};
						ListWindow_page(total, rows, up ? -1 : 1, &d.selected, &d.start, &d.end);
						int to = up ? (sel > rows ? sel - rows : 0) : imin(sel + rows, total - 1);
						assert(d.selected == to && shows(d, total, rows));
					}
				}
			}
			// empty list: step / page are no-ops
			if (total == 0) {
				d = (Dir){0, 0, 0};
				assert(!ListWindow_step(0, rows, -1, true, &d.selected, &d.start, &d.end));
				ListWindow_page(0, rows, 1, &d.selected, &d.start, &d.end);
				assert(d.selected == 0 && d.start == 0 && d.end == 0);
			}
		}
	}
}

/////////////////////////////// named cases

static void named(void) {
	int sel, s, e;
	// wrap up from the top (fresh press): last row, window at the bottom
	sel = 0, s = 0, e = 5;
	assert(ListWindow_step(12, 5, -1, true, &sel, &s, &e) && sel == 11 && s == 7 && e == 12);
	// wrap down from the bottom: first row, window at the top
	assert(ListWindow_step(12, 5, 1, true, &sel, &s, &e) && sel == 0 && s == 0 && e == 5);
	// short list wrap up: window stays 0..n
	sel = 0, s = 0, e = 3;
	assert(ListWindow_step(3, 5, -1, true, &sel, &s, &e) && sel == 2 && s == 0 && e == 3);
	// held at an edge: stops, nothing moves
	sel = 0, s = 0, e = 5;
	assert(!ListWindow_step(12, 5, -1, false, &sel, &s, &e) && sel == 0 && s == 0 && e == 5);
	sel = 11, s = 7, e = 12;
	assert(!ListWindow_step(12, 5, 1, false, &sel, &s, &e) && sel == 11 && s == 7 && e == 12);
	// held mid-list: still steps (repeat), scrolling by one past the window
	sel = 4, s = 0, e = 5;
	assert(ListWindow_step(12, 5, 1, false, &sel, &s, &e) && sel == 5 && s == 1 && e == 6);
	sel = 1, s = 1, e = 6;
	assert(ListWindow_step(12, 5, -1, false, &sel, &s, &e) && sel == 0 && s == 0 && e == 5);
	// page at the top / bottom ends: clamp, no wrap
	sel = 2, s = 0, e = 5;
	ListWindow_page(12, 5, -1, &sel, &s, &e);
	assert(sel == 0 && s == 0 && e == 5);
	sel = 9, s = 7, e = 12;
	ListWindow_page(12, 5, 1, &sel, &s, &e);
	assert(sel == 11 && s == 7 && e == 12);
	// page mid-list: down a page, window moves by a page (clamped to the end), then back up
	sel = 4, s = 0, e = 5;
	ListWindow_page(12, 5, 1, &sel, &s, &e);
	assert(sel == 9 && s == 5 && e == 10);
	ListWindow_page(12, 5, 1, &sel, &s, &e);
	assert(sel == 11 && s == 7 && e == 12);
	sel = 8, s = 5, e = 10;
	ListWindow_page(12, 5, -1, &sel, &s, &e);
	assert(sel == 3 && s == 0 && e == 5);
	// page past a window that can't move a whole page: it ends on the list's end
	sel = 0, s = 0, e = 8;
	ListWindow_page(12, 8, 1, &sel, &s, &e);
	assert(sel == 8 && s == 4 && e == 12);
	// letter jump: the letter's first row at the top; near the end the window clamps to the end
	s = 0, e = 5;
	ListWindow_selectAtTop(12, 5, 6, &s, &e);
	assert(s == 6 && e == 11);
	ListWindow_selectAtTop(12, 5, 10, &s, &e);
	assert(s == 7 && e == 12);
	ListWindow_selectAtTop(3, 5, 2, &s, &e); // short list: whole list
	assert(s == 0 && e == 3);
	// reload clamp: keep past the end -> last row, window ends on it
	assert(ListWindow_reload(10, 4, 15, &s, &e) == 9 && s == 6 && e == 10);
	// keep inside the first page: window from the top
	assert(ListWindow_reload(10, 4, 2, &s, &e) == 2 && s == 0 && e == 4);
	// fewer entries than rows
	assert(ListWindow_reload(3, 8, 5, &s, &e) == 2 && s == 0 && e == 3);
	// empty list
	assert(ListWindow_reload(0, 8, 4, &s, &e) == 0 && s == 0 && e == 0);
	assert(ListWindow_reload(0, 8, -2, &s, &e) == 0 && s == 0 && e == 0);
	// reveal: below ends on the row, above starts on it, inside unchanged
	s = 0, e = 4;
	ListWindow_reveal(10, 4, 7, &s, &e);
	assert(s == 4 && e == 8);
	ListWindow_reveal(10, 4, 1, &s, &e);
	assert(s == 1 && e == 5);
	ListWindow_reveal(10, 4, 3, &s, &e);
	assert(s == 1 && e == 5);
	// fromTop
	ListWindow_fromTop(10, 4, &s, &e);
	assert(s == 0 && e == 4);
	ListWindow_fromTop(3, 4, &s, &e);
	assert(s == 0 && e == 3);
	// rows < 1 is treated as 1
	ListWindow_fromTop(10, 0, &s, &e);
	assert(s == 0 && e == 1);
	// a window built for fewer rows (its end short of the list): never a negative start
	s = 0, e = 1;
	ListWindow_selectAtTop(3, 5, 2, &s, &e);
	assert(s == 0 && e == 3);
}

// keepMargin: for every valid window and selection, the window keeps its size, stays in the list, and leaves the
// margin past the selection wherever the list goes on; it moves only when it had to, and then the least (the selection
// lands exactly margin rows from the edge it was too near). Under 3 rows: untouched.
static void keep_margin(void) {
	for (int total = 0; total <= 14; total++)
		for (int rows = 1; rows <= 8; rows++) {
			int win = total < rows ? total : rows;
			for (int start = 0; start + win <= total; start++)
				for (int sel = 0; sel < total; sel++)
					for (int margin = 0; margin <= 2; margin++) {
						int s = start, e = start + win;
						ListWindow_keepMargin(total, margin, sel, &s, &e);
						checks++;
						assert(e - s == win && s >= 0 && e <= total);
						int m = margin > (win - 1) / 2 ? (win - 1) / 2 : margin;
						if (win < 3 || m == 0) {
							assert(s == start);
							continue;
						}
						assert(sel >= s && sel < e);
						assert(sel - s >= m || s == 0);
						assert(e - 1 - sel >= m || e == total);
						bool ok = (sel - start >= m || start == 0) && (start + win - 1 - sel >= m || start + win == total);
						if (ok)
							assert(s == start);
						else
							assert(sel - s == m || e - 1 - sel == m || s == 0 || e == total);
					}
		}
	// the named cases: 10 rows in 5, a step down onto the window's last row slides it one (the selection one up)
	int s = 0, e = 5;
	ListWindow_keepMargin(10, 1, 4, &s, &e);
	assert(s == 1 && e == 6);
	// at the list's end the last row may hold it: nothing past it
	s = 5, e = 10;
	ListWindow_keepMargin(10, 1, 9, &s, &e);
	assert(s == 5 && e == 10);
	// a wrap to the top, and a selection above the window (a letter jump back): it shows a row above
	s = 5, e = 10;
	ListWindow_keepMargin(10, 1, 3, &s, &e);
	assert(s == 2 && e == 7);
	// a list that fits: untouched
	s = 0, e = 4;
	ListWindow_keepMargin(4, 1, 3, &s, &e);
	assert(s == 0 && e == 4);
}

int main(void) {
	exhaustive();
	named();
	keep_margin();
	printf("test_list_window: ok (%ld checks)\n", checks);
	return 0;
}
