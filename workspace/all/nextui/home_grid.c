#include "home_grid.h"

#include "config.h" // UNSELECTED_ART_*

#define HOMEGRID_TIE 0.5f	   // px: closer is a tie (centres as near, the left one wins; a scroll at the end)
#define HOMEGRID_LEVEL_ROW 154 // 60%: a game picture outside the selection's row (Row focus)
#define HOMEGRID_LEVEL_ALL 115 // 45%: every unselected picture (Greyscale)

static float unitFor(float w, float gap, int cols) {
	return (w - (cols - 1) * gap) / cols;
}

int HomeGrid_units(HomeTileKind kind, bool landscape) {
	if (kind == HOME_TILE_CONTINUE || landscape)
		return HOMEGRID_WIDE_UNITS;
	return 2;
}

void HomeGrid_frame(const HomeGridFrame* f, HomeGridBands* out) {
	float dp = f->px_per_dp;
	float w = (float)(f->screen_w - 2 * f->edge);
	out->gap = HOMEGRID_GAP_DP * dp;

	int cols = 4;
	// a zero dp (a frame not set up) would never stop growing: the columns stay at the least then
	while (dp > 0 && unitFor(w, out->gap, cols + 2) >= HOMEGRID_MIN_UNIT_DP * dp)
		cols += 2;
	if (f->landscape) {
		// whole landscape tiles across the same width, two at least, the unit shrinking to fit them
		int across = (cols + HOMEGRID_WIDE_UNITS - 1) / HOMEGRID_WIDE_UNITS;
		if (across < HOMEGRID_MIN_WIDE_ACROSS)
			across = HOMEGRID_MIN_WIDE_ACROSS;
		cols = across * HOMEGRID_WIDE_UNITS;
	}
	out->cols = cols;
	out->unit = unitFor(w, out->gap, cols);

	out->name_row = f->no_name ? 0 : HOMEGRID_NAME_ROW_SP * f->px_per_sp;
	out->reason_row = f->two_line && !f->no_name ? HOMEGRID_REASON_ROW_SP * f->px_per_sp : 0;
	if (f->top_row_empty && !f->no_name) {
		// Top row's left is free (only status icons on the right): centre row 1 inside top_row; a second row follows
		// directly beneath it, clear of the icons, and name_foot never sits above top_row so tiles clear the icons.
		float bar = (float)f->top_row;
		float top = (bar - out->name_row) / 2.0f;
		out->name_top = top > 0 ? top : 0;
		float foot = out->name_top + out->name_row + out->reason_row + HOMEGRID_NAME_PAD_DP * dp;
		out->name_foot = foot > bar ? foot : bar;
	} else {
		out->name_top = (float)f->top_row;
		out->name_foot = out->name_top + out->name_row + out->reason_row + (f->no_name ? 0 : HOMEGRID_NAME_PAD_DP * dp);
	}
	out->top = out->name_foot + HOMEGRID_NAME_GAP_DP * dp;
	out->view_top = out->name_foot;
	out->view_bottom = f->bottom_row > 0 ? (float)(f->screen_h - f->bottom_row)
										 : f->screen_h - HOMEGRID_EMPTY_EDGE_DP * dp;
	out->tile_h = 2 * out->unit + out->gap;
	out->pitch = out->tile_h + out->gap;
	out->fade = HOMEGRID_FADE_DP * dp;
	out->ring_out = HOMEGRID_RING_OUT_DP * dp;
}

float HomeGrid_endFor(const HomeGridBands* b, int rows) {
	// the last row, its ring too, ends clear of the bottom fade
	float end = b->top + rows * b->pitch - b->gap - (b->view_bottom - b->fade - b->ring_out);
	return end > 0 ? end : 0;
}

float HomeGrid_rowScroll(const HomeGridBands* b, int row, float end) {
	if (row <= 0)
		return 0;
	float target = b->view_top + (b->view_bottom - b->view_top - b->tile_h) / 2;
	float s = b->top + row * b->pitch - target;
	if (s > end)
		s = end;
	return s > 0 ? s : 0;
}

// HomeGrid keeps the bands as its own fields (home*.c reads them there): copied in and out whole.
static void setBands(HomeGrid* g, const HomeGridBands* b) {
	g->cols = b->cols;
	g->unit = b->unit;
	g->gap = b->gap;
	g->name_top = b->name_top;
	g->name_row = b->name_row;
	g->reason_row = b->reason_row;
	g->name_foot = b->name_foot;
	g->top = b->top;
	g->view_top = b->view_top;
	g->view_bottom = b->view_bottom;
	g->tile_h = b->tile_h;
	g->pitch = b->pitch;
	g->fade = b->fade;
	g->ring_out = b->ring_out;
}

void HomeGrid_bands(const HomeGrid* g, HomeGridBands* b) {
	b->cols = g->cols;
	b->unit = g->unit;
	b->gap = g->gap;
	b->name_top = g->name_top;
	b->name_row = g->name_row;
	b->reason_row = g->reason_row;
	b->name_foot = g->name_foot;
	b->top = g->top;
	b->view_top = g->view_top;
	b->view_bottom = g->view_bottom;
	b->tile_h = g->tile_h;
	b->pitch = g->pitch;
	b->fade = g->fade;
	b->ring_out = g->ring_out;
}

