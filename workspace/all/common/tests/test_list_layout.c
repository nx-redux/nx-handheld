// Host unit test for ui_list_layout.h (pure, no SDL). Run via run_tests.sh (AddressSanitizer build).
#include <assert.h>
#include <stdio.h>
#include "../ui_list_layout.h"

// The two screens (measured with font1.ttf, the page title at NX_SP(16) bold):
//   Brick 1024x768 at 3x: title 41 px, height 55, ascent 43, in an 84 px strip -> letters' bottom (baseline) 57;
//                         hint bar 84 px, icons SCALE1(6) below its top -> 768 - 84 + 18 = 702.
//   SPS 1280x720 at 2x:   title 27 px, height 36, ascent 29, in a 56 px strip -> baseline 39;
//                         hint icons at 720 - 56 + 12 = 676.
#define BRICK_TOP 57
#define BRICK_BOTTOM 702
#define SPS_TOP 39
#define SPS_BOTTOM 676

static void check_invariants(UIListBlock b, int avail_top, int avail_bottom, int row_h) {
	assert(b.rows >= 0);
	assert(b.strip == row_h / 2);
	int block_top = b.top - b.strip;
	int block_bottom = b.top + b.rows * row_h + b.strip;
	// inside the available band
	assert(block_top >= avail_top);
	assert(block_bottom <= avail_bottom);
	// centred: the two gaps differ by at most a pixel
	int gap_top = block_top - avail_top;
	int gap_bottom = avail_bottom - block_bottom;
	assert(gap_top - gap_bottom <= 1 && gap_bottom - gap_top <= 1);
	// equal strips (where the arrows sat; the fades replaced them): above the first row as below the last
	assert(b.top - b.up_y == b.down_y - (b.top + b.rows * row_h));
	assert(b.up_y - block_top == b.strip - b.strip / 2);
}

static void test_equal_strips_and_centring(void) {
	UIListBlock b = UI_listBlock(100, 500, 40, 0);
	// 400 px: 9 rows (360) + 2 x 20 strips = 400 exactly
	assert(b.rows == 9);
	assert(b.strip == 20);
	assert(b.top == 120);
	assert(b.up_y == 110);
	assert(b.down_y == 120 + 360 + 10);
	check_invariants(b, 100, 500, 40);
}

static void test_whole_rows_only(void) {
	// 439 px: 9 rows + strips = 400 leaves 39 (a tenth row needs 40): still 9, slack split 19 / 20
	UIListBlock b = UI_listBlock(100, 539, 40, 0);
	assert(b.rows == 9);
	assert(b.top == 100 + 19 + 20);
	check_invariants(b, 100, 539, 40);
}

static void test_rows_wanted_caps(void) {
	UIListBlock b = UI_listBlock(100, 500, 40, 4);
	assert(b.rows == 4);
	// block 4 x 40 + 40 = 200 in 400: centred at 200
	assert(b.top == 100 + 100 + 20);
	check_invariants(b, 100, 500, 40);
	// asking for more than fits gives what fits
	b = UI_listBlock(100, 500, 40, 50);
	assert(b.rows == 9);
}

static void test_degenerate(void) {
	UIListBlock b = UI_listBlock(100, 120, 40, 0); // band smaller than the strips
	assert(b.rows == 0);
	b = UI_listBlock(100, 500, 0, 0); // no row height
	assert(b.rows == 0);
	b = UI_listBlock(500, 100, 40, 0); // inverted band
	assert(b.rows == 0);
}

static void test_custom_strip(void) {
	// detail pages: 16 dp strips (NX_DP(16) = 34 at 3x)
	UIListBlock b = UI_listBlockStrip(BRICK_TOP, BRICK_BOTTOM, 90, 0, 34);
	assert(b.strip == 34);
	assert(b.rows == 6); // 645 - 68 = 577 -> 6 x 90
	assert(b.top - b.up_y == b.down_y - (b.top + b.rows * 90));
}

