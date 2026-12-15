// Host-compiled unit test for settings_rows_model.c: the Settings rows' pure rules (spec 2026-12-15 p1b §2-3):
// which control a row draws, what A does, the hint bar, the pixel scroll and the help card's place and text.
// Built by workspace/all/common/tests/run_tests.sh (and settings/tests/run_tests.sh).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../settings_rows_model.h"

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int get0(void) {
	return 0;
}
static void set0(int v) {
	(void)v;
}
static void press0(void) {}

// out[] equals the NULL-terminated list want[], and n counts its strings
static void expect_hints(const char** out, int n, const char* const* want) {
	int k = 0;
	while (want[k]) {
		assert(out[k] && strcmp(out[k], want[k]) == 0);
		k++;
	}
	assert(out[k] == NULL);
	assert(n == k);
}

static void test_switch_on_index(void) {
	const char* on_off[] = {"On", "Off"};
	const char* off_on[] = {"Off", "On"};
	const char* hide_show[] = {"hide", "SHOW"};
	const char* en[] = {"Disabled", "Enabled"};
	const char* tf[] = {"True", "False"};
	const char* yn[] = {"no", "yes"};
	const char* fast_slow[] = {"Fast", "Slow"};
	const char* mixed[] = {"On", "Hide"}; // not one pair
	const char* both_on[] = {"On", "On"};
	const char* three[] = {"Off", "On", "Auto"};
	assert(SR_switchOnIndex(on_off, 2) == 0);
	assert(SR_switchOnIndex(off_on, 2) == 1);
	assert(SR_switchOnIndex(hide_show, 2) == 1);
	assert(SR_switchOnIndex(en, 2) == 1);
	assert(SR_switchOnIndex(tf, 2) == 0);
	assert(SR_switchOnIndex(yn, 2) == 1);
	assert(SR_switchOnIndex(fast_slow, 2) == -1);
	assert(SR_switchOnIndex(mixed, 2) == -1);
	assert(SR_switchOnIndex(both_on, 2) == -1);
	assert(SR_switchOnIndex(three, 3) == -1);
	assert(SR_switchOnIndex(NULL, 2) == -1);
}

static void test_segments_fit(void) {
	const char* styles[] = {"List", "Grid", "Carousel"};
	const char* five[] = {"A", "B", "C", "D", "E"};
	const char* long_one[] = {"Short", "Elevenchars"};				// 11 chars
	const char* ten[] = {"Tenchars10", "B"};						// 10 chars: fits
	const char* total26[] = {"Horizontal", "Vertical", "Diagonal"}; // 10 + 8 + 8 = 26
	const char* total25[] = {"Horizontal", "Vertical", "Sideway"};	// 10 + 8 + 7 = 25
	const char* total_ok[] = {"Horizontal", "Vertical", "Middle"};	// 10 + 8 + 6 = 24
	const char* one[] = {"Only"};
	assert(SR_segmentsFit(styles, 3));
	assert(!SR_segmentsFit(five, 5));
	assert(!SR_segmentsFit(long_one, 2));
	assert(SR_segmentsFit(ten, 2));
	assert(!SR_segmentsFit(total26, 3));
	assert(!SR_segmentsFit(total25, 3));
	assert(SR_segmentsFit(total_ok, 3));
	assert(!SR_segmentsFit(one, 1)); // segments need 2-4 labels
	assert(!SR_segmentsFit(NULL, 2));
}

