#include "../../nextui/infoband_layout.h"
#include "ui_hintbar_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void brick_3x(void) { // 768 px tall, bar 84, rows 90 px, text 36 px, dp2 = 4, dp12 = 26
	InfoBandLayout l = InfoBand_layout(768, 84, 90, 90, 36, 4, 26);
	assert(l.band_bottom == 684);
	assert(l.text_top == 684 - 4 - 36);
	assert(l.band_top == l.text_top - 26);
	assert(l.rows == (l.text_top - 90) / 90); // 6
	assert(l.list_top == 90);
}

// NX_DP / SCALE1 at a given FIXED_SCALE (defines.h), so the vectors below follow the real rounding.
#define DP(x, s) ((int)((x) * (s) * 30.0f / 42.0f + 0.5f))
#define BAR(s) ((16 + 6 * 2) * (s))		// the hint bar and the tab row: SCALE1(BUTTON_SIZE + BUTTON_MARGIN * 2)
#define GLYPH_TOP(s) (BAR(s) - 6 * (s)) // the hint glyphs' top, from the screen bottom (UI_buttonHintIconTop)

#define DISC(s) DP(14.0f, s)									  // a hint's disc: NX_DP(HINT_DISC_DP)
#define INK_TOP(s) InfoBand_hintInkTop(BAR(s), 16 * (s), DISC(s)) // the real helper, as gamelist.c calls it

// nxListFit: n = max(2, floor(slot / (0.95 * pitch))), rows of floor(slot / n) whole px, the leftover below the last
// row. A row shrinks by up to 5% rather than lose a row to a pixel-level shortfall, and grows as needed otherwise.
static void list_fit(void) {
	int row = 0;
	assert(InfoBand_listFit(535, 90, &row) == 6 && row == 89);	// 535 / 85.5 = 6.26: 6 rows, 1 px left (was 5)
	assert(InfoBand_listFit(561, 90, &row) == 6 && row == 93);	// 6.56: 6, 3 px left
	assert(InfoBand_listFit(565, 60, &row) == 9 && row == 62);	// 565 / 57 = 9.91: 9, 7 px left
	assert(InfoBand_listFit(582, 60, &row) == 10 && row == 58); // 10.21: 10, 2 px left (was 9)
	assert(InfoBand_listFit(540, 90, &row) == 6 && row == 90);	// an exact fit keeps the pitch
	// the 5% boundary: exactly 0.95 pitch per row still fits, one px less drops the row
	assert(InfoBand_listFit(342, 60, &row) == 6 && row == 57); // 6 x 57 = 6 x 0.95 x 60
	assert(InfoBand_listFit(341, 60, &row) == 5 && row == 68);
	assert(InfoBand_listFit(513, 90, &row) == 6 && row == 85); // 6 x 85.5 = 513: rows of 85 px, 3 px left
	assert(InfoBand_listFit(512, 90, &row) == 5 && row == 102);
	assert(InfoBand_listFit(100, 90, &row) == 2 && row == 50); // at least 2, even when they shrink further
	assert(InfoBand_listFit(0, 90, &row) == 2 && row == 0);
	for (int slot = 120; slot <= 800; slot++)
		for (int pitch = 40; pitch <= 100; pitch += 10) {
			int n = InfoBand_listFit(slot, pitch, &row);
			assert(n >= 2 && n * row <= slot && slot - n * row < n); // whole px, never past the slot, under n left
			if (slot * 20 >= 2 * pitch * 19) {
				assert(row * 20 >= pitch * 19 - 20);	  // never more than 5% (and the floor's px) short of the pitch
				assert((n + 1) * pitch * 19 > slot * 20); // and one more row would shrink them past 5%
			}
		}
}

