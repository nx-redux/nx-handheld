#include "grid_step.h"

static GridStepMove moveTo(int* index, int to) {
	if (to == *index)
		return GRIDSTEP_STAY;
	*index = to;
	return GRIDSTEP_MOVED;
}

GridStepMove GridStep_move(int n, int across, int* index, HomeDir dir, GridStepEnds ends, bool fresh) {
	bool side = dir == HOME_DIR_LEFT || dir == HOME_DIR_RIGHT, right = dir == HOME_DIR_RIGHT;
	int i = *index, last = n - 1;
	if (n > 0 && (i < 0 || i > last))
		return GRIDSTEP_STAY;
	if (side) {
		int col = i % across;
		if (n > 0 && (right ? col < across - 1 && i < last : col > 0))
			return moveTo(index, right ? i + 1 : i - 1);
		if (!fresh)
			return GRIDSTEP_STAY;
		if (ends.side == GRIDSTEP_SIDE_TAB) // an empty tab's too
			return right ? GRIDSTEP_TAB_NEXT : GRIDSTEP_TAB_PREV;
		if (n <= 0 || ends.side == GRIDSTEP_SIDE_STOP)
			return GRIDSTEP_STAY;
		if (ends.side == GRIDSTEP_SIDE_WRAP)
			return moveTo(index, right ? 0 : last);
		int row_first = i - col, row_last = row_first + across - 1;
		return moveTo(index, right ? row_first : row_last < last ? row_last
																 : last);
	}
	int rows = n > 0 ? last / across + 1 : 0;
	if (rows <= 1)
		return GRIDSTEP_STAY;
	int row = i / across + (dir == HOME_DIR_UP ? -1 : 1);
	if (row < 0 || row >= rows) {
		if (!fresh || !ends.wrap_rows)
			return GRIDSTEP_STAY;
		row = row < 0 ? rows - 1 : 0;
	}
	int to = row * across + i % across;
	return moveTo(index, to < last ? to : last);
}
