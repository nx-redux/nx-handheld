#include "game_grid.h"

#include <math.h>
#include <string.h>

#include "carousel_caption.h" // CARCAP_SEP
#include "gameinfo_text.h"	  // GameInfo_utf8Cut

void GameGrid_compute(const HomeGridFrame* f, int n, GameGrid* g) {
	HomeGrid_frame(f, &g->b);
	g->edge = (float)f->edge;
	g->units = HomeGrid_units(HOME_TILE_GAME, f->landscape);
	g->across = g->b.cols / g->units;
	if (g->across < 1)
		g->across = 1;
	g->tile_w = g->units * g->b.unit + (g->units - 1) * g->b.gap;
	g->n = n > 0 ? n : 0;
	g->rows = (g->n + g->across - 1) / g->across;
	g->scroll_end = HomeGrid_endFor(&g->b, g->rows);
}

int GameGrid_toolsRowsFit(float room, float tile, float gap, float fade_room) {
	int rows = (int)floorf((room - fade_room + gap) / (tile + gap));
	return rows > 1 ? rows : 1;
}

int GameGrid_toolsColumns(int count, int max_columns, int rows_fit) {
	if (count <= 0 || max_columns <= 0)
		return max_columns > 1 ? max_columns : 1;
	int rows = rows_fit > 1 ? rows_fit : 1;
	if (count > max_columns * rows)
		return max_columns;
	int by_rows = (count + rows - 1) / rows;
	int square = (int)ceil(sqrt((double)count));
	int cols = by_rows > square ? by_rows : square;
	if (cols > max_columns)
		cols = max_columns;
	return cols > 1 ? cols : 1;
}

void GameGrid_computeTools(const HomeGridFrame* f, int n, GameGrid* g) {
	HomeGridBands* b = &g->b;
	HomeGrid_frame(f, b);
	float tile = GAMEGRID_TOOLS_TILE_DP * f->px_per_dp, gap = GAMEGRID_TOOLS_GAP_DP * f->px_per_dp;
	float room = (float)(f->screen_w - 2 * f->edge);
	float fade_room = b->fade + b->ring_out;
	int max_cols = (int)floorf((room + gap) / (tile + gap));
	if (max_cols < 1)
		max_cols = 1;
	g->n = n > 0 ? n : 0;
	int across = GameGrid_toolsColumns(g->n, max_cols, GameGrid_toolsRowsFit(b->view_bottom - b->top, tile, gap, fade_room));
	float block_w = across * tile + (across - 1) * gap;
	g->edge = f->edge + (room - block_w) / 2;
	b->cols = across * 2;
	b->unit = (tile - gap) / 2;
	b->gap = gap;
	b->tile_h = tile;
	b->pitch = tile + gap;
	g->units = 2;
	g->across = across;
	g->tile_w = tile;
	g->rows = (g->n + across - 1) / across;
	float block_h = g->rows * tile + (g->rows - 1) * gap, view = b->view_bottom - b->top;
	// Every row fits above the view's bottom (its ring too): the block sits centred and never scrolls, so no
	// bottom fade is owed under it. Only a block taller than the view scrolls, ending clear of the fade.
	if (g->rows > 0 && block_h + b->ring_out <= view) {
		float top = b->top + (view - block_h) / 2;
		if (top > b->view_bottom - b->ring_out - block_h)
			top = b->view_bottom - b->ring_out - block_h;
		if (top > b->top)
			b->top = top;
		g->scroll_end = 0;
		return;
	}
	g->scroll_end = HomeGrid_endFor(b, g->rows);
}

int GameGrid_row(const GameGrid* g, int i) {
	return i / g->across;
}

int GameGrid_col(const GameGrid* g, int i) {
	return i % g->across;
}

HomeRect GameGrid_rect(const GameGrid* g, int i) {
	HomeRect r;
	r.x = g->edge + GameGrid_col(g, i) * g->units * (g->b.unit + g->b.gap);
	r.y = g->b.top + GameGrid_row(g, i) * g->b.pitch;
	r.w = g->tile_w;
	r.h = g->b.tile_h;
	return r;
}

float GameGrid_scrollFor(const GameGrid* g, int i) {
	if (i < 0 || i >= g->n)
		return 0;
	return HomeGrid_rowScroll(&g->b, GameGrid_row(g, i), g->scroll_end);
}