// The band's bottom reaches into the bar only down to the glyphs' ink: min(12 dp, ink top).
static void overlap_from_ink_top(void) {
	// the ink top is the bar's padding over its centred BUTTON_SIZE slot, plus the disc's centring in the slot
	// one centring for the bar's slot (UI_hintBarIconOffset): the ink top and UI_buttonHintIconTop agree by construction
	assert(UI_hintBarIconOffset(BAR(3), 16 * 3) == BAR(3) - GLYPH_TOP(3));
	assert(UI_hintBarIconOffset(BAR(2), 16 * 2) == BAR(2) - GLYPH_TOP(2));
	assert(InfoBand_hintInkTop(84, 48, 48) == 18 && InfoBand_hintInkTop(56, 32, 32) == 12); // a slot-tall glyph: the slot's top
	assert(InfoBand_hintInkTop(84, 48, 29) == 18 + 9 && InfoBand_hintInkTop(84, 48, 30) == 18 + 9);
	// the three devices' discs (NX_DP(14)): 30, 25 and 23 px in slots of 48, 40 and 36
	assert(DISC(3) == 30 && DISC(2.5f) == 25 && DISC(2.25f) == 23);
	assert(INK_TOP(3) == 27 && InfoBand_overlap(DP(12, 3), INK_TOP(3)) == 26);			   // Brick: ink 27 px > 12 dp (26 px)
	assert(INK_TOP(2.5f) == 22 && InfoBand_overlap(DP(12, 2.5f), INK_TOP(2.5f)) == 21);	   // Brick Pro: 22 > 12 dp (21)
	assert(INK_TOP(2.25f) == 19 && InfoBand_overlap(DP(12, 2.25f), INK_TOP(2.25f)) == 19); // Smart Pro S: 19 = 12 dp (19)
	assert(INK_TOP(2) == 18 && InfoBand_overlap(DP(12, 2), INK_TOP(2)) == 17);			   // at 2x: 18 > 12 dp (17)
	assert(InfoBand_overlap(26, 40) == 26);												   // a deep bar: the 12 dp cap
	assert(InfoBand_overlap(26, -3) == 0);
}

// One List screen of the fixed band (list_top: where its rows start, e.g. 12 dp under a tab row or under a header): a
// 26 dp band (18 dp line, 4 dp each side) its bottom min(12 dp, ink top) inside the hint bar, whole px rows above it.
// `rows_before` is the former count: whole PILL_SIZE rows down to a band whose bottom sat a flat 12 dp inside the bar.
static InfoBandLayout list_screen(const char* what, int screen_h, int s, int list_top, int rows_before, int rows_after,
								  int row_after) {
	int bar = BAR(s), pitch = 30 * s; // SCALE1(PILL_SIZE)
	int overlap = InfoBand_overlap(DP(12, s), INK_TOP(s));
	InfoBandLayout l = InfoBand_fixedLayout(screen_h, bar, list_top, pitch, DP(18, s), DP(4, s), overlap);
	assert(l.list_top == list_top);
	assert(l.fill_bottom == screen_h - bar);						// the 80% fill covers only the part above the bar
	assert(l.band_bottom == screen_h - bar + overlap);				// the band reaches into the bar to the ink top
	assert(l.band_bottom - l.band_top == DP(18, s) + 2 * DP(4, s)); // 26 dp tall
	assert(l.text_top == l.band_top + DP(4, s) && l.text_h == DP(18, s));
	assert(l.band_bottom <= screen_h - bar + INK_TOP(s)); // never past the discs' ink
	// whole px rows filling the slot down to the band's top, the leftover (under one px per row) below the last
	int slot = l.band_top - l.list_top;
	assert(l.rows >= 2 && l.rows == slot * 20 / (pitch * 19));
	assert(l.row_h == slot / l.rows && l.list_top + l.rows * l.row_h <= l.band_top);
	assert(slot - l.rows * l.row_h < l.rows);
	assert(l.rows == rows_after && l.row_h == row_after);
	// before: PILL_SIZE rows down to a band 12 dp inside the bar
	int old_top = screen_h - bar + DP(12, s) - (DP(18, s) + 2 * DP(4, s));
	assert((old_top - list_top) / pitch == rows_before);
	printf("  %dpx tall at %dx, %s: rows %d -> %d (row %d -> %d px, list %d..%d + %d px left, band %d..%d, fill to "
		   "%d, overlap %d)\n",
		   screen_h, s, what, rows_before, l.rows, pitch, l.row_h, l.list_top, l.list_top + l.rows * l.row_h,
		   slot - l.rows * l.row_h, l.band_top, l.band_bottom, l.fill_bottom, overlap);
	return l;
}