static void test_numeric_labels(void) {
	const char* plain[] = {"0", "5", "10"};
	const char* pct[] = {"10%", "20%"};
	const char* times[] = {"1x", "2x"};
	const char* ms[] = {"16ms", "33ms"};
	const char* secs[] = {"1s", "2s", "10s"};
	const char* neg[] = {"-4", "0", "+3"};
	const char* dec[] = {"0.5", "1.5x"};
	const char* off[] = {"Off", "1"};
	const char* minutes[] = {"1s", "2m"};
	const char* hours[] = {"5m", "10m", "1h"};
	const char* days[] = {"1s", "2d"};
	const char* muted[] = {"Muted", "5%", "10%"};
	const char* max_last[] = {"1", "2", "Max"};
	const char* never[] = {"Never", "5s", "10s", "2m", "10m"};
	const char* fn_vol[] = {"Unchanged", "Muted", "5%", "10%"};
	const char* two_lead_short[] = {"Unchanged", "Muted", "5%"};
	const char* three_lead[] = {"A", "B", "C", "1", "2"};
	const char* lead_and_last[] = {"Unchanged", "Muted", "5%", "10%", "Max"};
	const char* two_words[] = {"Off", "1", "On"};
	const char* word_mid[] = {"Off", "Low", "2"};
	const char* mid_only[] = {"1", "Low", "2"};
	const char* word_pair[] = {"Off", "1"};
	const char* words_only[] = {"Low", "High", "Max"};
	const char* hz[] = {"44100 Hz", "48000 Hz"};
	const char* bare[] = {"%", "x"};
	assert(SR_numericLabels(plain, 3));
	assert(SR_numericLabels(pct, 2));
	assert(SR_numericLabels(times, 2));
	assert(SR_numericLabels(ms, 2));
	assert(SR_numericLabels(secs, 3));
	assert(SR_numericLabels(neg, 3));
	assert(SR_numericLabels(dec, 2));
	assert(!SR_numericLabels(off, 2));
	assert(SR_numericLabels(minutes, 2)); // m and h are time suffixes too
	assert(SR_numericLabels(hours, 3));
	assert(!SR_numericLabels(days, 2));
	// one word at the first or last place, the rest numbers: still stepped (volume, timeouts)
	assert(SR_numericLabels(muted, 3));
	assert(SR_numericLabels(max_last, 3));
	assert(SR_numericLabels(never, 5));
	// two words first in a list of 4 or more (FN switch's Volume): stepped; fewer numbers, more words, or a word at
	// the end as well: not
	assert(SR_numericLabels(fn_vol, 4));
	assert(!SR_numericLabels(two_lead_short, 3));
	assert(!SR_numericLabels(three_lead, 5));
	assert(!SR_numericLabels(lead_and_last, 5));
	// two words, a word in the middle, or a pair with a word: not
	assert(!SR_numericLabels(two_words, 3));
	assert(!SR_numericLabels(word_mid, 3));
	assert(!SR_numericLabels(mid_only, 3));
	assert(!SR_numericLabels(word_pair, 2));
	assert(!SR_numericLabels(words_only, 3));
	assert(!SR_numericLabels(hz, 2));
	assert(!SR_numericLabels(bare, 2));
	assert(!SR_numericLabels(plain, 0));
	assert(!SR_numericLabels(NULL, 2));
}