void GameGrid_rows(const GameGrid* g, float scroll, float y0, float y1, int* first, int* last) {
	// row r spans [top + r * pitch - scroll - ring, + tile_h + 2 * ring) on screen
	const HomeGridBands* b = &g->b;
	float y = b->top - scroll;
	int f = (int)floorf((y0 - y - b->tile_h - b->ring_out) / b->pitch) + 1; // the first whose foot is past y0
	int l = (int)ceilf((y1 - y + b->ring_out) / b->pitch) - 1;				// the last whose head is before y1
	if (f < 0)
		f = 0;
	if (l > g->rows - 1)
		l = g->rows - 1;
	*first = f;
	*last = l;
}

static GameGridMove moveTo(int* index, int to) {
	if (to == *index)
		return GAMEGRID_STAY;
	*index = to;
	return GAMEGRID_MOVED;
}

GameGridMove GameGrid_step(const GameGrid* g, int* index, HomeDir dir, GameGridEnds ends, bool fresh) {
	if (g->n <= 0) {
		if (fresh && ends == GAMEGRID_ENDS_TAB && (dir == HOME_DIR_LEFT || dir == HOME_DIR_RIGHT))
			return dir == HOME_DIR_RIGHT ? GAMEGRID_TAB_NEXT : GAMEGRID_TAB_PREV;
		return GAMEGRID_STAY;
	}
	int i = *index;
	if (i < 0 || i >= g->n)
		return GAMEGRID_STAY;
	int last = g->n - 1;
	int row = GameGrid_row(g, i), col = GameGrid_col(g, i);
	switch (dir) {
	case HOME_DIR_LEFT:
	case HOME_DIR_RIGHT: {
		bool right = dir == HOME_DIR_RIGHT;
		if (right ? col < g->across - 1 && i < last : col > 0)
			return moveTo(index, right ? i + 1 : i - 1);
		// past the row's end: a held key stops there
		if (!fresh || ends == GAMEGRID_ENDS_STOP)
			return GAMEGRID_STAY;
		if (ends == GAMEGRID_ENDS_TAB)
			return right ? GAMEGRID_TAB_NEXT : GAMEGRID_TAB_PREV;
		return moveTo(index, right ? 0 : last);
	}
	case HOME_DIR_UP:
	case HOME_DIR_DOWN: {
		if (g->rows <= 1)
			return GAMEGRID_STAY;
		bool up = dir == HOME_DIR_UP;
		int to_row = up ? row - 1 : row + 1;
		if (to_row < 0 || to_row >= g->rows) {
			// off the first or last row: a held key stops there, a fresh press wraps to the other end
			if (!fresh)
				return GAMEGRID_STAY;
			to_row = up ? g->rows - 1 : 0;
		}
		int to = to_row * g->across + col;
		return moveTo(index, to < last ? to : last);
	}
	}
	return GAMEGRID_STAY;
}

bool GameGrid_nameShown(bool name, bool games_tab, bool place, bool console, bool time, bool ach) {
	// the place and the console show only on the Games tab: elsewhere the top row names both
	return name || (games_tab && (place || console)) || time || ach;
}

static const char* orNone(const char* s) {
	return s ? s : "";
}

// a then b into out (size bytes), each cut without splitting a UTF-8 sequence: a long name never ends in half a
// character, a separator never in half the dot. A cut a ends out: b's first bytes never fill the room it left.
static void join(char* out, size_t size, const char* a, const char* b) {
	size_t len = 0;
	const char* parts[] = {a, b};
	for (int i = 0; i < 2; i++) {
		size_t keep = GameInfo_utf8Cut(parts[i], size - 1 - len);
		memcpy(out + len, parts[i], keep);
		len += keep;
		if (parts[i][keep])
			break;
	}
	out[len] = '\0';
}

void GameGrid_name(const GameGridNameIn* in, GameGridName* out) {
	const char* name = orNone(in->name);
	const char* place = orNone(in->place);
	const char* console = orNone(in->console);
	const char* facts = orNone(in->facts);
	join(out->head, sizeof(out->head), name, "");
	join(out->tail, sizeof(out->tail), name[0] && place[0] ? CARCAP_SEP : "", place);
	join(out->lead, sizeof(out->lead), console, console[0] && facts[0] ? CARCAP_SEP : "");
	join(out->facts, sizeof(out->facts), facts, "");
}
