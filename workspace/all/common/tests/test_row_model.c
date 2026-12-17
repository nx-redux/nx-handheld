#include "../../nextui/row_model.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int near(float a, float b, float e) {
	return fabsf(a - b) <= e;
}

static void blur(void) {
	unsigned char a[9 * 9], t[9 * 9];
	memset(a, 0, sizeof(a));
	a[4 * 9 + 4] = 255;
	Row_boxBlurAlpha(a, t, 9, 9, 1, 1);
	assert(a[4 * 9 + 4] > 0 && a[4 * 9 + 4] < 255 && a[3 * 9 + 3] > 0 && a[0] == 0);
	int sum = 0;
	for (int i = 0; i < 81; i++)
		sum += a[i];
	assert(abs(sum - 255) <= 9); // mass roughly preserved (rounding)
}

// A collection name (the Grid's tile): its start size, shrunk in whole sp until its longest word fits, never below
// max(0.75 x the start, 1.25 x the count).
static void collections_name_size(void) {
	// the floor: max(0.75 x the start, 1.25 x the count)
	assert(near(Row_collNameFloor(28, 13.07f), 21, 1e-3f) && near(Row_collNameFloor(14.93f, 10), 12.5f, 1e-3f));
	assert(near(Row_collNameSp(20, 100, 120, 10), 20, 1e-4f));		 // fits at the start: the start itself
	assert(near(Row_collNameSp(14.5f, 150, 125, 8), 12, 1e-4f));	 // 14.5 -> 14 -> 13 -> 12 (150 x 12 / 14.5 = 124.1)
	assert(near(Row_collNameSp(20, 400, 100, 10), 15, 1e-4f));		 // never below 0.75 x the start
	assert(near(Row_collNameSp(16, 200, 160, 8), 12, 1e-4f));		 // 16 -> 15 -> 14 -> 13 (162.5 > 160) -> the 12 floor
	assert(near(Row_collNameSp(14.5f, 150, 125, 10), 12.5f, 1e-4f)); // 13 overflows; 12 < 1.25 x 10: the count's floor
	assert(near(Row_collNameSp(10, 400, 100, 10), 12.5f, 1e-4f));	 // a floor above the start still wins
}

// A Carousel slot's collection: the name's lines (trimmed to their glyphs: the last line one font height), then the
// gap, then the reserved count line, centred as one group.
static void collections_text(void) {
	assert(Row_lineStep(32, 1.15f) == 37 && Row_lineStep(38, 1.15f) == 44);
	// slot px, line step, the name font's height, gap px, count line px, then the 2-line and 1-line name/count tops
	const struct {
		int slot_h, step, fh, gap, count_h, y2, c2, y1, c1;
	} want[2] = {{171, 37, 43, 13, 31, 23, 116, 42, 98}, {213, 44, 51, 9, 26, 41, 145, 63, 123}};
	for (int s = 0; s < 2; s++) {
		int slot_h = want[s].slot_h, step = want[s].step, fh = want[s].fh, gap = want[s].gap;
		int count_h = want[s].count_h;
		RowCollText two = Row_collText(slot_h, 2, step, fh, gap, count_h);
		assert(two.name_y == want[s].y2 && two.count_y == want[s].c2 && two.name_h == step + fh);
		assert(two.count_y == two.name_y + two.name_h + gap);		   // the gap under the name's last glyph box
		assert(two.name_y >= 0 && two.name_y + two.block_h <= slot_h); // the group fits the slot
		// the glyphs land where a block of whole steps, its glyphs centred in each step, put them (± 1 px)
		assert(abs(two.name_y - ((slot_h - (2 * step + gap + count_h)) / 2 + (step - fh) / 2)) <= 1);
		RowCollText one = Row_collText(slot_h, 1, step, fh, gap, count_h);
		assert(one.name_y == want[s].y1 && one.count_y == want[s].c1 && one.name_h == fh);
		RowCollText three = Row_collText(slot_h, 3, step, fh, gap, count_h); // clamped to 2 lines
		assert(three.name_h == two.name_h && three.name_y == two.name_y);
		// centred as one group: the space above the name equals the space under the reserved count (± 1 px)
		int under = slot_h - (two.count_y + count_h);
		assert(abs(under - two.name_y) <= 1);
	}
}

int main(void) {
	blur();
	collections_name_size();
	collections_text();
	printf("test_row_model: ok\n");
	return 0;
}