static void list_screens(void) {
	// Brick 1024x768 at 3x: bar 84, ink 27, band 653..710 (text 662..701, the 12 dp cap: discs from 711)
	InfoBandLayout bm = list_screen("main menu", 768, 3, BAR(3) + DP(12, 3), 6, 6, 90); // slot 543: 6.35 at 95%
	assert(bm.band_top == 653 && bm.band_bottom == 710 && bm.text_top == 662 && bm.list_top == 110);
	InfoBandLayout bg = list_screen("game list", 768, 3, BAR(3), 6, 6, 94); // slot 569
	assert(bg.band_top == 653 && bg.list_top == 84);
	// 1280x720 at 2x: bar 56, ink 18, band 643..681 (text 649..675, the 12 dp cap: discs from 682)
	InfoBandLayout sm = list_screen("main menu", 720, 2, BAR(2) + DP(12, 2), 9, 10, 57); // slot 570: 10.0 at 95%
	assert(sm.band_top == 643 && sm.band_bottom == 681 && sm.text_top == 649 && sm.list_top == 73);
	list_screen("game list", 720, 2, BAR(2), 9, 10, 58); // slot 587: 10.29 at 95%
	// the band never depends on the list length: the same inputs, the same band (no count argument at all)
	InfoBandLayout again = InfoBand_fixedLayout(720, 56, 73, 60, 26, 6, 17);
	assert(again.band_top == sm.band_top && again.rows == sm.rows && again.row_h == sm.row_h);
	// at least two rows on a cramped screen
	assert(InfoBand_fixedLayout(200, 56, 73, 60, 26, 6, 12).rows == 2);
}

// The framed List's info line in the bottom row: the band is the row (no fill), its line centred in it.
static void row_layout(void) {
	InfoBandLayout l = InfoBand_rowLayout(768, 84, 39); // Brick
	assert(l.band_top == 684 && l.band_bottom == 768 && l.fill_bottom == 684);
	assert(l.text_top == 706 && l.text_h == 39 && l.info_top == 0);
	assert(l.text_x == 0 && l.list_top == 0 && l.rows == 0 && l.row_h == 0);
	l = InfoBand_rowLayout(768, 70, 32); // Brick Pro
	assert(l.band_top == 698 && l.band_bottom == 768 && l.fill_bottom == 698 && l.text_top == 717);
	l = InfoBand_rowLayout(720, 63, 29); // Smart Pro S
	assert(l.band_top == 657 && l.band_bottom == 720 && l.fill_bottom == 657 && l.text_top == 674);
}

static void layout_independent_of_text(void) {
	// same inputs → same rows whether or not the caller has text to show: there is no text argument at all
	InfoBandLayout a = InfoBand_layout(720, 56, 60, 60, 24, 3, 17);
	InfoBandLayout b = InfoBand_layout(720, 56, 60, 60, 24, 3, 17);
	assert(a.rows == b.rows && a.text_top == b.text_top);
}

static void at_least_one_row(void) {
	InfoBandLayout l = InfoBand_layout(100, 50, 40, 60, 20, 2, 10);
	assert(l.rows == 1);
}

// 10 px per code point (so "..." is 30 px and a 2-byte or 3-byte character is 10 px, like one glyph)
static int measureCodePoints(void* ctx, const char* text) {
	(void)ctx;
	int n = 0;
	for (const unsigned char* p = (const unsigned char*)text; *p; p++)
		if ((*p & 0xC0) != 0x80)
			n++;
	return n * 10;
}

static void cut_whole_code_points(void) {
	// "Next: Pok\xC3\xA9mon": a room that would split \xC3\xA9 by bytes keeps it whole or drops it whole
	char t[160] = "Next: Pok\xC3\xA9mon";									 // 13 code points, 14 bytes
	int w = InfoBand_cutText(t, sizeof(t), 100, 6, measureCodePoints, NULL); // 10 cps: 7 kept + "..."
	assert(w == 100);
	assert(strcmp(t, "Next: P...") == 0);
	char u[160] = "Next: Pok\xC3\xA9mon";
	w = InfoBand_cutText(u, sizeof(u), 130, 6, measureCodePoints, NULL); // 13 cps: the \xC3\xA9 kept whole
	assert(w == 130);
	assert(strcmp(u, "Next: Pok\xC3\xA9...") == 0);
	// every result ends on a whole sequence: no lead byte without its continuation
	for (int room = 0; room <= 200; room += 5) {
		char v[160] = "\xE3\x83\x9D\xE3\x82\xB1\xE3\x83\xA2\xE3\x83\xB3 Red";
		if (InfoBand_cutText(v, sizeof(v), room, 0, measureCodePoints, NULL) < 0)
			continue;
		size_t len = strlen(v);
		assert(len >= 4 && strcmp(v + len - 3, "...") == 0);
		unsigned char last = (unsigned char)v[len - 4];
		assert(last < 0x80 || (last & 0xC0) == 0x80); // ASCII or a continuation byte, never a dangling lead
	}
}

