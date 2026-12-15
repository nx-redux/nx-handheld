#include "contextmenu_layout.h"

#include <stdlib.h>

int ContextMenu_columnHalfRows(const bool* is_header, int start, int end) {
	if (end <= start)
		return 0;
	int h = 2 * (end - start);
	for (int i = start + 1; i < end; i++)
		if (is_header && is_header[i])
			h++;
	return h;
}

int ContextMenu_splitColumns(const bool* is_header, int count, int rows_one_column) {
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

int ContextMenu_firstSelectable(const bool* is_header, int count) {
	for (int i = 0; i < count; i++)
		if (!is_header || !is_header[i])
			return i;
	return -1;
}

int ContextMenu_stepRow(const bool* is_header, int count, int split, int sel, int dir) {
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

int ContextMenu_otherColumn(const bool* is_header, int count, int split, int sel, int dir) {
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
