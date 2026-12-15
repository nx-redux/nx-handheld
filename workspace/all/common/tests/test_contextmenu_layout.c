// Host unit test for ui/contextmenu_layout.c (pure, no SDL): the options menu's column split and its cursor moves.
// Run via run_tests.sh.
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "../ui/contextmenu_layout.h"

#define MAXN 24

static void headers_at(bool* h, int count, const int* at, int n) {
	memset(h, 0, sizeof(bool) * count);
	for (int i = 0; i < n; i++)
		h[at[i]] = true;
}

static void test_split(void) {
	bool h[MAXN];
	// 8 rows fit one column at 9
	headers_at(h, 8, (int[]){0, 3}, 2);
	assert(ContextMenu_splitColumns(h, 8, 9) == 8);
	// exactly the column's rows without gaps: still one column
	headers_at(h, 9, (int[]){0}, 1);
	assert(ContextMenu_splitColumns(h, 9, 9) == 9);
	// 9 rows and a gap over the second group: past 9 rows, splits at that group
	headers_at(h, 9, (int[]){0, 3}, 2);
	assert(ContextMenu_splitColumns(h, 9, 9) == 3);
	// the gaps: half a row over each group label after a column's first row
	headers_at(h, 10, (int[]){0, 4, 6}, 3);
	assert(ContextMenu_columnHalfRows(h, 0, 10) == 22);
	assert(ContextMenu_columnHalfRows(h, 4, 10) == 13); // the column's first label has no gap
	assert(ContextMenu_columnHalfRows(h, 3, 3) == 0);
	// headers at 0,3,7,10, 14 rows at 9: break at 7 (7 + 7)
	headers_at(h, 14, (int[]){0, 3, 7, 10}, 4);
	assert(ContextMenu_splitColumns(h, 14, 9) == 7);
	// headers at 0,5, 12 rows at 9: break at 5 (5 + 7)
	headers_at(h, 12, (int[]){0, 5}, 2);
	assert(ContextMenu_splitColumns(h, 12, 9) == 5);
	// a single group of 12 rows at 9: never splits inside a group
	headers_at(h, 12, (int[]){0}, 1);
	assert(ContextMenu_splitColumns(h, 12, 9) == 12);
	// no headers at all (today's menus): one column however long
	headers_at(h, 16, (int[]){0}, 0);
	assert(ContextMenu_splitColumns(h, 16, 9) == 16);
	// ties: the earlier break (headers at 0,4,6, 10 rows: 4 -> 6, 6 -> 6)
	headers_at(h, 10, (int[]){0, 4, 6}, 3);
	assert(ContextMenu_splitColumns(h, 10, 9) == 4);
	// a NULL / empty menu
	assert(ContextMenu_splitColumns(NULL, 0, 9) == 0);
}

static void test_first_selectable(void) {
	bool h[MAXN];
	headers_at(h, 5, (int[]){0, 2}, 2);
	assert(ContextMenu_firstSelectable(h, 5) == 1);
	headers_at(h, 3, (int[]){0}, 0);
	assert(ContextMenu_firstSelectable(h, 3) == 0);
	headers_at(h, 2, (int[]){0, 1}, 2);
	assert(ContextMenu_firstSelectable(h, 2) == -1);
	assert(ContextMenu_firstSelectable(h, 0) == -1);
}

static void test_step_one_column(void) {
	bool h[MAXN];
	// no headers: as PAD_navigateMenu (wraps both ways)
	headers_at(h, 4, (int[]){0}, 0);
	assert(ContextMenu_stepRow(h, 4, 4, 0, -1) == 3);
	assert(ContextMenu_stepRow(h, 4, 4, 3, +1) == 0);
	assert(ContextMenu_stepRow(h, 4, 4, 1, +1) == 2);
	// headers skipped: [H a b H c]
	headers_at(h, 5, (int[]){0, 3}, 2);
	assert(ContextMenu_stepRow(h, 5, 5, 2, +1) == 4);
	assert(ContextMenu_stepRow(h, 5, 5, 4, -1) == 2);
	assert(ContextMenu_stepRow(h, 5, 5, 4, +1) == 1); // wraps past the leading header
	assert(ContextMenu_stepRow(h, 5, 5, 1, -1) == 4);
	// one selectable row: stays
	headers_at(h, 2, (int[]){0}, 1);
	assert(ContextMenu_stepRow(h, 2, 2, 1, +1) == 1);
	// LEFT / RIGHT in one column: nothing
	headers_at(h, 5, (int[]){0, 3}, 2);
	assert(ContextMenu_otherColumn(h, 5, 5, 2, +1) == 2);
	assert(ContextMenu_otherColumn(h, 5, 5, 2, -1) == 2);
}

static void test_two_columns(void) {
	bool h[MAXN];
	// [H a b c H d e] | [H f g H h i j]: split 7, 14 rows
	headers_at(h, 14, (int[]){0, 4, 7, 10}, 4);
	int split = ContextMenu_splitColumns(h, 14, 9);
	assert(split == 7);
	// UP / DOWN stay in the column, skipping headers, wrapping within it
	assert(ContextMenu_stepRow(h, 14, split, 3, +1) == 5);
	assert(ContextMenu_stepRow(h, 14, split, 6, +1) == 1);
	assert(ContextMenu_stepRow(h, 14, split, 1, -1) == 6);
	assert(ContextMenu_stepRow(h, 14, split, 13, +1) == 8);
	assert(ContextMenu_stepRow(h, 14, split, 8, -1) == 13);
	assert(ContextMenu_stepRow(h, 14, split, 9, +1) == 11);
	// RIGHT from column 1 to column 2's nearest selectable row by row index
	assert(ContextMenu_otherColumn(h, 14, split, 1, +1) == 8);	// row 1 -> row 1
	assert(ContextMenu_otherColumn(h, 14, split, 3, +1) == 9);	// row 3 is a header there: rows 2 and 4 tie -> upper
	assert(ContextMenu_otherColumn(h, 14, split, 6, +1) == 13); // row 6 -> row 6
	// LEFT from column 2 back
	assert(ContextMenu_otherColumn(h, 14, split, 11, -1) == 3); // row 4 is a header there: rows 3 and 5 tie -> upper
	assert(ContextMenu_otherColumn(h, 14, split, 8, -1) == 1);
	// the direction away from the other column does nothing
	assert(ContextMenu_otherColumn(h, 14, split, 1, -1) == 1);
	assert(ContextMenu_otherColumn(h, 14, split, 8, +1) == 8);
	// a short column: row past its end goes to its last selectable row ([H a b c d e f] | [H g])
	headers_at(h, 9, (int[]){0, 7}, 2);
	assert(ContextMenu_otherColumn(h, 9, 7, 6, +1) == 8);
}

int main(void) {
	test_split();
	test_first_selectable();
	test_step_one_column();
	test_two_columns();
	printf("test_contextmenu_layout: all passed\n");
	return 0;
}
