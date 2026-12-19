#include "home_bar.h"

static int round_px(float v) {
	return (int)(v + 0.5f);
}

void HomeBar_compute(int screen_w, int screen_h, int row_h, float px_per_dp, int edge, int ntools, HomeBar* out) {
	float row_px_per_dp = row_h / HOMEBAR_DESIGN_ROW_DP;
	out->sq = round_px(HOMEBAR_SQUARE_DP * row_px_per_dp);
	out->gap = round_px(HOMEBAR_GAP_DP * row_px_per_dp);
	out->ring_gap = round_px(HOMEBAR_RING_GAP_DP * row_px_per_dp);
	out->ring = round_px(HOMEBAR_RING_DP * row_px_per_dp);
	out->radius = round_px(HOMEBAR_RADIUS_DP * row_px_per_dp);
	out->room = round_px(HOMEBAR_HINTS_ROOM_DP * px_per_dp);
	out->y = screen_h - row_h + (row_h - out->sq) / 2;

	// the places that fit between the left margin and the hints' room, each but the last followed by a gap
	int step = out->sq + out->gap;
	int fit = step > 0 ? (screen_w - 2 * edge - out->room + out->gap) / step : 1;
	if (fit < 1)
		fit = 1;
	if (fit > HOMEBAR_MAX)
		fit = HOMEBAR_MAX;

	if (ntools < 0)
		ntools = 0;
	out->more = 0;
	out->n = ntools;
	if (ntools > fit) {
		out->n = fit;
		out->more = ntools - (fit - 1);
	}
	for (int i = 0; i < out->n; i++)
		out->x[i] = edge + i * step;
}

int HomeBar_nearest(const HomeBar* b, int x) {
	int best = -1, best_d = 0;
	for (int i = 0; i < b->n; i++) {
		int d = x - (b->x[i] + b->sq / 2);
		if (d < 0)
			d = -d;
		if (best < 0 || d < best_d) // strictly nearer: a tie stays with the left one
			best = i, best_d = d;
	}
	return best;
}

int HomeBar_tool(const HomeBar* b, int i) {
	if (i < 0 || i >= b->n)
		return -1;
	if (b->more > 0 && i == b->n - 1)
		return -1;
	return i;
}

// Place i shows tool i, and "+N" (when there is one) is the last place, standing for the tools from there on: a tool's
// place is its index clamped to the places.
int HomeBar_placeOf(const HomeBar* b, int tool) {
	if (b->n <= 0)
		return -1;
	if (tool < 0)
		return 0;
	return tool < b->n - 1 ? tool : b->n - 1;
}
