#ifndef HOME_BAR_H
#define HOME_BAR_H

// Home's pinned tools on the bottom row: bare icons in a line of squares from the left margin, the button hints on the
// row's right. The mockup draws them on a 44 dp row; here the row is the hint bar's (BAR_HEIGHT), so the squares and
// their gaps scale to it (dp x row_h / 44) and fill it as they do there, whatever the screen's px per dp. Only the
// hints' room keeps its dp size, as the hints' own text does. When the tools outnumber the places, the last place is
// a "+N" standing for the rest. Pure, host-tested (common/tests/test_home_bar.c). Units are screen px.

#define HOMEBAR_DESIGN_ROW_DP 44.0f
#define HOMEBAR_SQUARE_DP 32.0f
#define HOMEBAR_GAP_DP 8.0f
#define HOMEBAR_RING_GAP_DP 3.0f
#define HOMEBAR_RING_DP 2.0f
#define HOMEBAR_RADIUS_DP 6.0f
#define HOMEBAR_HINTS_ROOM_DP 200.0f
#define HOMEBAR_ICON 0.87f // the icon's share of its square
#define HOMEBAR_MAX 16	   // HOME_MAX_PINS

typedef struct {
	int sq, gap, ring_gap, ring, radius; // px, scaled to the row (round(dp * row_h / 44))
	int room;							 // the hints' room, px (round(200 * px_per_dp))
	int y;								 // the squares' top: centred in the row at the screen's bottom
	int n;								 // places shown (0: no tools)
	int more;							 // >0: the last place is "+more" (the tools it stands for)
	int x[HOMEBAR_MAX];					 // each place's left
} HomeBar;

// screen_w x screen_h, the row's height row_h (BAR_HEIGHT), px_per_dp, the left margin edge (Home_edgePx), ntools.
// fit = max(1, (screen_w - 2*edge - room + gap) / (sq + gap)); ntools <= fit: every tool; else fit places, the last
// "+N" (N = ntools - (fit - 1)).
void HomeBar_compute(int screen_w, int screen_h, int row_h, float px_per_dp, int edge, int ntools, HomeBar* out);
// The place whose centre is nearest x (a tie to the left one); -1 when n == 0.
int HomeBar_nearest(const HomeBar* b, int x);
// The tool index of place i (i < n, not the "+N" place); -1 for "+N".
int HomeBar_tool(const HomeBar* b, int i);
// The place showing tool t, or the "+N" place when t is one of the tools behind it (a tool past the last place lands on
// the last); -1 when n == 0.
int HomeBar_placeOf(const HomeBar* b, int tool);

#endif