static void test_control_for(void) {
	const char* off_on[] = {"Off", "On"};
	const char* styles[] = {"List", "Grid", "Carousel"};
	const char* nums[] = {"0", "1", "2", "3"};
	const char* words[] = {"Screenshot", "Mix", "3D box art", "2D box art", "Wheel", "None", "Other", "More"};
	const char* colors[] = {"Red", "Green"};
	SettingItem sw = ITEM_CYCLE_INIT("S", NULL, off_on, 2, NULL, get0, set0, NULL);
	SettingItem seg = ITEM_CYCLE_INIT("G", NULL, styles, 3, NULL, get0, set0, NULL);
	SettingItem step = ITEM_CYCLE_INIT("N", NULL, nums, 4, NULL, get0, set0, NULL);
	SettingItem pick = ITEM_CYCLE_INIT("P", NULL, words, 8, NULL, get0, set0, NULL);
	SettingItem col = ITEM_COLOR_INIT("C", NULL, colors, 2, NULL, get0, set0, NULL);
	SettingItem sub = ITEM_SUBMENU_INIT("Sub", NULL, NULL);
	SettingItem txt = ITEM_TEXT_INPUT_INIT("T", NULL, NULL, NULL);
	SettingItem st = ITEM_STATIC_INIT("V", NULL, NULL);
	SettingItem btn = ITEM_BUTTON_INIT("B", NULL, press0);
	SettingItem sec = ITEM_SECTION_INIT("Group");
	SettingItem cap = ITEM_CYCLE_INIT("Capture", NULL, words, 8, NULL, get0, set0, NULL);
	cap.on_press = press0;
	cap.on_clear = press0;

	assert(SR_controlFor(&sw, true) == SR_SWITCH);
	assert(SR_controlFor(&sw, false) == SR_SWITCH);
	assert(SR_controlFor(&seg, true) == SR_SEGMENTS);
	assert(SR_controlFor(&seg, false) == SR_PICKER);  // segments that do not fit beside the label
	assert(SR_controlFor(&step, true) == SR_STEPPED); // numbers step, even when they would fit as segments
	assert(SR_controlFor(&col, true) == SR_STEPPED);
	const char* vol[] = {"Muted", "5%", "10%"};
	SettingItem volume = ITEM_CYCLE_INIT("Vol", NULL, vol, 3, NULL, get0, set0, NULL);
	assert(SR_controlFor(&volume, true) == SR_STEPPED);
	const char* off_n[] = {"Off", "1"};
	SettingItem offn = ITEM_CYCLE_INIT("O", NULL, off_n, 2, NULL, get0, set0, NULL);
	assert(SR_controlFor(&offn, true) == SR_SEGMENTS); // a pair with a word is not stepped
	assert(SR_controlFor(&pick, true) == SR_PICKER);
	assert(SR_controlFor(&sub, true) == SR_OPENS);
	assert(SR_controlFor(&txt, true) == SR_OPENS);
	assert(SR_controlFor(&st, true) == SR_VALUE);
	assert(SR_controlFor(&btn, true) == SR_NONE);
	assert(SR_controlFor(&sec, true) == SR_NONE);
	assert(SR_controlFor(&cap, true) == SR_VALUE); // a capture row: its value, A captures (no picker chevron)
	assert(SR_controlFor(NULL, true) == SR_NONE);
}

static void test_pad_a(void) {
	const char* off_on[] = {"Off", "On"};
	const char* styles[] = {"List", "Grid", "Carousel"};
	const char* nums[] = {"0", "1", "2"};
	const char* words[] = {"Nintendo", "Xbox", "PlayStation", "Other", "More"};
	SettingItem sw = ITEM_CYCLE_INIT("S", NULL, off_on, 2, NULL, get0, set0, NULL);
	SettingItem seg = ITEM_CYCLE_INIT("G", NULL, styles, 3, NULL, get0, set0, NULL);
	SettingItem seg_ac = ITEM_CYCLE_INIT("G", NULL, styles, 3, NULL, get0, set0, NULL);
	seg_ac.a_cycles = 1;
	SettingItem step = ITEM_CYCLE_INIT("N", NULL, nums, 3, NULL, get0, set0, NULL);
	SettingItem pick = ITEM_CYCLE_INIT("P", NULL, words, 5, NULL, get0, set0, NULL);
	SettingItem cap = ITEM_CYCLE_INIT("Capture", NULL, words, 5, NULL, get0, set0, NULL);
	cap.on_press = press0;
	cap.on_clear = press0;
	SettingItem btn = ITEM_BUTTON_INIT("B", NULL, press0);
	SettingItem sub = ITEM_SUBMENU_INIT("Sub", NULL, NULL);

	assert(SR_padA(&sw, SR_controlFor(&sw, true)) == SR_A_FLIP);
	// a_cycles, not a switch: by its control, as any row (Layouts' rows of many values)
	assert(SR_padA(&seg_ac, SR_controlFor(&seg_ac, true)) == SR_A_EDIT);
	assert(SR_padA(&seg_ac, SR_PICKER) == SR_A_PICK);
	SettingItem sw_ac = sw;
	sw_ac.a_cycles = 1;
	assert(SR_padA(&sw_ac, SR_controlFor(&sw_ac, true)) == SR_A_FLIP); // a_cycles switch: still a flip
	assert(SR_padA(&seg, SR_controlFor(&seg, true)) == SR_A_EDIT);
	assert(SR_padA(&step, SR_controlFor(&step, true)) == SR_A_EDIT);
	assert(SR_padA(&pick, SR_controlFor(&pick, true)) == SR_A_PICK);
	assert(SR_padA(&seg, SR_PICKER) == SR_A_PICK); // segments that did not fit fall back to the picker
	assert(SR_padA(&cap, SR_controlFor(&cap, true)) == SR_A_OWN);
	assert(SR_padA(&cap, SR_PICKER) == SR_A_OWN); // on_press wins whatever the control
	assert(SR_padA(&btn, SR_NONE) == SR_A_OWN);
	assert(SR_padA(&sub, SR_OPENS) == SR_A_OWN);
	assert(SR_padA(NULL, SR_NONE) == SR_A_OWN);
}

