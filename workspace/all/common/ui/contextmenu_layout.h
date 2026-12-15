// The options menu's (ui_contextmenu) column split and cursor moves over its rows, given which rows are group labels
// (headers). Pure (no SDL): host-tested by tests/test_contextmenu_layout.c.
//
// Columns: column 1 holds rows [0, split), column 2 rows [split, count); one column when split == count. A header is
// never selected: every move skips it.
#ifndef CONTEXTMENU_LAYOUT_H
#define CONTEXTMENU_LAYOUT_H

#include <stdbool.h>

// A column's height in half rows: two a row, plus one (half a row of gap) over each group label that isn't the
// column's first row, separating the groups.
int ContextMenu_columnHalfRows(const bool* is_header, int start, int end);

// Where column 2 starts, or count for one column. One column when its height (ContextMenu_columnHalfRows, the gaps
// included) is at most rows_one_column rows, or when no header past the first row can start a column (a menu without
// groups is never split mid-list); else the header index that makes the taller column shortest (ties: the earlier
// break).
int ContextMenu_splitColumns(const bool* is_header, int count, int rows_one_column);

// The first selectable (non-header) row, or -1 when there is none.
int ContextMenu_firstSelectable(const bool* is_header, int count);

// UP (dir -1) / DOWN (dir +1): the next selectable row in sel's column, wrapping within the column; sel when the
// column has no other selectable row.
int ContextMenu_stepRow(const bool* is_header, int count, int split, int sel, int dir);

// RIGHT (dir +1) from column 1 / LEFT (dir -1) from column 2: the other column's selectable row nearest sel's row
// index within its column (ties: the upper row); sel in one column, or when moving away from the other column, or
// when that column has no selectable row.
int ContextMenu_otherColumn(const bool* is_header, int count, int split, int sel, int dir);

#endif
