// The options menu's (ui_contextmenu) column split and cursor moves over its rows, given which rows are group labels
// (headers). Pure (no SDL): host-tested by tests/test_contextmenu_layout.c.
//
// Columns: column 1 holds rows [0, split), column 2 rows [split, count); one column when split == count. A header is
// never selected: every move skips it.
#ifndef CONTEXTMENU_LAYOUT_H
#define CONTEXTMENU_LAYOUT_H

#include <stdbool.h>
#include <stdlib.h>

// A column's height in half rows: two a row, plus one (half a row of gap) over each group label that isn't the
// column's first row, separating the groups.
static inline int ContextMenu_columnHalfRows(const bool* is_header, int start, int end) {
	if (end <= start)
		return 0;
	int h = 2 * (end - start);
	for (int i = start + 1; i < end; i++)
		if (is_header && is_header[i])
			h++;
	return h;
}

// Where column 2 starts, or count for one column. One column when its height (ContextMenu_columnHalfRows, the gaps
// included) is at most rows_one_column rows, or when no header past the first row can start a column (a menu without
// groups is never split mid-list); else the header index that makes the taller column shortest (ties: the earlier
// break).
static inline int ContextMenu_splitColumns(const bool* is_header, int count, int rows_one_column) {
	if (count < 0)
		return 0;
	if (!is_header || ContextMenu_columnHalfRows(is_header, 0, count) <= 2 * rows_one_column)
		return count;
	int best = count, best_tall = ContextMenu_columnHalfRows(is_header, 0, count);
	for (int i = 1; i < count; i++) { // a break at 0 would leave column 1 empty
		if (!is_header[i])
			continue;
		int a = ContextMenu_columnHalfRows(is_header, 0, i), b = ContextMenu_columnHalfRows(is_header, i, count);
		int tall = a > b ? a : b;
		if (tall < best_tall) { // strict: a tie keeps the earlier break
			best_tall = tall;
			best = i;
		}
	}
	return best;
}

// The first selectable (non-header) row, or -1 when there is none.
static inline int ContextMenu_firstSelectable(const bool* is_header, int count) {
	for (int i = 0; i < count; i++)
		if (!is_header || !is_header[i])
			return i;
	return -1;
}

// UP (dir -1) / DOWN (dir +1): the next selectable row in sel's column, wrapping within the column; sel when the
// column has no other selectable row.
static inline int ContextMenu_stepRow(const bool* is_header, int count, int split, int sel, int dir) {
	if (count <= 0 || sel < 0 || sel >= count || dir == 0)
		return sel;
	if (split < 0 || split > count)
		split = count;
	int start = sel < split ? 0 : split;
	int end = sel < split ? split : count;
	int n = end - start;
	int step = dir < 0 ? n - 1 : 1;
	int i = sel;
	for (int k = 1; k < n; k++) {
		i = start + (i - start + step) % n;
		if (!is_header || !is_header[i])
			return i;
	}
	return sel;
}

// RIGHT (dir +1) from column 1 / LEFT (dir -1) from column 2: the other column's selectable row nearest sel's row
// index within its column (ties: the upper row); sel in one column, or when moving away from the other column, or
// when that column has no selectable row.
static inline int ContextMenu_otherColumn(const bool* is_header, int count, int split, int sel, int dir) {
	if (count <= 0 || sel < 0 || sel >= count || split <= 0 || split >= count)
		return sel;
	bool in_first = sel < split;
	if ((in_first && dir <= 0) || (!in_first && dir >= 0))
		return sel;
	int row = in_first ? sel : sel - split;
	int start = in_first ? split : 0;
	int end = in_first ? count : split;
	int best = sel, best_d = -1;
	for (int i = start; i < end; i++) { // upward scan: a tie keeps the upper row
		if (is_header && is_header[i])
			continue;
		int d = abs((i - start) - row);
		if (best_d < 0 || d < best_d) {
			best_d = d;
			best = i;
		}
	}
	return best;
}

#endif
