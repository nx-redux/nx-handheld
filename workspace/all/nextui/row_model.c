// row_model.c — the collection name's sizing and line layout, and the shadow blur. SDL-free.
#include "row_model.h"
#include <math.h>

static float maxf(float a, float b) {
	return a > b ? a : b;
}

float Row_collNameFloor(float start_sp, float count_sp) {
	return maxf(ROW_COLL_NAME_FLOOR * start_sp, ROW_COLL_NAME_OVER_COUNT * count_sp);
}

float Row_collNameSp(float start_sp, float word_w, float avail, float count_sp) {
	float floor_sp = Row_collNameFloor(start_sp, count_sp);
	if (!(start_sp > 0) || !(avail > 0))
		return maxf(start_sp, floor_sp);
	// start_sp itself, then whole-sp steps (Tiles_fitWordsSp's sequence: no fractional font sizes below the start)
	for (float sp = start_sp; sp > floor_sp; sp = (sp == start_sp) ? ceilf(start_sp) - 1.0f : sp - 1.0f) {
		if (word_w * sp / start_sp <= avail)
			return sp;
	}
	return floor_sp;
}

int Row_lineStep(int font_px, float line) {
	return (int)floorf(font_px * line + 0.5f);
}

RowCollText Row_collText(int slot_h, int lines, int line_h, int font_h, int gap, int count_h) {
	lines = lines < 1 ? 1 : (lines > ROW_COLL_LINES ? ROW_COLL_LINES : lines);
	RowCollText t;
	t.name_h = (lines - 1) * line_h + font_h;
	t.block_h = t.name_h + gap + count_h;
	t.name_y = (slot_h - t.block_h) / 2;
	t.count_y = t.name_y + t.name_h + gap;
	return t;
}

// One running-sum box pass along a line of `len` samples spaced `stride` apart; zero outside the edges.
static void box_line(const unsigned char* src, unsigned char* dst, int len, int stride, int r) {
	int win = 2 * r + 1, sum = 0;
	for (int i = 0; i <= r && i < len; i++)
		sum += src[i * stride];
	for (int i = 0; i < len; i++) {
		dst[i * stride] = (unsigned char)((sum + win / 2) / win);
		int add = i + r + 1, sub = i - r;
		if (add < len)
			sum += src[add * stride];
		if (sub >= 0)
			sum -= src[sub * stride];
	}
}

void Row_boxBlurAlpha(unsigned char* a, unsigned char* tmp, int w, int h, int r, int passes) {
	if (!a || !tmp || w <= 0 || h <= 0 || r <= 0)
		return;
	for (int p = 0; p < passes; p++) {
		for (int y = 0; y < h; y++) // horizontal: a → tmp
			box_line(a + y * w, tmp + y * w, w, 1, r);
		for (int x = 0; x < w; x++) // vertical: tmp → a
			box_line(tmp + x, a + x, h, w, r);
	}
}