// The standard pill list (UI_calcListLayout): rows SCALE1(PILL_SIZE).
static void test_pill_list_vectors(void) {
	// Brick 3x: 90 px rows. 645 px: 6 rows (540) + 90 = 630, slack 15 (7 above, 8 below).
	UIListBlock b = UI_listBlock(BRICK_TOP, BRICK_BOTTOM, 90, 0);
	assert(b.rows == 6);
	assert(b.top == BRICK_TOP + 7 + 45);
	assert(b.up_y == b.top - 22);
	assert(b.down_y == b.top + 540 + 22);
	check_invariants(b, BRICK_TOP, BRICK_BOTTOM, 90);
	// SPS 2x: 60 px rows. 637 px: 9 rows (540) + 60 = 600, slack 37 (18 above).
	b = UI_listBlock(SPS_TOP, SPS_BOTTOM, 60, 0);
	assert(b.rows == 9);
	assert(b.top == SPS_TOP + 18 + 30);
	check_invariants(b, SPS_TOP, SPS_BOTTOM, 60);
}

// The description area under a settings page: desc_rows - 0.5 rows (none without descriptions).
static void test_settings_desc_height(void) {
	assert(UI_settingsDescHeight(67, 2) == 100);
	assert(UI_settingsDescHeight(45, 2) == 67);
	assert(UI_settingsDescHeight(67, 1) == 0);
	assert(UI_settingsDescHeight(0, 2) == 0);
}

// Options pages (LIST-LAYOUT §10.2 addition / spec "Options pages"): rows 0.75 x the pill list pitch; titled -> the
// first row a title gap (the old arrow strip's height: SCALE1(6) + 2 x 2 dp) under the band's top, fits or scrolls;
// no strips (scroll fades instead), so the rows run to the band's bottom; untitled -> the first row on the pill
// list's first row (its top gutter).
static void test_options_row_and_gap(void) {
	assert(UI_optionsRowHeight(90) == 67);	 // Brick 3x
	assert(UI_optionsRowHeight(60) == 45);	 // SPS 2x
	assert(UI_optionsTitleGap(18, 4) == 26); // 3x: SCALE1(6) + 2 x NX_DP(2)
	assert(UI_optionsTitleGap(12, 3) == 18); // 2x
}

// A titled options block: the first row the gap under the band's top, the rows inside the band, no strips.
static void check_options_top(UIListBlock b, int avail_top, int avail_bottom, int row_h, int gap) {
	assert(b.top == avail_top + gap);
	assert(b.strip == 0);
	assert(b.top + b.rows * row_h <= avail_bottom);
	assert(b.up_y == b.top && b.down_y == b.top + b.rows * row_h);
}

static void test_options_titled_fits(void) {
	// Brick 3x, no description: 645 - 26 = 619 px holds 9 rows of 67; a 5-row page sits at the top, its first row
	// the gap (26) under the band's top, where a scrolling page's first row is
	UIListBlock b = UI_optionsBlock(BRICK_TOP, BRICK_BOTTOM, 67, 5, 26, -1);
	assert(b.rows == 5);
	check_options_top(b, BRICK_TOP, BRICK_BOTTOM, 67, 26);
	// exactly as many as fit
	b = UI_optionsBlock(BRICK_TOP, BRICK_BOTTOM, 67, 9, 26, -1);
	assert(b.rows == 9);
	check_options_top(b, BRICK_TOP, BRICK_BOTTOM, 67, 26);
}

static void test_options_titled_scrolls(void) {
	// Brick 3x, no description, 20 items: 645 - 26 = 619 -> 9 rows (8 when a 26 px bottom strip was reserved too:
	// the strip's room is a row)
	UIListBlock b = UI_optionsBlock(BRICK_TOP, BRICK_BOTTOM, 67, 20, 26, -1);
	assert(b.rows == 9);
	check_options_top(b, BRICK_TOP, BRICK_BOTTOM, 67, 26);
	// Brick with descriptions (1.5 rows = 100 px): 545 - 26 = 519 -> 7 (was 7)
	b = UI_optionsBlock(BRICK_TOP, BRICK_BOTTOM - 100, 67, 20, 26, -1);
	assert(b.rows == 7);
	check_options_top(b, BRICK_TOP, BRICK_BOTTOM - 100, 67, 26);
	// SPS 2x, no description: 637 - 18 = 619 -> 13 rows of 45 (was 13: 601)
	b = UI_optionsBlock(SPS_TOP, SPS_BOTTOM, 45, 30, 18, -1);
	assert(b.rows == 13);
	check_options_top(b, SPS_TOP, SPS_BOTTOM, 45, 18);
	// SPS with descriptions (67 px): 570 - 18 = 552 -> 12 (was 11: 534)
	b = UI_optionsBlock(SPS_TOP, SPS_BOTTOM - 67, 45, 30, 18, -1);
	assert(b.rows == 12);
	check_options_top(b, SPS_TOP, SPS_BOTTOM - 67, 45, 18);
}

