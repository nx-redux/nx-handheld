#ifndef HOME_GRID_H
#define HOME_GRID_H

#include <stdbool.h>

#include "home_layout.h" // HomeTile, HomeTileKind, HomeDir
#include "../common/nx_edge.h"

// Home's Grid: the unit grid every item sits on (Continue four units wide, the cards and games two (four on Landscape),
// all two units tall), the bands under the top row (the name line, the gap that leaves the selection ring room), and
// the scroll that rests row 0 at the top and centres any later row in the view. Pure, host-tested
// (common/tests/test_home_grid.c).
// Units are screen px from dp (the name line's rows from sp).

#define HOMEGRID_GAP_DP 12.0f
#define HOMEGRID_MIN_UNIT_DP 56.0f // under it the grid drops two columns
// The name line's rows in sp, as its text (the name 16 sp on a 20 sp line, the reason 12 sp on 16): an sp is more px
// than a dp here, so rows in dp would crowd the text
#define HOMEGRID_NAME_ROW_SP 20.0f
#define HOMEGRID_REASON_ROW_SP 16.0f
#define HOMEGRID_NAME_PAD_DP 4.0f  // under the name line, inside it: the name sits nearer the top row than the grid
#define HOMEGRID_NAME_GAP_DP 10.0f // the name line to the first row: the selection ring's reach and more
#define HOMEGRID_FADE_DP 20.0f
#define HOMEGRID_RING_OUT_DP 5.0f					// how far the selected tile's ring reaches outside it
#define HOMEGRID_EMPTY_EDGE_DP NX_EMPTY_ROW_EDGE_DP // the view's end over a dropped bottom row
#define HOMEGRID_WIDE_UNITS 4						// a landscape tile, and Continue on both
#define HOMEGRID_MIN_WIDE_ACROSS 2					// landscape tiles across at least, so a narrow grid still pairs them
#define HOMEGRID_MAX 32								// Continue, two cards, 16 pins and three shelves of 4 fit
#define HOMEGRID_SCROLL_MS 320						// the page's scroll to a new row (UI_easeStandard)
#define HOMEGRID_LOOK_MS 120						// a tile's look crossfading to its new grey level, the ring with it

typedef struct {
	int screen_w, screen_h;
	float px_per_dp, px_per_sp;
	int edge;		// the side margin (Home_edgePx)
	int top_row;	// the top row's foot (BAR_HEIGHT)
	int bottom_row; // the bottom row's height; 0 when it is dropped
	bool two_line;	// the name over its reason (UILayout_profile small_screen)
	bool landscape; // Art type Landscape
	bool no_name;	// nothing on the name line: its rows and pad 0, the first row the ring's room under the top row
} HomeGridFrame;

// The frame's unit grid, bands and view: what Home's Grid and the game lists' Grid share (fields as HomeGrid's).
typedef struct {
	int cols;
	float unit, gap;
	float name_top, name_row, reason_row, name_foot;
	float top;
	float view_top, view_bottom;
	float tile_h, pitch;
	float fade, ring_out;
} HomeGridBands;

typedef struct {
	HomeTileKind kind; // CONTINUE (or Pick a game), MONTH, MOST, GAME (a pin), SHELF
	int ref;
} HomeGridItem;

typedef struct {
	int cols;
	float unit, gap;								 // px
	float name_top, name_row, reason_row, name_foot; // the name line; reason_row 0 on one line; name_foot incl. its pad
	float top;										 // the first row's top
	float view_top, view_bottom;					 // name_foot .. the bottom row's top (screen_h - 12 dp with the row dropped)
	float tile_h, pitch;							 // 2 units + a gap; tile_h + gap
	float fade, ring_out;							 // px
	int n, rows;
	HomeTile tiles[HOMEGRID_MAX]; // kind, ref and rect (page px, unscrolled)
	int row[HOMEGRID_MAX], col[HOMEGRID_MAX], units[HOMEGRID_MAX];
	float scroll_end;
} HomeGrid;

typedef enum { HOMEGRID_STAY,
			   HOMEGRID_MOVED,
			   HOMEGRID_TAB_PREV,
			   HOMEGRID_TAB_NEXT,
			   HOMEGRID_TO_BAR } HomeGridMove;

// Continue 4; the cards and games 2, or 4 when landscape.
int HomeGrid_units(HomeTileKind kind, bool landscape);
// Units (the most even columns, 4 at least, whose unit is >= 56 dp; landscape: max(2, ceil(cols / 4)) * 4 columns
// over the same width), the name line's bands and the view between the top and bottom rows.
void HomeGrid_frame(const HomeGridFrame* f, HomeGridBands* out);
// The scroll that ends the last of `rows` rows, its ring too, clear of the bottom fade; 0 when they all fit.
float HomeGrid_endFor(const HomeGridBands* b, int rows);
// Row 0 (and before it): 0. Else the row centred in the view, clamped to [0, end].
float HomeGrid_rowScroll(const HomeGridBands* b, int row, float end);
// Whether rows lie below a view at `scroll` that ends at `end`: scroll < end - 0.5 (closer is at the end).
bool HomeGrid_moreBelowEnd(float scroll, float end);
// A computed grid's units, bands and view (as HomeGrid_frame gave them).
void HomeGrid_bands(const HomeGrid* g, HomeGridBands* out);
// HomeGrid_frame's units and bands, items packed in order (an item that doesn't fit the row's rest starts the next),
// scroll_end. n is clamped to HOMEGRID_MAX.
void HomeGrid_compute(const HomeGridFrame* f, const HomeGridItem* items, int n, HomeGrid* out);
// The item of `row` whose centre x is nearest x (within 0.5 px a tie, to the left one); -1 for no such row.
int HomeGrid_nearestInRow(const HomeGrid* g, int row, float x);
float HomeGrid_centreX(const HomeGrid* g, int index);
// The D-pad from *index: LEFT/RIGHT along the row, past an end TAB_PREV/NEXT (the caller switches on a fresh press);
// UP/DOWN to the adjacent row's nearest item; off the first/last row, fresh only: TO_BAR with tools, else the other
// end's row (wrap); not fresh there: STAY. *index changes only on MOVED.
HomeGridMove HomeGrid_step(const HomeGrid* g, int* index, HomeDir dir, bool tools, bool fresh);
// Row 0 (and index < 0): 0. Else the row centred in the view, clamped to [0, scroll_end].
float HomeGrid_scrollFor(const HomeGrid* g, int index);
bool HomeGrid_moreBelow(const HomeGrid* g, float scroll); // scroll < scroll_end - 0.5
// The first item of that kind and ref (CONTINUE, MONTH, MOST: any ref); -1 when none.
int HomeGrid_find(const HomeGrid* g, HomeTileKind kind, int ref);
// HomeGrid_artLevel's answer for a picture left in colour: the caller does not drain it (HomeArt_drain at 256 would
// still turn it grey, at full brightness).
#define HOMEGRID_ART_COLOUR 256
// Appearance > Unselected art (UNSELECTED_ART_*, config.h) for a game picture: its grey level for HomeArt_drain, or
// HOMEGRID_ART_COLOUR (256) to leave it in colour. Selected: 256. Row focus: 256 in the selection's row, 154 (60%)
// elsewhere; Full colour: 256; Greyscale: 115 (45%). The caller passes in_focus_row false for every tile while the bar holds the focus.
int HomeGrid_artLevel(int unselected_art, bool selected, bool in_focus_row);
// The ring on the selected tile: the Grid selection ring setting, or any mode that leaves unselected art in colour.
bool HomeGrid_ringShown(int unselected_art, bool ring_setting);

#endif // HOME_GRID_H
