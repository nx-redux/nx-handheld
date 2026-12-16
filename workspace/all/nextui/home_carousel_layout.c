// home_carousel_layout.c — Home's Carousel geometry and D-pad (home_carousel_layout.h). SDL-free.
#include "home_carousel_layout.h"

#include <math.h>
#include <string.h>

#include "row_model.h"

static float clampf(float v, float lo, float hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

void HomeCar_compute(float W, float H, float bar, int strip_lines, const HomeCarOpts* opts, int ngames,
					 HomeCarLayout* out) {
	memset(out, 0, sizeof(*out));
	HomeCarLayout* l = out;
	float strip_k = opts && opts->strip_k > 0 ? opts->strip_k : 1.0f;
	float text_k = opts && opts->text_k > 0 ? opts->text_k : 1.0f;
	float asc = opts && opts->strip_asc > 0 ? opts->strip_asc : 0.0f;
	float desc = opts && opts->strip_desc > 0 ? opts->strip_desc : 0.0f;
	float max_h = opts && opts->tile_max_h > 0 ? opts->tile_max_h : 0.0f;
	if (ngames < 0)
		ngames = 0;
	if (ngames > HOME_MAX_PINS)
		ngames = HOME_MAX_PINS;
	l->nitems = 1 + ngames;
	l->centre_x = W / 2;
	l->side_scale = HOMECAR_SIDE_SCALE;
	l->gap = opts && opts->row_gap > 0 ? opts->row_gap : 0.0f;

	// the strip: its lines Grid's step apart (home_layout.c: baselines 37 and 73 × strip_k × text_k), each centred across
	l->strip_lines = strip_lines < 0 ? 0 : strip_lines > 2 ? 2
														   : strip_lines;
	l->strip_left = HOME_EDGE + 3;
	l->strip_right = W - HOME_EDGE - 3;
	float step = 36 * strip_k * text_k;
	float strip_h = l->strip_lines > 0 ? asc + (l->strip_lines - 1) * step + desc : 0.0f;
	int nspaces = l->strip_lines > 0 ? 3 : 2;
	bool strip_fixed = opts && opts->strip_base0 > 0 && l->strip_lines > 0;

	float cw = W - 2 * HOME_EDGE; // the content's width

	// the tile: what the body leaves (the strip, the spaces at their least, the ring room above and under it), capped,
	// in the shape
	float tabs = opts && opts->tabs_bottom > 0 ? opts->tabs_bottom : bar;
	if (strip_fixed) { // the strip in the top bar's row: the body starts under it, two spaces
		l->strip_base[0] = opts->strip_base0;
		l->strip_base[1] = l->strip_base[0] + step;
		l->strip_top = l->strip_base[0] - asc;
		l->strip_bottom = l->strip_top + strip_h;
		if (l->strip_bottom > tabs)
			tabs = l->strip_bottom;
		strip_h = 0;
		nspaces = 2;
	}
	float body = H - bar - tabs;
	float h = body - strip_h - nspaces * HOMECAR_MARGIN - 2 * HOME_RING;
	if (max_h > 0 && h > max_h)
		h = max_h;
	if (h < HOMECAR_MIN_H)
		h = HOMECAR_MIN_H;
	float w = h * HOMECAR_SHAPE_W / HOMECAR_SHAPE_H;
	if (w > cw) {
		w = cw;
		h = w * HOMECAR_SHAPE_H / HOMECAR_SHAPE_W;
	}
	l->tile_w = w;
	l->tile_h = h;

	// the spaces share what's left
	float block = HOME_RING + h + HOME_RING;
	l->space = (body - strip_h - block) / nspaces;
	float y = tabs + l->space;
	if (l->strip_lines > 0 && !strip_fixed) {
		l->strip_top = y;
		l->strip_base[0] = y + asc;
		l->strip_base[1] = l->strip_base[0] + step;
		l->strip_bottom = y + strip_h;
		y = l->strip_bottom + l->space;
	}
	l->row_y = y + HOME_RING;
	l->row_cy = l->row_y + h / 2;

	// Pick a game alone: Grid's card (home_layout.c HomeLayout_computeOpts: its top section's top and strip baselines
	// from the bar, its bottom HOME_BOTTOM over the hint bar)
	if (opts && opts->no_continue && ngames == 0) {
		float sk = strip_k * text_k;
		float top = bar + (l->strip_lines == 2 ? 103 * sk : l->strip_lines == 1 ? 71 * sk
																				: 27);
		if (strip_fixed) // the strip in the top bar's row: the card under its last line, as Grid's top section
			top = fmaxf(l->strip_base[l->strip_lines - 1] + 30 * sk, bar + HOME_BOTTOM);
		float bottom = H - bar - HOME_BOTTOM;
		l->tile_w = cw;
		l->tile_h = bottom - top;
		l->row_y = top;
		l->row_cy = top + l->tile_h / 2;
		if (l->strip_lines > 0 && !strip_fixed) {
			l->strip_base[0] = bar + (l->strip_lines == 2 ? 37 : 40) * sk;
			l->strip_base[1] = bar + 73 * sk;
			l->strip_top = l->strip_base[0] - asc;
			l->strip_bottom = l->strip_base[l->strip_lines - 1] + desc;
		}
	}
}

HomeCarItem HomeCar_item(const HomeCarLayout* l, int i, float pos) {
	RowSizes s = {l->tile_w, l->tile_h, l->side_scale, l->gap, 1.0f};
	RowItem it = Row_item(&s, ROW_CAROUSEL, (float)i, pos);
	HomeCarItem out;
	float w = l->tile_w * it.scale, h = l->tile_h * it.scale;
	out.r = (HomeRect){l->centre_x + it.dx - w / 2, l->row_cy - h / 2, w, h};
	out.scale = it.scale;
	out.darken = Row_drainedDarken(i - pos); // every card a game (or Pick a game): no shade over the grey
	out.visible = it.visible && i >= 0 && i < l->nitems;
	return out;
}

HomeCarFocus HomeCar_clampFocus(const HomeCarLayout* l, HomeCarFocus f) {
	f.sel = (int)clampf((float)f.sel, 0, (float)(l->nitems > 0 ? l->nitems - 1 : 0));
	return f;
}

HomeMoveResult HomeCar_move(const HomeCarLayout* l, HomeCarFocus* f, HomeDir dir) {
	*f = HomeCar_clampFocus(l, *f);
	switch (dir) {
	case HOME_DIR_LEFT:
		if (f->sel > 0) {
			f->sel--;
			return HOME_MOVE_MOVED;
		}
		return HOME_MOVE_EDGE_PREV;
	case HOME_DIR_RIGHT:
		if (f->sel < l->nitems - 1) {
			f->sel++;
			return HOME_MOVE_MOVED;
		}
		return HOME_MOVE_EDGE_NEXT;
	case HOME_DIR_UP:
	case HOME_DIR_DOWN:
		return HOME_MOVE_STAY; // nothing above or under the row
	}
	return HOME_MOVE_STAY;
}