static void test_hints(void) {
	const char* off_on[] = {"Off", "On"};
	const char* styles[] = {"List", "Grid", "Carousel"};
	const char* nums[] = {"0", "1", "2"};
	const char* words[] = {"Nintendo", "Xbox", "PlayStation", "Other", "More"};
	SettingItem sw = ITEM_CYCLE_INIT("S", NULL, off_on, 2, NULL, get0, set0, NULL);
	SettingItem seg = ITEM_CYCLE_INIT("G", NULL, styles, 3, NULL, get0, set0, NULL);
	SettingItem step = ITEM_CYCLE_INIT("N", NULL, nums, 3, NULL, get0, set0, NULL);
	SettingItem pick = ITEM_CYCLE_INIT("P", NULL, words, 5, NULL, get0, set0, NULL);
	SettingItem cap = ITEM_CYCLE_INIT("Capture", NULL, words, 5, NULL, get0, set0, NULL);
	cap.on_press = press0;
	cap.on_clear = press0;
	SettingItem btn = ITEM_BUTTON_INIT("B", NULL, press0);
	SettingItem sub = ITEM_SUBMENU_INIT("Sub", NULL, NULL);
	SettingItem txt = ITEM_TEXT_INPUT_INIT("T", NULL, NULL, NULL);
	SettingItem st = ITEM_STATIC_INIT("V", NULL, NULL);
	SettingItem sec = ITEM_SECTION_INIT("Group");
	const char* out[16];
	int n;

#define HINTS(item, ctl, editing, info, is_list, back) \
	SR_hints((item), (ctl), (editing), (info), (is_list), (back), out, N(out))

	n = HINTS(&sw, SR_SWITCH, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "TOGGLE", NULL});
	n = HINTS(&pick, SR_PICKER, false, false, false, "EXIT");
	expect_hints(out, n, (const char*[]){"B", "EXIT", "A", "CHOOSE", NULL});
	n = HINTS(&step, SR_STEPPED, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "CHANGE", NULL});
	// an a_cycles row of many values (Layouts' Layout): by its control, not TOGGLE
	SettingItem pick_ac = pick;
	pick_ac.a_cycles = 1;
	n = HINTS(&pick_ac, SR_controlFor(&pick_ac, true), false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "CHOOSE", NULL});
	n = HINTS(&seg, SR_SEGMENTS, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "CHANGE", NULL});
	// while editing: LEFT/RIGHT change it, B ends it
	n = HINTS(&step, SR_STEPPED, true, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"LEFT/RIGHT", "CHANGE", "B", "DONE", NULL});
	// X still opens the info while editing
	n = HINTS(&step, SR_STEPPED, true, true, false, "BACK");
	expect_hints(out, n, (const char*[]){"LEFT/RIGHT", "CHANGE", "B", "DONE", "X", "INFO", NULL});
	// a cut description: X INFO before A (the bar keeps A rightmost)
	n = HINTS(&step, SR_STEPPED, false, true, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "X", "INFO", "A", "CHANGE", NULL});
	n = HINTS(&sw, SR_SWITCH, false, true, false, "EXIT");
	expect_hints(out, n, (const char*[]){"B", "EXIT", "X", "INFO", "A", "TOGGLE", NULL});
	// a capture row: X CLEAR, A SET, never X INFO
	n = HINTS(&cap, SR_controlFor(&cap, true), false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "X", "CLEAR", "A", "SET", NULL});
	n = HINTS(&cap, SR_controlFor(&cap, true), false, true, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "X", "CLEAR", "A", "SET", NULL});
	cap.on_clear = NULL; // capture without clear: no X
	n = HINTS(&cap, SR_controlFor(&cap, true), false, true, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "SET", NULL});
	// the category list: A OPEN, X INFO before it when the row's description is cut
	n = HINTS(&sub, SR_OPENS, false, true, true, "EXIT");
	expect_hints(out, n, (const char*[]){"B", "EXIT", "X", "INFO", "A", "OPEN", NULL});
	n = HINTS(&sub, SR_OPENS, false, false, true, "EXIT");
	expect_hints(out, n, (const char*[]){"B", "EXIT", "A", "OPEN", NULL});
	n = HINTS(&btn, SR_NONE, false, false, true, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "OPEN", NULL});
	// the other types
	n = HINTS(&sub, SR_OPENS, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "OPEN", NULL});
	n = HINTS(&btn, SR_NONE, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "SELECT", NULL});
	n = HINTS(&btn, SR_NONE, false, true, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "X", "INFO", "A", "SELECT", NULL});
	n = HINTS(&txt, SR_OPENS, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", "A", "EDIT", NULL});
	n = HINTS(&st, SR_VALUE, false, false, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", NULL});
	n = HINTS(&st, SR_VALUE, false, true, false, "BACK"); // no A: X INFO last
	expect_hints(out, n, (const char*[]){"B", "BACK", "X", "INFO", NULL});
	// no row selected, or a group label: only back
	n = HINTS(NULL, SR_NONE, false, true, false, "EXIT");
	expect_hints(out, n, (const char*[]){"B", "EXIT", NULL});
	n = HINTS(&sec, SR_NONE, false, true, false, "BACK");
	expect_hints(out, n, (const char*[]){"B", "BACK", NULL});
#undef HINTS

	// a small out[]: whole pairs only, always NULL-terminated
	const char* small[4];
	n = SR_hints(&step, SR_STEPPED, false, true, false, "BACK", small, N(small));
	assert(n == 2 && strcmp(small[0], "B") == 0 && small[2] == NULL);
	n = SR_hints(&step, SR_STEPPED, false, false, false, "BACK", small, 1);
	assert(n == 0 && small[0] == NULL);
}

// rows: 0 section (0..40), 1 (40..100), 2 (100..160), 3 (160..220), 4 section (220..260), 5 (260..320),
// 6 (320..380), 7 (380..440), 8 (440..500); content 500 tall
static const int Y[] = {0, 40, 100, 160, 220, 260, 320, 380, 440};
static const int H[] = {40, 60, 60, 60, 40, 60, 60, 60, 60};
static const bool S[] = {true, false, false, false, true, false, false, false, false};

static int kiv(int selected, int scroll, int view_h, int fade_h) {
	return SR_keepInView(Y, H, S, 9, selected, scroll, view_h, fade_h);
}

static void test_keep_in_view(void) {
	// rows that fit: always 0, even from a stale scroll
	assert(SR_keepInView(Y, H, S, 3, 2, 50, 200, 20) == 0);
	assert(SR_keepInView(Y, H, S, 9, 8, 50, 500, 20) == 0);
	assert(SR_keepInView(Y, H, S, 0, 0, 50, 200, 20) == 0);

	// the first row at the top (with its group label): no fade above, 0
	assert(kiv(1, 0, 200, 20) == 0);
	assert(kiv(1, 300, 200, 20) == 0);

	// a row below the view comes in with the next row whole in view (the bottom fade lies over that row)
	int s = kiv(3, 0, 200, 20);
	assert(s == 60 && s + 200 == Y[4] + H[4]);
	// already clear: no move; from the top, row 3 must show whole under the bottom fade
	assert(kiv(2, 20, 200, 20) == 20);
	assert(kiv(2, 0, 200, 20) == 20);
	// the last row: the content's end at the view's end (no bottom fade)
	assert(kiv(8, 0, 200, 20) == 300);
	// the row before the last: the last row whole, so the end again
	assert(kiv(7, 0, 200, 20) == 300);

	// moving up: the row above stays whole in view under the top fade
	assert(kiv(6, 300, 200, 20) == 260); // row 5 (260..320) whole at the top
	// a group label right above the selected row comes into view with it
	s = kiv(5, 300, 200, 20);
	assert(s <= Y[4] && s + 200 >= Y[6] + H[6]);
	assert(s == 220);
	// ...and when the view has room, the row above the label is whole too (the label clear of the fade)
	s = kiv(5, 240, 260, 20);
	assert(s == 160 && s + 260 >= Y[6] + H[6]);

	// a fade taller than the neighbouring row: the selected row still stays fade_h clear of the edge
	assert(kiv(3, 0, 200, 50) == 70);	 // bottom 220 + 50 = 270 (> the label row's foot, 260)
	assert(kiv(6, 300, 200, 70) == 250); // top 320 - 70 = 250 (< row 5's top, 260)

	// a view too small for the neighbours: plain keep-in-view
	assert(kiv(3, 0, 70, 20) == 150);
	assert(kiv(3, 400, 70, 20) == 160);
	// a row taller than the view: its top
	assert(kiv(2, 0, 50, 20) == 100);
	assert(kiv(2, 300, 50, 20) == 100);

	// no selection: the scroll is only clamped into the content
	assert(kiv(-1, 900, 200, 20) == 300);
	assert(kiv(-1, -5, 200, 20) == 0);
	assert(kiv(-1, 120, 200, 20) == 120);
}

static void test_help_place(void) {
	// 1024x768, margin 16, gap 12; a row at y 100..160
	SRHelpPlace p = SR_helpPlace(1024, 768, 40, 100, 900, 60, 480, 200, 12, 16);
	assert(p.below && p.y == 172 && p.max_h == 200 && p.x == 40);
	// no room below, room above
	p = SR_helpPlace(1024, 768, 40, 600, 900, 60, 480, 300, 12, 16);
	assert(!p.below && p.max_h == 300 && p.y == 600 - 12 - 300);
	// neither: the roomier side, capped to its room
	p = SR_helpPlace(1024, 768, 40, 300, 900, 60, 480, 700, 12, 16); // above 272, below 768-16-372 = 380
	assert(p.below && p.y == 372 && p.max_h == 380);
	p = SR_helpPlace(1024, 768, 40, 420, 900, 60, 480, 700, 12, 16); // above 392, below 260
	assert(!p.below && p.y == 16 && p.max_h == 392);
	// x clamped to the margin on both sides
	p = SR_helpPlace(1024, 768, 4, 100, 900, 60, 480, 200, 12, 16);
	assert(p.x == 16);
	p = SR_helpPlace(1024, 768, 700, 100, 300, 60, 480, 200, 12, 16);
	assert(p.x == 1024 - 16 - 480);

	// the room below the row (and above, mirrored)
	assert(SR_helpRoom(768, 100, 60, 12, 16) == 768 - 16 - 172);
	assert(SR_helpRoom(768, 700, 60, 12, 16) == 0);
	assert(SR_helpRoom(768, 768 - 600 - 60, 60, 12, 16) == 600 - 12 - 16); // mirrored: the room above y 600

	// SR_helpClamp: a place that fits is unchanged
	p = SR_helpPlace(1024, 768, 40, 100, 900, 60, 480, 200, 12, 16);
	SRHelpPlace c = SR_helpClamp(p, 768, 200, 120, 16);
	assert(c.x == p.x && c.y == p.y && c.max_h == p.max_h && c.below == p.below);
	// no room on either side (a row filling the screen): min_h, inside the screen, over the row
	p = SR_helpPlace(1024, 768, 40, 20, 900, 730, 480, 400, 12, 16);
	assert(p.max_h == 0);
	c = SR_helpClamp(p, 768, 400, 120, 16);
	assert(c.max_h == 120 && c.y >= 16 && c.y + c.max_h <= 768 - 16);
	// little room above: grown upward from the row, then pushed down to the margin
	p = SR_helpPlace(1024, 768, 40, 60, 900, 680, 480, 400, 12, 16); // above 32, below 0
	assert(!p.below && p.max_h == 32);
	c = SR_helpClamp(p, 768, 400, 120, 16);
	assert(c.max_h == 120 && c.y == 16);
	// little room below: kept under the row, pulled up to stay on the screen
	p = SR_helpPlace(1024, 768, 40, 10, 900, 700, 480, 400, 12, 16); // above 0, below 30
	assert(p.below && p.max_h == 30);
	c = SR_helpClamp(p, 768, 400, 120, 16);
	assert(c.max_h == 120 && c.y + c.max_h == 768 - 16);
	// min_h larger than the screen allows: the screen less the margins
	c = SR_helpClamp(p, 100, 400, 120, 16);
	assert(c.max_h == 68 && c.y == 16);

	// a note shorter than min_h that fits is left where it is: 12 dp from the row, never over it
	// below (row 100..160, note 80): y 172
	p = SR_helpPlace(1024, 768, 40, 100, 900, 60, 480, 80, 12, 16);
	c = SR_helpClamp(p, 768, 80, 120, 16);
	assert(c.below && c.y == 160 + 12 && c.max_h == 80);
	// below with the room exactly the note's (row 600..660: room 768-16-672 = 80)
	p = SR_helpPlace(1024, 768, 40, 600, 900, 60, 480, 80, 12, 16);
	c = SR_helpClamp(p, 768, 80, 120, 16);
	assert(c.below && c.y == 660 + 12 && c.max_h == 80 && c.y + c.max_h <= 768 - 16);
	// above (row 640..700: room below 40, above 612): its foot 12 dp over the row
	p = SR_helpPlace(1024, 768, 40, 640, 900, 60, 480, 80, 12, 16);
	c = SR_helpClamp(p, 768, 80, 120, 16);
	assert(!c.below && c.max_h == 80 && c.y + c.max_h == 640 - 12);
}

static void test_help_width(void) {
	assert(SR_helpWidth(1024, 40, 900, 280, 480, 16) == 480); // capped at max
	assert(SR_helpWidth(1024, 40, 200, 280, 480, 16) == 280); // raised to min
	assert(SR_helpWidth(1024, 40, 400, 280, 480, 16) == 400);
	assert(SR_helpWidth(300, 0, 900, 280, 480, 16) == 268); // the screen less a margin each side
}

static void test_help_flow(void) {
	char a[] = "Line one\ncontinues here.\nNext.";
	SR_helpFlow(a);
	assert(strcmp(a, "Line one continues here.\nNext.") == 0);
	char b[] = "First part\n\nSecond\npart.";
	SR_helpFlow(b);
	assert(strcmp(b, "First part\n\nSecond part.") == 0);
	char c[] = "Ask:\nWhy?\nNow!\nDone";
	SR_helpFlow(c);
	assert(strcmp(c, "Ask:\nWhy?\nNow!\nDone") == 0);
	char d[] = "trailing space \nnext";
	SR_helpFlow(d);
	assert(strcmp(d, "trailing space next") == 0);
	char e[] = "a sentence. \nNext";
	SR_helpFlow(e);
	assert(strcmp(e, "a sentence. \nNext") == 0);
	char f[] = "\nlead\n";
	SR_helpFlow(f);
	assert(strcmp(f, "\nlead\n") == 0);
	char g[] = "";
	SR_helpFlow(g);
	assert(g[0] == 0);
	SR_helpFlow(NULL);
	// a line of nothing but spaces is a blank line: the paragraphs stay
	char i1[] = "Para one\n   \nPara\ntwo";
	SR_helpFlow(i1);
	assert(strcmp(i1, "Para one\n   \nPara two") == 0);
	char i2[] = "Para one\n\t\nPara two";
	SR_helpFlow(i2);
	assert(strcmp(i2, "Para one\n\t\nPara two") == 0);
	// a sentence end inside a closing bracket or quote still ends it
	char j1[] = "Ends (here.)\nNext";
	SR_helpFlow(j1);
	assert(strcmp(j1, "Ends (here.)\nNext") == 0);
	char j2[] = "It said \"stop.\"\nNext";
	SR_helpFlow(j2);
	assert(strcmp(j2, "It said \"stop.\"\nNext") == 0);
	char j3[] = "It said \xE2\x80\x9Cstop!\xE2\x80\x9D\nNext";
	SR_helpFlow(j3);
	assert(strcmp(j3, "It said \xE2\x80\x9Cstop!\xE2\x80\x9D\nNext") == 0);
	char j4[] = "Quoted 'why?' \nNext";
	SR_helpFlow(j4);
	assert(strcmp(j4, "Quoted 'why?' \nNext") == 0);
	// a bracket without a stop inside joins as before
	char j5[] = "An aside (see\nbelow)\nand more";
	SR_helpFlow(j5);
	assert(strcmp(j5, "An aside (see below) and more") == 0);
	// the real Simple mode text keeps its paragraphs
	char h[] = "Simple Mode hides Tools and the game\nmenu's Delete.\n\nSettings stays on the home screen,\nprotected.";
	SR_helpFlow(h);
	assert(strcmp(h, "Simple Mode hides Tools and the game menu's Delete.\n\nSettings stays on the home screen, protected.") ==
		   0);
}

// A row marked segments takes up to 5 short choices side by side (the Games tab's five layouts); unmarked, 5 pick.
static void test_segments_marked(void) {
	const char* five[] = {"List", "Grid", "Carousel", "Backdrop", "Minimal"};
	const char* six[] = {"A", "B", "C", "D", "E", "F"};
	const char* longw[] = {"List", "Grid", "A very long one", "Minimal"};
	SettingItem g = ITEM_CYCLE_INIT("Layout", NULL, five, 5, NULL, get0, set0, NULL);
	assert(!SR_segmentsAllowed(&g));
	assert(SR_controlFor(&g, true) == SR_PICKER);
	g.segments = 1;
	assert(SR_segmentsAllowed(&g));
	assert(SR_controlFor(&g, true) == SR_SEGMENTS);
	assert(SR_controlFor(&g, false) == SR_PICKER); // still the picker when they don't fit in pixels
	SettingItem s6 = ITEM_CYCLE_INIT("Six", NULL, six, 6, NULL, get0, set0, NULL);
	s6.segments = 1;
	assert(!SR_segmentsAllowed(&s6)); // more than SR_SEGMENTS_MARKED_MAX
	SettingItem lw = ITEM_CYCLE_INIT("Long", NULL, longw, 4, NULL, get0, set0, NULL);
	lw.segments = 1;
	assert(!SR_segmentsAllowed(&lw)); // a label over 10 characters
	assert(!SR_segmentsAllowed(NULL));
}

// Descriptions that only restate the label are dropped; ones that add something stay
static void test_desc_redundant(void) {
	assert(SR_descRedundant("Right C Button", "Select Right C Button mapping."));
	assert(SR_descRedundant("Show Advanced Sound Options", "Show advanced sound options and tweaks."));
	assert(SR_descRedundant("Overscan Offset (Top)", "(GLN64) Overscan Top Offset."));
	assert(!SR_descRedundant("Hardware Preset Game Boy Palettes (Restart)",
							 "Use the palettes for Game Boy games that have presets on the Game Boy Color or Super Game Boy."));
	assert(!SR_descRedundant("Enable DSP", "Enable emulation of the Dreamcast's audio DSP (digital signal processor)."));
	assert(!SR_descRedundant("Region", "Force core to use NTSC, PAL or Dendy region timings."));
	assert(!SR_descRedundant("X", ""));
	assert(!SR_descRedundant(NULL, "x"));
}

// The first sentence, when more follows
static void test_desc_first_sentence(void) {
	char out[256];
	assert(SR_descFirstSentence("Dynamically recompile CPU instructions. Greatly improves performance.", out, sizeof(out)));
	assert(strcmp(out, "Dynamically recompile CPU instructions.") == 0);
	assert(!SR_descFirstSentence("One sentence only.", out, sizeof(out)));
	assert(out[0] == '\0');
	assert(!SR_descFirstSentence("Trailing space after the end. ", out, sizeof(out)));
	// "e.g." doesn't end it
	assert(SR_descFirstSentence("Notify frontend when the rate changes (e.g. PAL). Restart needed.", out, sizeof(out)));
	assert(strcmp(out, "Notify frontend when the rate changes (e.g. PAL).") == 0);
	assert(!SR_descFirstSentence("Too long for the buffer. More.", out, 8));
	assert(!SR_descFirstSentence(NULL, out, sizeof(out)));
}

int main(void) {
	test_switch_on_index();
	test_segments_fit();
	test_numeric_labels();
	test_control_for();
	test_segments_marked();
	test_desc_redundant();
	test_desc_first_sentence();
	test_pad_a();
	test_hints();
	test_keep_in_view();
	test_help_place();
	test_help_width();
	test_help_flow();
	printf("test_settings_rows: all passed\n");
	return 0;
}