void HomeGrid_compute(const HomeGridFrame* f, const HomeGridItem* items, int n, HomeGrid* out) {
	HomeGridBands b;
	HomeGrid_frame(f, &b);
	setBands(out, &b);
	int cols = b.cols;

	if (n < 0)
		n = 0;
	if (n > HOMEGRID_MAX)
		n = HOMEGRID_MAX;
	out->n = n;
	int row = 0, col = 0;
	for (int k = 0; k < n; k++) {
		int units = HomeGrid_units(items[k].kind, f->landscape);
		if (units > cols)
			units = cols;
		if (col + units > cols && col > 0) // doesn't fit the row's rest: the next row
			row++, col = 0;
		out->row[k] = row;
		out->col[k] = col;
		out->units[k] = units;
		HomeTile* t = &out->tiles[k];
		t->kind = items[k].kind;
		t->ref = items[k].ref;
		t->r.x = f->edge + col * (out->unit + out->gap);
		t->r.y = out->top + row * out->pitch;
		t->r.w = units * out->unit + (units - 1) * out->gap;
		t->r.h = out->tile_h;
		col += units;
		if (col >= cols)
			row++, col = 0;
	}
	out->rows = n > 0 ? out->row[n - 1] + 1 : 0;
	out->scroll_end = HomeGrid_endFor(&b, out->rows);
}

float HomeGrid_centreX(const HomeGrid* g, int index) {
	if (index < 0 || index >= g->n)
		return 0;
	return g->tiles[index].r.x + g->tiles[index].r.w / 2;
}

int HomeGrid_nearestInRow(const HomeGrid* g, int row, float x) {
	int best = -1;
	float best_d = 0;
	for (int k = 0; k < g->n; k++) {
		if (g->row[k] != row)
			continue;
		float d = HomeGrid_centreX(g, k) - x;
		if (d < 0)
			d = -d;
		if (best < 0 || d < best_d - HOMEGRID_TIE) // items run left to right: a tie stays with the left one
			best = k, best_d = d;
	}
	return best;
}

// Into the row `row` at the item nearest x: MOVED, or STAY when that is where the focus already is.
static HomeGridMove moveTo(const HomeGrid* g, int* index, int row, float x) {
	int to = HomeGrid_nearestInRow(g, row, x);
	if (to < 0 || to == *index)
		return HOMEGRID_STAY;
	*index = to;
	return HOMEGRID_MOVED;
}

HomeGridMove HomeGrid_step(const HomeGrid* g, int* index, HomeDir dir, bool tools, bool fresh) {
	int i = *index;
	if (i < 0 || i >= g->n)
		return HOMEGRID_STAY;
	int row = g->row[i];
	float x = HomeGrid_centreX(g, i);
	switch (dir) {
	case HOME_DIR_LEFT:
		if (i > 0 && g->row[i - 1] == row) {
			*index = i - 1;
			return HOMEGRID_MOVED;
		}
		return HOMEGRID_TAB_PREV;
	case HOME_DIR_RIGHT:
		if (i + 1 < g->n && g->row[i + 1] == row) {
			*index = i + 1;
			return HOMEGRID_MOVED;
		}
		return HOMEGRID_TAB_NEXT;
	case HOME_DIR_UP:
		if (row > 0)
			return moveTo(g, index, row - 1, x);
		break;
	case HOME_DIR_DOWN:
		if (row < g->rows - 1)
			return moveTo(g, index, row + 1, x);
		break;
	}
	// off the first or last row: a held key stops there, a fresh press reaches the bar or wraps
	if (!fresh)
		return HOMEGRID_STAY;
	if (tools)
		return HOMEGRID_TO_BAR;
	return moveTo(g, index, dir == HOME_DIR_UP ? g->rows - 1 : 0, x);
}

float HomeGrid_scrollFor(const HomeGrid* g, int index) {
	if (index < 0 || index >= g->n)
		return 0;
	HomeGridBands b;
	HomeGrid_bands(g, &b);
	return HomeGrid_rowScroll(&b, g->row[index], g->scroll_end);
}

bool HomeGrid_moreBelowEnd(float scroll, float end) {
	return scroll < end - HOMEGRID_TIE;
}

int HomeGrid_find(const HomeGrid* g, HomeTileKind kind, int ref) {
	bool any_ref = kind == HOME_TILE_CONTINUE || kind == HOME_TILE_MONTH || kind == HOME_TILE_MOST;
	for (int k = 0; k < g->n; k++) {
		if (g->tiles[k].kind == kind && (any_ref || g->tiles[k].ref == ref))
			return k;
	}
	return -1;
}

int HomeGrid_artLevel(int unselected_art, bool selected, bool in_focus_row) {
	if (selected)
		return HOMEGRID_ART_COLOUR;
	switch (unselected_art) {
	case UNSELECTED_ART_FULL_COLOUR:
		return HOMEGRID_ART_COLOUR;
	case UNSELECTED_ART_GREYSCALE:
		return HOMEGRID_LEVEL_ALL;
	default: // Row focus, and a stored value out of range
		return in_focus_row ? HOMEGRID_ART_COLOUR : HOMEGRID_LEVEL_ROW;
	}
}

// Without grey, nothing else on the tile marks the selection among coloured neighbours.
bool HomeGrid_ringShown(int unselected_art, bool ring_setting) {
	return ring_setting || unselected_art != UNSELECTED_ART_GREYSCALE;
}
