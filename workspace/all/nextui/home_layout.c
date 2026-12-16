// Home B2's geometry and D-pad (see home_layout.h). Pure, host-tested by common/tests/test_home_layout.c. The numbers
// are the mockup's (nx-mobile .local/main-menu-mockup/brick-home-stats.html, variant 3; the D-pad from
// nx-showcase.html's pressHome), in Brick px.

#include "home_layout.h"

#include <math.h>
#include <string.h>

static float minf(float a, float b) {
	return a < b ? a : b;
}

static HomeRect rect(float x, float y, float w, float h) {
	return (HomeRect){x, y, w, h};
}

static void addTop(HomeLayout* l, HomeTileKind kind, int ref, HomeRect r) {
	if (l->ntop < HOME_MAX_TOP)
		l->top[l->ntop++] = (HomeTile){kind, ref, r};
}

// The pins' rows from y: k a row, pw wide, games first..ngames−1; HOME_BOTTOM apart down, so a row resting HOME_BOTTOM
// over the hint bar keeps the next one under it (HOME_GAP across).
static void addRows(HomeLayout* l, float y, float pw, int first, int ngames) {
	for (int g = first; g < ngames && l->npins < HOME_MAX_PINS; g++) {
		int i = l->npins, r = i / l->k, c = i % l->k;
		l->pins[l->npins++] =
			(HomeTile){HOME_TILE_GAME, g, rect(HOME_EDGE + c * (pw + HOME_GAP), y + r * (l->pin_h + HOME_BOTTOM), pw, l->pin_h)};
	}
}

void HomeLayout_compute(float W, float H, float bar, int strip_lines, int ngames, HomeLayout* out) {
	HomeLayout_computeStrip(W, H, bar, strip_lines, 1.0f, ngames, out);
}

void HomeLayout_computeStrip(float W, float H, float bar, int strip_lines, float strip_k, int ngames, HomeLayout* out) {
	HomeLayout_computeStripText(W, H, bar, strip_lines, strip_k, 1.0f, ngames, out);
}

void HomeLayout_computeStripText(float W, float H, float bar, int strip_lines, float strip_k, float text_k, int ngames,
								 HomeLayout* out) {
	HomeLayoutOpts o = {strip_k, text_k, 0};
	HomeLayout_computeOpts(W, H, bar, strip_lines, &o, ngames, out);
}

void HomeLayout_computeOpts(float W, float H, float bar, int strip_lines, const HomeLayoutOpts* opts, int ngames,
							HomeLayout* out) {
	float strip_k = opts && opts->strip_k > 0 ? opts->strip_k : 1.0f;
	float text_k = opts && opts->text_k > 0 ? opts->text_k : 1.0f;
	int wide_cols = opts && opts->wide_pin_cols > 0 ? opts->wide_pin_cols : 4;
	memset(out, 0, sizeof(*out));
	HomeLayout* l = out;
	float L = HOME_EDGE, R = W - HOME_EDGE, bottom = H - bar - HOME_BOTTOM;
	// the tallest pins two rows of which fit the page scrolled to them: from where scrollFor rests a row's top
	// (HOME_BOTTOM under the tab row) down to the bottom, the two centred between the bars
	float pin_fit = (bottom - (bar + HOME_BOTTOM) - HOME_BOTTOM) / 2;
	if (ngames < 0)
		ngames = 0;
	l->wide = W >= 1.6f * H;
	l->strip_lines = strip_lines < 0 ? 0 : strip_lines > 2 ? 2
														   : strip_lines;
	// the strip: 27 px text from x 54, baselines 121 / 157 (two lines) or 124 (one) on the Brick (bar 84); the top
	// section from 187 / 155, or without a strip HOME_BOTTOM under the tab row (118), as far as the bottom is over the
	// hint bar: the page's two bars get the same space (27 until 2026-10-24, the bottom's 7 px more). The strip's own
	// offsets × strip_k (its text keeps one size)
	l->strip_x = L + 3;
	l->strip_right = R - 1;
	float sk = strip_k * text_k; // the strip's offsets grow with its text
	l->strip_base[0] = bar + (l->strip_lines == 2 ? 37 : 40) * sk;
	l->strip_base[1] = bar + 73 * sk;
	float y0 = bar + (l->strip_lines == 2 ? 103 * sk : l->strip_lines == 1 ? 71 * sk
																		   : HOME_BOTTOM);
	if (opts && opts->strip_base0 > 0 && l->strip_lines > 0) { // the strip in the top bar's row
		l->strip_base[0] = opts->strip_base0;
		l->strip_base[1] = opts->strip_base0 + 36 * sk;
		float below = l->strip_base[l->strip_lines - 1] + 30 * sk;
		y0 = below > bar + HOME_BOTTOM ? below : bar + HOME_BOTTOM;
	}
	l->top_y = y0;
	l->pin_h = HOME_PIN_H;
	l->k = l->wide ? wide_cols : 2;
	float page_bottom = bottom;

	// the top section down to the bottom: on a wide screen the first HOME_WIDE_COL_GAMES games a column flush right,
	// stacked; Continue the rest, from the left edge. The other games rows below it, past the screen's end (the page
	// scrolls to them): from the hint bar's top (HOME_BOTTOM under the top section), where Home's page clip ends, so none
	// of them peeks in under it; two rows fill the page scrolled to them
	int colgames = l->wide ? (ngames < HOME_WIDE_COL_GAMES ? ngames : HOME_WIDE_COL_GAMES) : 0;
	float h = H - bar - HOME_PAGE_BOTTOM - y0; // down to where the Grid's last row ends
	l->top_h = h;
	float x = R, gw = 0.4f * (R - L); // the column 40% of the content's width, Continue the larger share
	if (colgames > 0)
		x -= gw;
	addTop(l, HOME_TILE_CONTINUE, 0, rect(L, y0, (colgames > 0 ? x - HOME_GAP : x) - L, h));
	float gh = (h - (colgames - 1) * HOME_GAP) / (colgames > 0 ? colgames : 1);
	for (int g = 0; g < colgames; g++)
		addTop(l, HOME_TILE_GAME, g, rect(x, y0 + g * (gh + HOME_GAP), gw, gh));
	if (ngames > colgames) {
		l->pin_h = pin_fit;
		addRows(l, bottom + HOME_BOTTOM, (R - L - (l->k - 1) * HOME_GAP) / l->k, colgames, ngames);
	}
	if (l->npins > 0) {
		HomeRect last = l->pins[l->npins - 1].r;
		if (last.y + last.h > page_bottom)
			page_bottom = last.y + last.h;
	}
	l->page_h = page_bottom + HOME_BOTTOM + bar;
	if (l->page_h < H)
		l->page_h = H;
}