static void cut_trims_spaces_and_keeps_a_title_char(void) {
	char t[160] = "Next: Super Mario";
	// 12 cps: "Next: Super" (11) + "..." would be 14; "Next: Supe" 10 + 3 = 13; "Next: Su" 8 + 3 = 11 fits
	int w = InfoBand_cutText(t, sizeof(t), 110, 6, measureCodePoints, NULL);
	assert(w == 110 && strcmp(t, "Next: Su...") == 0);
	char sp[160] = "Last week ago";
	w = InfoBand_cutText(sp, sizeof(sp), 120, 0, measureCodePoints, NULL); // "Last week" 9 + 3 = 12
	assert(w == 120 && strcmp(sp, "Last week...") == 0);
	char sp2[160] = "Last week ago";
	w = InfoBand_cutText(sp2, sizeof(sp2), 110, 0, measureCodePoints, NULL); // "Last wee..." never "Last week ..."
	assert(w == 110 && strcmp(sp2, "Last wee...") == 0);
	char sp3[160] = "Last  week";
	w = InfoBand_cutText(sp3, sizeof(sp3), 80, 0, measureCodePoints, NULL); // "Last  w" too wide; "Last..." fits
	assert(w == 70 && strcmp(sp3, "Last...") == 0);
	// "Next: ..." / "Next:..." / "Ne..." are refused: no title character survives
	char n[160] = "Next: Zelda";
	assert(InfoBand_cutText(n, sizeof(n), 90, 6, measureCodePoints, NULL) == -1);
	assert(strcmp(n, "Next: Zelda") == 0);											// untouched on refusal
	assert(InfoBand_cutText(n, sizeof(n), 100, 6, measureCodePoints, NULL) == 100); // "Next: Z..."
	assert(strcmp(n, "Next: Z...") == 0);
	char e[160] = "x";
	assert(InfoBand_cutText(e, sizeof(e), 1000, 0, measureCodePoints, NULL) == -1); // nothing left to keep
}

static InfoSeg seg(InfoSegKind kind, const char* text) {
	InfoSeg s = {.kind = kind};
	snprintf(s.text, sizeof(s.text), "%s", text);
	return s;
}

// 10 px a code point, separators 30 px, the trophy 20 px.
static int fit(InfoSeg* segs, int n, int avail) {
	return InfoBand_fitSegments(segs, n, avail, 30, 20, measureCodePoints, NULL);
}

static void fit_time_falls_back_to_duration_then_drops(void) {
	// Grid tile, 3x (device): "Today - 18m 25s · 🏆 0 of 30" wider than the tile used to lose the whole line
	InfoSeg a[2] = {seg(INFO_SEG_TIME, "Today - 18m 25s"), seg(INFO_SEG_ACH, "0 of 30")}; // 150 + 30 + 70 + 20
	assert(fit(a, 2, 270) == 2 && strcmp(a[0].text, "Today - 18m 25s") == 0);			  // fits whole
	assert(fit(a, 2, 200) == 2);														  // "18m 25s" 70 + 30 + 90 = 190
	assert(strcmp(a[0].text, "18m 25s") == 0 && a[1].kind == INFO_SEG_ACH);
	InfoSeg b[2] = {seg(INFO_SEG_TIME, "Today - 18m 25s"), seg(INFO_SEG_ACH, "0 of 30")};
	assert(fit(b, 2, 120) == 1); // the time goes, the achievements stay
	assert(b[0].kind == INFO_SEG_ACH && strcmp(b[0].text, "0 of 30") == 0);
	InfoSeg c[2] = {seg(INFO_SEG_TIME, "Today - 18m 25s"), seg(INFO_SEG_ACH, "0 of 30")};
	assert(fit(c, 2, 80) == 0); // not even the achievements
	// the time alone: its duration, then nothing
	InfoSeg d[1] = {seg(INFO_SEG_TIME, "2 weeks ago - 3h 55m")};
	assert(fit(d, 1, 100) == 1 && strcmp(d[0].text, "3h 55m") == 0);
	InfoSeg e[1] = {seg(INFO_SEG_TIME, "2 weeks ago - 3h 55m")};
	assert(fit(e, 1, 50) == 0);
	// no " - " (only a when or only a duration): never cut, dropped whole
	InfoSeg f[2] = {seg(INFO_SEG_TIME, "Yesterday"), seg(INFO_SEG_ACH, "3 of 40")};
	assert(fit(f, 2, 100) == 1 && f[0].kind == INFO_SEG_ACH);
}

