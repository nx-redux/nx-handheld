// Every Minimal page's band and names on the frame: one line a name at one pitch, the selection's line a third of the
// way down the band, the distance ladder that fades the outlined names toward its edges, the selected name's fill and
// grow (the names under it make room, so the gap below it matches the others), and the tag's place after a name. The
// positions are floats so a glide through fractional positions moves every name continuously. Pure, host-tested.

#include "minimal_body.h"

#include <math.h>

static float clampf(float v, float lo, float hi) {
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}
static int px(float dp, float px_per_dp) {
	return (int)(dp * px_per_dp + 0.5f);
}

void MinBody_compute(int screen_w, int screen_h, float px_per_dp, float name_dp, int top_row, int bottom_row,
					 MinBody* out) {
	MinBody b;
	int empty_edge = px(NX_EMPTY_ROW_EDGE_DP, px_per_dp);
	b.top = top_row > 0 ? top_row : empty_edge;
	b.bottom = bottom_row > 0 ? screen_h - bottom_row : screen_h - empty_edge;
	b.x = px(NX_EDGE_DP, px_per_dp);
	// narrower by the grow, so the selected name grown from its left still ends on the side margin
	b.row_w = (int)((screen_w - 2 * b.x) / MINBODY_GROW);
	b.name_px = px(name_dp, px_per_dp);
	b.grown_px = (int)lroundf(b.name_px * MINBODY_GROW);
	b.pitch = px(name_dp + MINBODY_PITCH_EXTRA_DP, px_per_dp);
	b.fade = px(LISTBODY_FADE_DP, px_per_dp);
	b.line = MinBody_anchor(b.top, b.bottom, b.pitch / 2.0f);
	b.reach_up = MinBody_reach(b.line - b.top, b.pitch);
	b.reach_down = MinBody_reach(b.bottom - b.line, b.pitch);
	b.exponent = MinBody_exponent(b.pitch > 0 ? (b.bottom - b.line) / b.pitch : 0);
	*out = b;
}

float MinBody_anchor(float top, float bottom, float half_pitch) {
	// a short band's line still keeps its whole row under the top
	return fmaxf(top + MINBODY_ANCHOR_SHARE * (bottom - top), top + half_pitch);
}

float MinBody_outlineAlpha(float d, float reach, float exponent) {
	if (reach <= 0)
		return 0;
	float t = clampf(fabsf(d) / reach, 0, 1);
	return MINBODY_FLOOR + (MINBODY_CEILING - MINBODY_FLOOR) * powf(1 - t, exponent);
}

float MinBody_exponent(float rows_below) {
	return clampf(rows_below / MINBODY_ROWS_PER_STEP, MINBODY_MIN_EXP, MINBODY_MAX_EXP);
}

float MinBody_reach(float line_to_edge, float pitch) {
	// half a row past the edge, so the last name before it still sits above the floor
	return line_to_edge + pitch / 2;
}

float MinBody_fill(int i, float pos, bool lit) {
	return lit ? clampf(1 - fabsf(i - pos), 0, 1) : 0;
}

float MinBody_scale(int i, float pos, bool lit) {
	return 1 + (MINBODY_GROW - 1) * MinBody_fill(i, pos, lit);
}

float MinBody_nameY(const MinBody* b, int i, float pos, bool lit) {
	float y = b->line - b->pitch / 2.0f + (i - pos) * b->pitch;
	// only the names the position lies between fill, so only their grow pushes the names after them down; a position
	// pulled past the first name has no row before it to grow
	int lo = (int)floorf(pos), hi = (int)ceilf(pos);
	if (lo < 0)
		lo = 0;
	for (int j = lo; j <= hi && j < i; j++)
		y += b->pitch * (MINBODY_GROW - 1) * MinBody_fill(j, pos, lit);
	return y;
}

float MinBody_alpha(const MinBody* b, int i, float pos, bool lit) {
	float d = MinBody_nameY(b, i, pos, lit) + b->pitch / 2.0f - b->line;
	float ladder = MinBody_outlineAlpha(d, d < 0 ? b->reach_up : b->reach_down, b->exponent);
	return ladder + (1 - ladder) * MinBody_fill(i, pos, lit);
}

void MinBody_window(const MinBody* b, float pos, int count, int* first, int* end) {
	if (count <= 0 || b->pitch <= 0) {
		*first = *end = 0;
		return;
	}
	int f = (int)floorf(pos - (b->line - b->top) / b->pitch - 0.5f);
	int e = (int)ceilf(pos + (b->bottom - b->line) / b->pitch + 0.5f) + 1;
	*first = f < 0 ? 0 : f;
	*end = e > count ? count : e;
	if (*first > *end)
		*first = *end;
}

bool MinBody_moreAbove(const MinBody* b, float pos, bool lit) {
	return MinBody_nameY(b, 0, pos, lit) < b->top - 0.5f;
}

bool MinBody_moreBelow(const MinBody* b, int count, float pos, bool lit) {
	return count > 0 && MinBody_nameY(b, count - 1, pos, lit) + b->pitch > b->bottom + 0.5f;
}

int MinBody_nameRoom(const MinBody* b, int tag_room) {
	// a tag wider than the row takes it all: the tag shows alone rather than the name being cut to less than nothing
	int room = b->row_w - tag_room;
	return room > 0 ? room : 0;
}

MinBodyTag MinBody_tag(float px_per_dp, int text_w) {
	MinBodyTag t;
	t.text_px = px(MINBODY_TAG_TEXT_DP, px_per_dp);
	t.pad_x = px(MINBODY_TAG_PAD_X_DP, px_per_dp);
	t.pad_y = px(MINBODY_TAG_PAD_Y_DP, px_per_dp);
	t.ring = px(MINBODY_TAG_RING_DP, px_per_dp);
	if (t.ring < 1)
		t.ring = 1;
	t.gap = px(MINBODY_TAG_GAP_DP, px_per_dp);
	t.w = text_w + 2 * t.pad_x;
	t.h = px(MINBODY_TAG_LINE_DP, px_per_dp) + 2 * t.pad_y;
	return t;
}

void MinBody_tagAt(int x, float y, float scale, int name_w, int ascent, int name_px, const MinBodyTag* t, int* tx,
				   int* ty) {
	// the name grows from its top left, so the tag's offsets from there grow with it; its box does not
	*tx = x + (int)lroundf(scale * (name_w + t->gap));
	*ty = (int)lroundf(y + scale * (ascent - MINBODY_X_HEIGHT / 2 * name_px)) - t->h / 2;
}