///////////////////////////////////////
// The D-pad

#define EPS 0.5f

// The nearest top tile on that side overlapping the current one across the move; ties to prev, else the top-left.
static int topMove(const HomeLayout* l, int cur, int prev, HomeDir dir) {
	if (cur < 0 || cur >= l->ntop)
		return -1;
	HomeRect c = l->top[cur].r;
	bool side = dir == HOME_DIR_LEFT || dir == HOME_DIR_RIGHT;
	float best = 0;
	int n = 0, cand[HOME_MAX_TOP];
	float dist[HOME_MAX_TOP];
	for (int i = 0; i < l->ntop; i++) {
		if (i == cur)
			continue;
		HomeRect t = l->top[i].r;
		float ov = side ? minf(c.y + c.h, t.y + t.h) - fmaxf(c.y, t.y) : minf(c.x + c.w, t.x + t.w) - fmaxf(c.x, t.x);
		float d = dir == HOME_DIR_RIGHT	 ? t.x - (c.x + c.w)
				  : dir == HOME_DIR_LEFT ? c.x - (t.x + t.w)
				  : dir == HOME_DIR_DOWN ? t.y - (c.y + c.h)
										 : c.y - (t.y + t.h);
		if (ov <= EPS || d <= -EPS)
			continue;
		if (n == 0 || d < best)
			best = d;
		cand[n] = i, dist[n] = d, n++;
	}
	int pick = -1;
	for (int j = 0; j < n; j++) {
		if (dist[j] >= best + EPS)
			continue;
		int i = cand[j];
		if (i == prev)
			return i;
		if (pick < 0 || l->top[i].r.y < l->top[pick].r.y ||
			(l->top[i].r.y == l->top[pick].r.y && l->top[i].r.x < l->top[pick].r.x))
			pick = i;
	}
	return pick;
}

// The first-row pin whose centre is nearest the tile's centre across.
static int rowUnder(const HomeLayout* l, HomeRect c) {
	float mid = c.x + c.w / 2;
	int best = 0;
	for (int j = 1; j < l->k && j < l->npins; j++) {
		HomeRect p = l->pins[j].r, b = l->pins[best].r;
		if (fabsf(p.x + p.w / 2 - mid) < fabsf(b.x + b.w / 2 - mid))
			best = j;
	}
	return best;
}

