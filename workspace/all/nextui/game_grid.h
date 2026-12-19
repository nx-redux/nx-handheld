#ifndef GAME_GRID_H
#define GAME_GRID_H

#include <stdbool.h>

#include "home_grid.h" // HomeGridFrame, HomeGridBands, HomeRect, HomeDir

// A game list's Grid on Home's Grid frame: uniform tiles (two units square, or four wide on Landscape) placed by
// index, with no cap on the count, so a console list of any length shares Home's units, bands, scroll and ring room.
// Also the D-pad on it and the name line's parts. Pure, host-tested (common/tests/test_game_grid.c).

typedef struct {
	HomeGridBands b;
	float edge;		   // the first column's x (the frame's side margin)
	int units, across; // 2 (Square) or HOMEGRID_WIDE_UNITS (Landscape); b.cols / units
	float tile_w;	   // units * unit + (units - 1) * gap; the height is b.tile_h
	int n, rows;
	float scroll_end;
} GameGrid;

// The frame's bands and a tile's size, n tiles in rows of `across`. n < 0 reads as 0.
void GameGrid_compute(const HomeGridFrame* f, int n, GameGrid* g);

// The Tools tab's Grid on the same frame: square tiles of one size on every screen, a gap apart (the tile shows its
// icon alone, the selected tool's name is on the name line), the block centred across the page and down the view.
#define GAMEGRID_TOOLS_TILE_DP 68.0f
#define GAMEGRID_TOOLS_GAP_DP 8.0f
// Whole tiles (tile px, gap px apart) in room px less fade_room (the bottom fade and the ring's overhang, so a row
// ending above it is neither clipped nor scrolled to); one at least.
int GameGrid_toolsRowsFit(float room, float tile, float gap, float fade_room);
// The columns for count tools where max_columns x rows_fit fit: as many rows as fit, the fewest columns that hold
// every tool, never under a square (two tools a row, not a column), so the block is as even as it can be (7 on 6 x 3:
// 3, 3, 1). More tools than fit: every column, the rest scrolls. No tools: max_columns (one at least).
int GameGrid_toolsColumns(int count, int max_columns, int rows_fit);
// Home's bands (f's name line and view) with the Tools tab's tiles: as many columns as fit the margins at the tile
// size (GameGrid_toolsColumns of them), the block centred between the margins; vertically centred in the view while
// all rows (plus ring) fit without scrolling, never above Home's first row. Units and gap are the tile's, so
// GameGrid_rect, _scrollFor, _rows and _step work on it unchanged. n < 0 reads as 0.
void GameGrid_computeTools(const HomeGridFrame* f, int n, GameGrid* g);
int GameGrid_row(const GameGrid* g, int i);
int GameGrid_col(const GameGrid* g, int i);
HomeRect GameGrid_rect(const GameGrid* g, int i); // page px, unscrolled
// The scroll that shows tile i: row 0 at rest, a later row centred in the view, clamped to scroll_end; 0 out of range.
float GameGrid_scrollFor(const GameGrid* g, int i);
// The rows whose tile, its ring's reach included, crosses [y0, y1) at scroll: the rows a frame draws. *first > *last
// when none.
void GameGrid_rows(const GameGrid* g, float scroll, float y0, float y1, int* first, int* last);

// What LEFT / RIGHT do past a row's end: a game list stops, a pushed list over a tab wraps to its other end, the Games
// tab's root switches tab.
typedef enum { GAMEGRID_ENDS_STOP,
			   GAMEGRID_ENDS_WRAP,
			   GAMEGRID_ENDS_TAB } GameGridEnds;
typedef enum { GAMEGRID_STAY,
			   GAMEGRID_MOVED,
			   GAMEGRID_TAB_PREV,
			   GAMEGRID_TAB_NEXT } GameGridMove;
// LEFT / RIGHT one tile within the row (RIGHT also stops at the last tile); past an end: STOP -> STAY; WRAP -> the
// list's last / first tile on a fresh press; TAB -> TAB_PREV / TAB_NEXT on a fresh press; a held key STAY. UP / DOWN
// one row in the column, from the first / last row to the other end on a fresh press only, the last tile when that
// spot is empty; one row: STAY. *index changes only on MOVED.
GameGridMove GameGrid_step(const GameGrid* g, int* index, HomeDir dir, GameGridEnds ends, bool fresh);

// The name line has something to show: the name, or on the Games tab its place or console, or a fact (play time,
// achievements). False: the frame drops the line (HomeGridFrame.no_name).
bool GameGrid_nameShown(bool name, bool games_tab, bool place, bool console, bool time, bool ach);
typedef struct {
	const char *name, *place, *console, *facts;
} GameGridNameIn; // "" or NULL: hidden / none
// The line's runs, each drawn in its own colour: row 1 head (the name) then tail (the place), row 2 lead (the
// console) then facts.
typedef struct {
	char head[256], tail[64], lead[160], facts[256];
} GameGridName;
// head = name; tail = CARCAP_SEP + place after a name, the place alone without one; lead = console, + CARCAP_SEP when
// facts follow; facts as given.
void GameGrid_name(const GameGridNameIn* in, GameGridName* out);

#endif // GAME_GRID_H