static void test_options_untitled(void) {
	// the first row on the pill list's first row (Brick 109), top-anchored; the title gap doesn't apply
	UIListBlock b = UI_optionsBlock(BRICK_TOP, BRICK_BOTTOM, 67, 4, 26, 109);
	assert(b.top == 109 && b.rows == 4 && b.strip == 0);
	b = UI_optionsBlock(BRICK_TOP, BRICK_BOTTOM, 67, 20, 26, 109);
	assert(b.top == 109 && b.strip == 0);
	assert(b.rows == 8); // (702 - 109) / 67
}

// An options page's scroll: keep-clear, then the group labels directly over the selected row come into view, as far
// as the row stays a row clear of the bottom fade (or in view at the list's end / on a 1-2 row page).
static void test_options_scroll(void) {
	// 20 rows, 7 a page. No labels: plain keep-clear
	assert(UI_optionsScroll(6, 0, 7, 20, 0) == 1);
	// scrolling up onto a group's first row (label at 7): the label comes along (keep-clear already shows it)
	assert(UI_optionsScroll(8, 8, 7, 20, 1) == 7);
	// two stacked labels (6, 7): both come along, the row two below the top
	assert(UI_optionsScroll(8, 8, 7, 20, 2) == 6);
	// seven labels (1..7) over row 8: only as many as keep row 8 a row clear of the bottom (row 5 of 7)
	assert(UI_optionsScroll(8, 8, 7, 20, 7) == 3);
	// wrapping up to the first selectable row (label at 0): the page's top
	assert(UI_optionsScroll(1, 13, 7, 20, 1) == 0);
	// the list's last row (no fade below): labels may fill the page above it, the row on the bottom edge
	assert(UI_optionsScroll(19, 13, 7, 20, 7) == 13);
	assert(UI_optionsScroll(10, 10, 7, 11, 6) == 4); // 11 rows: max scroll 4, labels 4..9 -> top 4
	// a 2-row page: the old rule (label and row both in view)
	assert(UI_optionsScroll(5, 5, 2, 20, 1) == 4);
	// a page that fits: always the top
	assert(UI_optionsScroll(4, 0, 7, 5, 1) == 0);
}

// The scroll that keeps the selection in view and, from 3 rows a page, one row clear of an edge with rows beyond it
// (where a scroll fade shows); at the list's ends the row may sit on the edge.
static void test_scroll_keep_clear(void) {
	// 20 rows, 7 a page
	assert(UI_scrollKeepClear(0, 0, 7, 20) == 0);	// top: no fade above, row may sit at the edge
	assert(UI_scrollKeepClear(6, 0, 7, 20) == 1);	// last visible row with rows below: one row clear
	assert(UI_scrollKeepClear(5, 0, 7, 20) == 0);	// already one clear
	assert(UI_scrollKeepClear(19, 0, 7, 20) == 13); // the end: last row at the edge
	assert(UI_scrollKeepClear(5, 5, 7, 20) == 4);	// first visible with rows above: one clear
	assert(UI_scrollKeepClear(1, 5, 7, 20) == 0);	// near the top: clamps at 0
	assert(UI_scrollKeepClear(3, 0, 2, 20) == 2);	// tiny page: plain keep-in-view
	assert(UI_scrollKeepClear(2, 0, 7, 3) == 0);	// fits: always 0
	// the next-to-last row: the last row is the one clear below, the window ends on the list's end
	assert(UI_scrollKeepClear(18, 0, 7, 20) == 13);
	// a stale scroll past the end is clamped
	assert(UI_scrollKeepClear(10, 30, 7, 20) == 9);
	// in the middle with room either side: unchanged
	assert(UI_scrollKeepClear(10, 7, 7, 20) == 7);
}