HomeMoveResult HomeLayout_move(const HomeLayout* l, HomeFocus* f, HomeDir dir) {
	*f = HomeLayout_clampFocus(l, *f);
	if (f->sec == HOME_SEC_PINS) {
		int k = l->k, n = l->npins, i = f->pin, c = i % k;
		switch (dir) {
		case HOME_DIR_LEFT:
			if (c == 0)
				return HOME_MOVE_EDGE_PREV;
			f->pin = i - 1;
			return HOME_MOVE_MOVED;
		case HOME_DIR_RIGHT:
			if (c == k - 1 || i + 1 >= n)
				return HOME_MOVE_EDGE_NEXT;
			f->pin = i + 1;
			return HOME_MOVE_MOVED;
		case HOME_DIR_DOWN:
			if (i + k < n)
				f->pin = i + k;
			else if (i / k < (n - 1) / k)
				f->pin = n - 1; // a shorter last row: its last pin
			else
				return HOME_MOVE_STAY; // the last row: nothing under it
			return HOME_MOVE_MOVED;
		case HOME_DIR_UP:
			if (i >= k)
				f->pin = i - k;
			else
				f->sec = HOME_SEC_TOP; // the top tile last on
			return HOME_MOVE_MOVED;
		}
		return HOME_MOVE_STAY;
	}
	int m = topMove(l, f->top, f->prev, dir);
	if (m >= 0) {
		f->prev = f->top;
		f->top = m;
		return HOME_MOVE_MOVED;
	}
	switch (dir) {
	case HOME_DIR_LEFT:
		return HOME_MOVE_EDGE_PREV;
	case HOME_DIR_RIGHT:
		return HOME_MOVE_EDGE_NEXT;
	case HOME_DIR_UP:
		return HOME_MOVE_STAY;
	case HOME_DIR_DOWN:
		if (l->npins <= 0)
			return HOME_MOVE_STAY; // nothing under the top section
		f->prev = f->top;
		f->sec = HOME_SEC_PINS;
		f->pin = rowUnder(l, l->top[f->top].r);
		return HOME_MOVE_MOVED;
	}
	return HOME_MOVE_STAY;
}

// Among tiles[0..n) those whose edge (top, or bottom with by_bottom) is at `edge`, the one whose centre is nearest x;
// a tie to the left one. -1 when none.
static int nearestAt(const HomeTile* tiles, int n, bool by_bottom, float edge, float x) {
	int best = -1;
	float best_d = 0, best_cx = 0;
	for (int i = 0; i < n; i++) {
		HomeRect r = tiles[i].r;
		if (fabsf((by_bottom ? r.y + r.h : r.y) - edge) > EPS)
			continue;
		float cx = r.x + r.w / 2, d = fabsf(cx - x);
		if (best < 0 || d < best_d - EPS || (fabsf(d - best_d) <= EPS && cx < best_cx))
			best = i, best_d = d, best_cx = cx;
	}
	return best;
}

HomeFocus HomeLayout_rowFocus(const HomeLayout* l, bool last, float x) {
	HomeFocus f = {HOME_SEC_TOP, 0, 0, -1};
	if (last && l->npins > 0) {
		float y = l->pins[0].r.y;
		for (int i = 1; i < l->npins; i++)
			y = fmaxf(y, l->pins[i].r.y);
		int p = nearestAt(l->pins, l->npins, false, y, x);
		f.sec = HOME_SEC_PINS;
		f.pin = p < 0 ? 0 : p;
		return f;
	}
	if (l->ntop <= 0)
		return f;
	float edge = last ? l->top[0].r.y + l->top[0].r.h : l->top[0].r.y;
	for (int i = 1; i < l->ntop; i++) {
		HomeRect r = l->top[i].r;
		edge = last ? fmaxf(edge, r.y + r.h) : minf(edge, r.y);
	}
	int t = nearestAt(l->top, l->ntop, last, edge, x);
	f.top = t < 0 ? 0 : t;
	return f;
}

HomeFocus HomeLayout_clampFocus(const HomeLayout* l, HomeFocus f) {
	if (f.top < 0)
		f.top = 0;
	if (f.top >= l->ntop)
		f.top = l->ntop > 0 ? l->ntop - 1 : 0;
	if (f.prev >= l->ntop)
		f.prev = -1;
	if (f.pin < 0)
		f.pin = 0;
	if (f.pin >= l->npins)
		f.pin = l->npins > 0 ? l->npins - 1 : 0;
	if (l->npins <= 0)
		f.sec = HOME_SEC_TOP;
	return f;
}

HomeRect HomeLayout_focusRect(const HomeLayout* l, HomeFocus f) {
	f = HomeLayout_clampFocus(l, f);
	if (f.sec == HOME_SEC_PINS)
		return l->pins[f.pin].r;
	return l->ntop > 0 ? l->top[f.top].r : rect(0, 0, 0, 0);
}

float HomeLayout_scrollFor(const HomeLayout* l, HomeFocus f, float H, float bar, float current) {
	float max = l->page_h - H;
	if (max < 0)
		max = 0;
	float s = current;
	if (HomeLayout_clampFocus(l, f).sec == HOME_SEC_TOP) {
		s = 0;
	} else {
		HomeRect r = HomeLayout_focusRect(l, f);
		// HOME_BOTTOM from either bar: scrolled further, the pin would sit closer to the tab row; scrolled less, its
		// bottom closer to the hint bar (a scrolled-to row lands where the rows rest)
		float lo = r.y - HOME_BOTTOM - bar;
		float hi = r.y + r.h + HOME_BOTTOM - (H - bar);
		if (s > lo)
			s = lo;
		if (s < hi)
			s = hi;
	}
	return s < 0 ? 0 : s > max ? max
							   : s;
}

void HomeLayout_captionBaselines(float sub_up, float title_up, float sub_px0, float sub_px, float* sub_out,
								 float* title_out) {
	float k = sub_px0 > 0 ? sub_px / sub_px0 : 1.0f;
	*sub_out = sub_up * k;
	*title_out = *sub_out + (title_up - sub_up) * k;
}