static void fit_next_gives_way_before_the_time(void) {
	// the full line: Next is cut first and the time keeps its when
	InfoSeg a[3] = {seg(INFO_SEG_TIME, "Today - 1m"), seg(INFO_SEG_ACH, "3 of 40"),
					seg(INFO_SEG_NEXT, "Next: Zelda Ocarina")}; // 100 + 30 + 90 + 30 + 190
	assert(fit(a, 3, 350) == 3);
	assert(strcmp(a[0].text, "Today - 1m") == 0 && strcmp(a[2].text, "Next: Z...") == 0);
	// too narrow for any of Next: it goes, then the count-only rule
	InfoSeg b[3] = {seg(INFO_SEG_TIME, "Today - 1m"), seg(INFO_SEG_ACH, "3 of 40"), seg(INFO_SEG_NEXT, "Next: Zelda")};
	assert(fit(b, 3, 220) == 2 && strcmp(b[0].text, "Today - 1m") == 0); // 100 + 30 + 90
	InfoSeg c[3] = {seg(INFO_SEG_TIME, "Today - 1m"), seg(INFO_SEG_ACH, "3 of 40"), seg(INFO_SEG_NEXT, "Next: Zelda")};
	assert(fit(c, 3, 160) == 2 && strcmp(c[0].text, "1m") == 0); // 20 + 30 + 90
}

static void fit_count_line_is_cut(void) {
	InfoSeg a[1] = {seg(INFO_SEG_COUNT, "38 games")};
	assert(fit(a, 1, 80) == 1 && strcmp(a[0].text, "38 games") == 0);
	assert(fit(a, 1, 60) == 1 && strcmp(a[0].text, "38...") == 0);
	assert(fit(a, 0, 60) == 0);
}

// The hint bar's drop order: B, A, MENU, Y, X, START, SELECT, the rest; hardware hints never.
static void hint_drop_order(void) {
	assert(UI_hintDropRank("B") == 0 && UI_hintDropRank("A") == 1 && UI_hintDropRank("MENU") == 2);
	assert(UI_hintDropRank("Y") == 3 && UI_hintDropRank("X") == 4);
	assert(UI_hintDropRank("START") == 5 && UI_hintDropRank("SELECT") == 6 && UI_hintDropRank("L1") == 7);
	assert(UI_hintDropRank(NULL) == -1);
	// a full set: B BACK goes first, then A OPEN, then MENU OPTIONS; SELECT RECENT and START SEARCH stay longest
	const char* list[] = {"SELECT", "START", "B", "Y", "X", "MENU", "A"};
	assert(UI_hintDropPick(list, NULL, 7) == 2);
	const char* no_b[] = {"SELECT", "START", "Y", "X", "MENU", "A"};
	assert(UI_hintDropPick(no_b, NULL, 6) == 5);
	const char* no_ab[] = {"SELECT", "START", "Y", "X", "MENU"};
	assert(UI_hintDropPick(no_ab, NULL, 5) == 4);
	const char* faces[] = {"Y", "X"};
	assert(UI_hintDropPick(faces, NULL, 2) == 0); // Y (NETPLAY) before X (RESUME)
	// a tie: the rightmost
	const char* ties[] = {"L1", "R1"};
	assert(UI_hintDropPick(ties, NULL, 2) == 1);
	// only kept hardware hints: nothing to drop
	const char* hw[] = {"SELECT", "MENU"};
	int keep[] = {1, 1};
	assert(UI_hintDropPick(hw, keep, 2) == -1);
}

int main(void) {
	hint_drop_order();
	fit_time_falls_back_to_duration_then_drops();
	fit_next_gives_way_before_the_time();
	fit_count_line_is_cut();
	brick_3x();
	list_fit();
	overlap_from_ink_top();
	list_screens();
	row_layout();
	layout_independent_of_text();
	at_least_one_row();
	cut_whole_code_points();
	cut_trims_spaces_and_keeps_a_title_char();
	printf("test_infoband_layout: ok\n");
	return 0;
}