// Rich rows (LIST-LAYOUT §10.2/§10.6): title = secondary (0.8 x label) capped at row / 2.16, second line =
// caption (0.64 x label), line boxes 1.2 x the size, the pair centred in the row.
static void test_rich_row_text(void) {
	// Brick 3x: label SCALE1(16) = 48 px; row 129 (fitted)
	UIRichRowText t = UI_richRowText(129, 48);
	assert(t.title_px == 38);  // 0.8 x 48 = 38.4; cap 129 / 2.16 = 59.7
	assert(t.second_px == 30); // 0.8 x 38 = 30.4
	assert(t.title_box == 46); // 1.2 x 38 = 45.6
	assert(t.second_box == 36);
	assert(t.title_top + t.title_box == t.second_top);
	int below = 129 - (t.second_top + t.second_box);
	assert(t.title_top == below || t.title_top + 1 == below);
	// a short row caps the title
	t = UI_richRowText(40, 48);
	assert(t.title_px == 18);  // 40 / 2.16 = 18.5
	assert(t.second_px == 14); // 0.8 x the capped title
	assert(t.title_box + t.second_box <= 40 + 1);
}

// Rich lists round their row count to the nearest whole number of nominal rows and stretch or shrink the rows to
// fill the band (§10.6: the pitch is "rounded to whole rows"), so the half-row strips don't cost a 1.5x row.
static void test_fit_row_height(void) {
	// Brick 3x: nominal 135 (1.5 x 90), 645 px band: 645 / 135 = 4.78 -> 5 pitches = 4 rows + the strips
	int h = UI_listFitRowHeight(BRICK_BOTTOM - BRICK_TOP, 135);
	assert(h == 129);
	UIListBlock b = UI_listBlock(BRICK_TOP, BRICK_BOTTOM, h, 0);
	assert(b.rows == 4);
	check_invariants(b, BRICK_TOP, BRICK_BOTTOM, h);
	// SPS 2x: nominal 90, 637 px: 7.08 -> 7 pitches = 6 rows, 91 px
	h = UI_listFitRowHeight(SPS_BOTTOM - SPS_TOP, 90);
	assert(h == 91);
	b = UI_listBlock(SPS_TOP, SPS_BOTTOM, h, 0);
	assert(b.rows == 6);
	check_invariants(b, SPS_TOP, SPS_BOTTOM, h);
	// at least one row; degenerate input returns the nominal height
	assert(UI_listFitRowHeight(100, 135) == 50);
	assert(UI_listFitRowHeight(0, 135) == 135);
	assert(UI_listFitRowHeight(500, 0) == 0);
}

// Achievement detail page (§10.6): the badge takes the height left over, 40..96 dp.
static void test_detail_badge(void) {
	// plenty of room: capped at max
	assert(UI_detailBadgeSize(1000, 300, 86, 206) == 206);
	// some room: the remainder
	assert(UI_detailBadgeSize(400, 300, 86, 206) == 100);
	assert(UI_detailBadgeSize(500, 300, 86, 206) == 200);
	// too little: min (the page scrolls)
	assert(UI_detailBadgeSize(320, 300, 86, 206) == 86);
}

// A main list tuned to a row count: rows of at most `pitch` px, short enough that `rows` of them plus the two half-row
// strips fill the band; 0 rows keeps the pitch (as many as fit).
static void test_main_list_row_height(void) {
	assert(UI_mainListRowHeight(630, 90, 0) == 90);		 // untuned: the pitch
	assert(UI_mainListRowHeight(630, 90, 7) == 630 / 8); // 78: 7 rows + 1 row of strips
	UIListBlock b = UI_listBlock(50, 680, UI_mainListRowHeight(630, 90, 7), 0);
	assert(b.rows == 7);
	assert(UI_mainListRowHeight(900, 90, 7) == 90); // room to spare: never taller than the pitch
	assert(UI_mainListRowHeight(0, 90, 7) == 90);	// no band: the pitch
}

int main(void) {
	test_main_list_row_height();
	test_equal_strips_and_centring();
	test_whole_rows_only();
	test_rows_wanted_caps();
	test_degenerate();
	test_custom_strip();
	test_pill_list_vectors();
	test_settings_desc_height();
	test_fit_row_height();
	test_options_row_and_gap();
	test_options_titled_fits();
	test_options_titled_scrolls();
	test_options_untitled();
	test_options_scroll();
	test_scroll_keep_clear();
	test_rich_row_text();
	test_detail_badge();
	printf("test_list_layout: all passed\n");
	return 0;
}
