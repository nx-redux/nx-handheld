// CutPlace (nextui/cutout_place.c): the cut-out Carousel's centred row (slot, spacing by drawn width, fade, grey,
// vertical place) and left-anchored places per device; the main-menu tabs' slots, fades, counts and names.
#include "../../nextui/cutout_place.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Line heights, dp: the caption font's line is 1.326 of its size.
#define NH (18 * 1.326f)
#define RH (14.4f * 1.326f)
#define SNH (16 * 1.326f)
#define SRH (12 * 1.326f)

// Each device's box (the screen less its top and bottom rows) and width, dp.
#define BRICK_BOX 280.0f
#define BRICK_W 477.867f
#define BP_BOX 351.68f
#define BP_W 573.44f
#define SPS_BOX 369.6f
#define SPS_W 796.444f

static bool near(float a, float b) {
	return fabsf(a - b) < 0.01f;
}

// A device's centred cut-out row, its caption rows counted as the Portrait cards' row counts them.
static CutRow rowOn(int art, float box, float w, float name_h, float row_h) {
	int rows = Car_captionRowCount(box, w, CAR_ASPECT_PORTRAIT, name_h, row_h);
	return Cut_rowPlace(art, box, w, Car_captionH(name_h, row_h, rows), Car_captionH(name_h, row_h, 1));
}

static void row_place(void) {
	CutRow r = rowOn(CAROUSEL_ART_BOX3D, BP_BOX, BP_W, NH, RH); // held to 0.3 of the width
	assert(near(r.g.w, 172.032f) && near(r.g.h, 195.0f) && near(r.row_h, 195.0f));
	assert(near(r.g.gap, 14.118f) && near(r.g.scale, 0.75f) && near(r.g.taper, 0.8f) && near(r.cap_gap, 22.0f));
	r = rowOn(CAROUSEL_ART_BOX2D, BP_BOX, BP_W, NH, RH);
	assert(near(r.g.w, 172.032f) && near(r.g.h, 195.0f));
	r = rowOn(CAROUSEL_ART_WHEEL, BP_BOX, BP_W, NH, RH);
	assert(near(r.g.w, 300.0f) && near(r.g.h, 120.0f) && near(r.row_h, 120.0f));
	r = rowOn(CAROUSEL_ART_MIX, BP_BOX, BP_W, NH, RH);
	assert(near(r.g.w, 282.353f) && near(r.g.h, 211.765f));

	r = rowOn(CAROUSEL_ART_BOX3D, SPS_BOX, SPS_W, NH, RH); // two rows: grown to 1.3, not held
	assert(near(r.g.w, 221.0f) && near(r.g.h, 195.0f) && near(r.cap_gap, 22.0f));

	r = rowOn(CAROUSEL_ART_BOX3D, BRICK_BOX, BRICK_W, SNH, SRH);
	assert(near(r.g.w, 143.36f) && near(r.g.h, 185.872f) && near(r.g.gap, 10.8f) && near(r.cap_gap, 22.0f));
	assert(fabsf(Cut_slotScale(BRICK_BOX, Car_captionH(SNH, SRH, 1), CUT_SPEC_H) - 1.239f) < 0.001f);
	r = rowOn(CAROUSEL_ART_WHEEL, BRICK_BOX, BRICK_W, SNH, SRH);
	assert(near(r.g.w, 286.72f) && near(r.g.h, 114.688f));
	r = rowOn(CAROUSEL_ART_MIX, BRICK_BOX, BRICK_W, SNH, SRH);
	assert(near(r.g.w, 207.829f) && near(r.g.h, 155.872f));

	assert(near(Cut_slotScale(BP_BOX, 45.962f, 0), 1.0f));			// no slot: kept
	assert(near(Cut_slotScale(BP_BOX, 45.962f, CUT_SPEC_H), 1.3f)); // a tall box: held to 1.3
	assert(near(Cut_captionGap(BP_BOX, 45.962f), 22.0f));
}

static void vertical(void) {
	assert(near(Cut_selTop(351.68f, 195, 22, 45.962f), 51.359f));
	assert(near(Cut_selTop(369.6f, 195, 22, 68.057f), 49.272f));
	assert(near(Cut_selTop(351.68f, 195, 22, 0), 85.340f)); // no caption: centred as a side slot
	assert(near(Cut_selTop(200, 180, 22, 100), 4 + 7));		// a short box: never above the ring room
}

static void look(void) {
	assert(near(Cut_alpha(0, 4), 1));
	assert(near(Cut_alpha(0.5f, 4), 0.75f));
	assert(near(Cut_alpha(-1, 4), 0.5f));
	assert(near(Cut_alpha(2, 4), 0.38f));
	assert(near(Cut_alpha(3, 4), 0.26f));
	assert(near(Cut_alpha(3.5f, 4), 0.13f));
	assert(near(Cut_alpha(4, 4), 0));
	assert(near(Cut_alpha(5, 6), 0.2f * 1)); // a longer reach: held at 0.2 to its last step
	assert(near(Cut_saturation(0.3f), 0.7f));
	assert(near(Cut_saturation(-0.3f), 0.7f));
	assert(near(Cut_saturation(1.5f), 0));
}

static void spacing(void) {
	const CarGeom g = {100, 100, 0.75f, 10, 0.8f};
	const float w[] = {100, 50, 100};
	assert(near(Cut_dx(&g, 1, 0, w, 3), 78.75f));
	assert(near(Cut_dx(&g, 2, 0, w, 3), 137.5f));
	assert(near(Cut_dx(&g, 0, 0, w, 3), 0));
	assert(near(Cut_dx(&g, 0, 1, w, 3), -72.5f));
	assert(near(Cut_dx(&g, 1, 0.5f, w, 3), 39.375f));
	assert(near(Cut_dx(&g, 1, 1, w, 3), 0));
	// equal widths at rest, untapered: the card row's places (a tapered row's are its steps' sums, within a dp)
	const CarGeom flat = {100, 100, 0.75f, 10, 1};
	const float eq[] = {100, 100, 100, 100, 100};
	for (int k = 0; k < 5; k++)
		for (int i = 0; i < 5; i++) {
			assert(near(fabsf(Cut_dx(&flat, i, (float)k, eq, 5)), Car_restDx(&flat, (float)abs(i - k))));
			assert(fabsf(fabsf(Cut_dx(&g, i, (float)k, eq, 5)) - Car_restDx(&g, (float)abs(i - k))) < 1);
		}
	assert(near(Cut_dx(&g, 0, 0.5f, w, 1), -0.5f * (100 * 0.75f + 10))); // one item: follows pos

	CutRow r = rowOn(CAROUSEL_ART_BOX3D, BP_BOX, BP_W, NH, RH);
	const float box[] = {156, 156, 156, 156, 156, 156};
	assert(near(Cut_reach(&r.g, box, 6, BP_W / 2), 4));
	r = rowOn(CAROUSEL_ART_BOX3D, SPS_BOX, SPS_W, NH, RH);
	assert(near(Cut_reach(&r.g, box, 6, SPS_W / 2), 5));

	assert(near(Cut_drawnW(172, 195, 0.8f), 156));
	assert(near(Cut_drawnW(300, 120, 0), 300));
	assert(near(Cut_drawnW(300, 120, 4), 300)); // wider than the slot: the slot's width
	assert(near(Cut_kindAspect(CAROUSEL_ART_BOX3D), 0.8f) && near(Cut_kindAspect(CAROUSEL_ART_BOX2D), 0.72f));
	assert(near(Cut_kindAspect(CAROUSEL_ART_WHEEL), 2.5f) && near(Cut_kindAspect(CAROUSEL_ART_MIX), 4 / 3.0f));
	assert(near(Cut_statAspect(CAROUSEL_ART_WHEEL), CAR_ASPECT_LANDSCAPE) && near(Cut_statAspect(CAROUSEL_ART_MIX), 1));
}

static void left(void) {
	CarLeft l = Cut_leftPlace(CAROUSEL_ART_BOX3D, BRICK_BOX, BRICK_W, 20, SNH, RH, 0);
	assert(!l.under && near(l.sel_w, 179.52f) && near(l.sel_h, 224.4f) && fabsf(l.side - 0.586f) < 0.001f);
	CarLeft l2 = Cut_leftPlace(CAROUSEL_ART_BOX2D, BRICK_BOX, BRICK_W, 20, SNH, RH, 0);
	assert(!l2.under && near(l2.sel_w, 161.568f) && near(l2.sel_h, 224.4f) && fabsf(l2.side - 0.626f) < 0.001f);
	CarLeft lw = Cut_leftPlace(CAROUSEL_ART_WHEEL, BRICK_BOX, BRICK_W, 20, SNH, RH, 0);
	assert(lw.under && near(lw.sel_w, 383.161f) && near(lw.sel_h, 153.264f) && near(lw.sel_top, 31.642f));
	CarLeft lm = Cut_leftPlace(CAROUSEL_ART_MIX, BRICK_BOX, BRICK_W, 20, SNH, RH, 0);
	assert(!lm.under && near(lm.sel_w, 238.933f) && near(lm.sel_h, 179.2f) && fabsf(lm.side - 0.531f) < 0.001f);

	float w, h;
	CarLeft_cutOutSize(&l, 0.5f, &w, &h);
	assert(near(w, 112.2f) && near(h, 224.4f));
	CarLeft_cutOutSize(&l, 4, &w, &h); // wider than the room: the room's width
	assert(near(w, l.room_w) && near(h, l.room_w / 4));

	const float eq[] = {l.sel_w, l.sel_w, l.sel_w, l.sel_w, l.sel_w};
	const float at[] = {0, 0.5f, 2};
	for (int p = 0; p < 3; p++)
		for (int i = 0; i < 5; i++)
			assert(near(CarLeft_cutOutLeft(&l, i, at[p], eq, 5), CarLeft_itemLeft(&l, i - at[p])));

	// narrower pictures: the next one CAR_LEFT_FIRST_GAP past the selected one's drawn edge, the rest a side gap apart
	const float nw[] = {100, 120, 80};
	assert(near(CarLeft_cutOutLeft(&l, 0, 0, nw, 3), 20));
	assert(near(CarLeft_cutOutLeft(&l, 1, 0, nw, 3), 20 + 100 + CAR_LEFT_FIRST_GAP));
	assert(near(CarLeft_cutOutLeft(&l, 2, 0, nw, 3), 20 + 100 + CAR_LEFT_FIRST_GAP + 120 * l.side + CAR_LEFT_SIDE_GAP));
	assert(near(CarLeft_cutOutLeft(&l, 0, 1, nw, 3), 20 - 100 * l.side - CAR_LEFT_SIDE_GAP));
	assert(near(CarLeft_cutOutLeft(&l, 1, 0.5f, nw, 3), 0.5f * (20 + 100 + CAR_LEFT_FIRST_GAP) + 0.5f * 20));
	assert(near(CarLeft_cutOutCaptionLeft(&l, 100), 20 + 100 + CAR_LEFT_FIRST_GAP));
	assert(near(CarLeft_cutOutCaptionLeft(&lw, 100), lw.caption_left)); // under the row: at its place
	assert(near(CarLeft_cutOutTop(&l, 0, 200), CarLeft_selBottom(&l) - 200));
	assert(near(CarLeft_cutOutTop(&l, 1, 200), CarLeft_selBottom(&l) - 200 * l.side));

	assert(CarLeft_cutOutVisible(&l, 0, 0, nw, 3) && CarLeft_cutOutVisible(&l, 2, 0, nw, 3));
	assert(!CarLeft_cutOutVisible(&l, 0, 2, nw, 3)); // two steps back: past the left edge
	const float many[] = {150, 150, 150, 150, 150, 150, 150};
	assert(CarLeft_cutOutMoreAfter(&l, 0, many, 7) && !CarLeft_cutOutMoreBefore(&l, 0, many, 7));
	assert(CarLeft_cutOutMoreBefore(&l, 1, many, 7));
	assert(!CarLeft_cutOutMoreAfter(&l, 6, many, 7));
	assert(near(CarLeft_cutOutReach(&l, 1000), CarLeft_reach(&l)));
	CarLeft narrow = l;
	narrow.sel_w = 60;
	assert(near(CarLeft_cutOutReach(&l, 60), CarLeft_reach(&narrow)));
}

static void menu_row(void) {
	CutMenuRow r = Cut_menuRow(CUT_MENU_LOGO, BRICK_BOX, BRICK_W, true); // held to the pad's share, then the small 0.85
	assert(near(r.g.w, 220.948f) && near(r.g.h, 87.040f) && near(r.g.gap, 23.434f));
	assert(near(r.g.scale, 0.5625f) && near(r.g.taper, 1) && fabsf(r.k - 0.66954f) < 0.0001f);
	assert(near(r.row_top, 94.480f) && near(r.centre, 138.0f));
	r = Cut_menuRow(CUT_MENU_LOGO, BRICK_BOX, BRICK_W, false);
	assert(near(r.g.w, 259.939f) && near(r.g.h, 102.400f) && near(r.g.gap, 27.569f));
	assert(fabsf(r.k - 0.78769f) < 0.0001f && near(r.row_top, 86.8f));
	r = Cut_menuRow(CUT_MENU_LOGO, BP_BOX, BP_W, false);
	assert(near(r.g.w, 264) && near(r.g.h, 104) && near(r.g.gap, 28) && near(r.k, 0.8f));
	assert(near(r.row_top, 121.84f) && near(r.centre, 173.84f));
	r = Cut_menuRow(CUT_MENU_LOGO, SPS_BOX, SPS_W, false);
	assert(near(r.g.w, 264) && near(r.g.h, 104) && near(r.row_top, 130.8f) && near(r.centre, 182.8f));
	r = Cut_menuRow(CUT_MENU_LOGO, 60, BRICK_W, false); // a short box: fitted to its height, kept under the ring room
	assert(near(r.g.w, 142.154f) && near(r.g.h, 56.0f) && near(r.g.gap, 15.077f));
	assert(fabsf(r.k - 0.43077f) < 0.0001f && near(r.row_top, 4.0f));

	r = Cut_menuRow(CUT_MENU_TOOL, BRICK_BOX, BRICK_W, true);
	assert(near(r.g.w, 150) && near(r.g.h, 160) && near(r.g.scale, 0.62f) && near(r.g.gap, 28) && near(r.k, 1));
	assert(near(r.g.taper, 1) && near(r.row_top, 58.0f) && near(r.centre, 138.0f));
	assert(near(Cut_menuRow(CUT_MENU_TOOL, BP_BOX, BP_W, false).row_top, 93.84f));
	assert(near(Cut_menuRow(CUT_MENU_TOOL, SPS_BOX, SPS_W, false).row_top, 102.8f));
	r = Cut_menuRow(CUT_MENU_COLLECTION, BRICK_BOX, BRICK_W, true);
	assert(near(r.g.w, 240) && near(r.g.h, 160) && near(r.g.scale, 0.5f) && near(r.g.gap, 28) && near(r.k, 1));
	assert(near(r.row_top, 58.0f));
	r = Cut_menuRow(CUT_MENU_TOOL, 100, BRICK_W, false);
	assert(near(r.g.w, 90) && near(r.g.h, 96) && near(r.g.gap, 16.8f) && near(r.k, 0.6f) && near(r.row_top, 4.0f));

	// the Consoles row steps by its slot, the sides held at one scale
	CarGeom g = Cut_menuRow(CUT_MENU_LOGO, BRICK_BOX, BRICK_W, true).g;
	CarItem it = Car_item(&g, 1, CUT_MENU_REACH);
	assert(near(it.dx, 196.049f) && near(it.scale, 0.5625f));
	assert(near(Car_item(&g, 2, CUT_MENU_REACH).dx, 343.766f));
	it = Car_item(&g, 0.5f, CUT_MENU_REACH);
	assert(near(it.dx, 98.025f) && near(it.scale, 0.78125f));
	assert(near(Car_item(&g, -1, CUT_MENU_REACH).dx, -196.049f));
}

static void menu_alpha(void) {
	assert(near(Cut_menuAlpha(0), 1));
	assert(near(Cut_menuAlpha(0.5f), 0.675f));
	assert(near(Cut_menuAlpha(1), 0.35f));
	assert(near(Cut_menuAlpha(-1.5f), 0.275f));
	assert(near(Cut_menuAlpha(2), 0.2f));
	assert(near(Cut_menuAlpha(3), 0.2f));
	assert(near(Cut_menuAlpha(3.5f), 0.1f));
	assert(near(Cut_menuAlpha(4), 0));
	assert(near(Cut_menuAlpha(5), 0));
	assert(near(Cut_menuItemAlpha(CUT_MENU_TOOL, 2), 0.38f));
	assert(near(Cut_menuItemAlpha(CUT_MENU_TOOL, 3.5f), 0.13f));
	assert(near(Cut_menuItemAlpha(CUT_MENU_COLLECTION, 2), 0.2f));
	assert(near(Cut_menuItemAlpha(CUT_MENU_LOGO, 0.5f), 0.675f));
}

#define L (14 * 1.326f)

static void count(void) {
	assert(near(Cut_countGrowth(1), 1));
	assert(fabsf(Cut_countGrowth(0.5625f) - 1.396825f) < 0.0001f);
	assert(fabsf(Cut_countGrowth(0.5f) - 1.571429f) < 0.0001f);
	assert(near(Cut_countGrowth(0), 1));
	assert(near(Cut_countScale(1), 1));
	assert(near(Cut_countScale(0.9f), 0.9f));
	assert(fabsf(Cut_countScale(0.62f) - 0.785714f) < 0.0001f);
	assert(fabsf(Cut_countScale(0.5625f) - 0.785714f) < 0.0001f);
	assert(fabsf(Cut_countScale(0.5f) - 0.785714f) < 0.0001f);
	assert(near(Cut_countRoom(1, L), 26.564f));
	assert(near(Cut_countRoom(0.5f, L), 18.586f));
	assert(near(Cut_countRoom(0.5625f, L), 19.086f));
	assert(near(Cut_countRoom(1, 0), 0));
}

static void logo(void) {
	assert(near(Cut_logoDrawnH(264, 104, 4), 66));
	assert(near(Cut_logoDrawnH(264, 104, 2), 104));
	assert(near(Cut_logoDrawnH(264, 104, 0), 52)); // not known yet: half the slot
	assert(near(Cut_logoCountTop(66, 1), 41));
	assert(near(Cut_logoCountTop(66, 0.5625f), 23.0625f));
}

static void names(void) {
	assert(near(Cut_collNameDp(100, 224, 1), 30));
	assert(near(Cut_collNameDp(300, 224, 1), 22.3f));
	assert(near(Cut_collNameDp(500, 224, 1), 17));
	assert(near(Cut_collNameDp(0, 224, 1), 30));
	assert(near(Cut_collNameDp(300, 224, 0.5f), 11.15f));
	assert(near(Cut_toolNameDp(150, 1), 17));
	assert(fabsf(Cut_toolNameDp(100, 1) - 11.2903f) < 0.0001f);
	assert(near(Cut_toolNameDp(150, 0.5f), 8.5f));
	assert(near(Cut_contentW(60, 100, 150), 116));
	assert(near(Cut_contentW(60, 140, 150), 150));
	assert(near(Cut_contentW(120, 70, 240), 136));
	CutPadBox p = Cut_padBox(104);
	assert(near(p.w, 291.2f) && near(p.h, 187.2f));
	p = Cut_padBox(87.04f);
	assert(near(p.w, 243.712f) && near(p.h, 156.672f));
	assert(!strcmp(Cut_toolLines("RetroAchievements"), "Retro\nAchievements"));
	assert(!strcmp(Cut_toolLines("Cheats & Patches"), "Cheats &\nPatches"));
	assert(!Cut_toolLines("Settings") && !Cut_toolLines(NULL));
}

static int tenPerByte(const char* text, void* ctx) {
	(void)ctx;
	return 10 * (int)strlen(text);
}

// text broken in max_w on at most max_lines: n lines, a, b and c.
static bool breaksIn(int max_lines, const char* text, int max_w, int n, const char* a, const char* b, const char* c) {
	char lines[CUT_LINES_MAX][256];
	int got = Cut_balancedLines(text, max_w, tenPerByte, NULL, lines, max_lines);
	if (got != n)
		return false;
	// a line not returned is left empty
	const char* want[CUT_LINES_MAX] = {a, b, c};
	for (int i = 0; i < CUT_LINES_MAX; i++)
		if (i < n ? strcmp(lines[i], want[i]) : lines[i][0])
			return false;
	return true;
}

// text broken in max_w on at most two lines: n lines, a and b.
static bool breaks(const char* text, int max_w, int n, const char* a, const char* b) {
	return breaksIn(2, text, max_w, n, a, b, NULL);
}

// text broken in max_w on at most three lines: n lines, a, b and c.
static bool breaks3(const char* text, int max_w, int n, const char* a, const char* b, const char* c) {
	return breaksIn(3, text, max_w, n, a, b, c);
}

// count copies of the two-byte "é" into out, NUL-terminated.
static char* eAcutes(char* out, int count) {
	for (int i = 0; i < count; i++)
		memcpy(out + 2 * i, "\xC3\xA9", 2);
	out[2 * count] = 0;
	return out;
}

static void balanced(void) {
	assert(breaks("Mario", 100, 1, "Mario", NULL));
	assert(breaks("Super Mario Collection", 150, 2, "Super Mario", "Collection"));
	assert(breaks("A B C D", 50, 2, "A B", "C D"));
	assert(breaks("Kirby Super Star", 100, 2, "Kirby", "Super Star"));
	assert(breaks("aa bb cc dd ee", 100, 2, "aa bb", "cc dd ee")); // a tie: the earlier break
	assert(breaks("Retro\nAchievements", 200, 2, "Retro", "Achievements"));
	// no split fits: the first line as many words as fit, the rest the caller's to cut
	assert(breaks("Final Fantasy Tactics Advance Collection", 150, 2, "Final Fantasy", "Tactics Advance Collection"));
	assert(breaks("Supercalifragilistic", 100, 1, "Supercalifragilistic", NULL));
	assert(breaks("  Two   Words ", 200, 1, "Two Words", NULL));
	assert(breaks("", 100, 0, NULL, NULL));

	char text[1024], want[512], lines[CUT_LINES_MAX][256];
	// a line is cut to 255 bytes on a character's start: 200 "é" (400 bytes) keep 127 of them (254 bytes)
	assert(breaks(eAcutes(text, 200), 100, 1, eAcutes(want, 127), NULL));
	// the input is cut at 511 bytes on a character's start: 299 "a", a space, 150 "é" keep 105 "é" (510 bytes in all)
	memset(text, 'a', 299);
	text[299] = ' ';
	eAcutes(text + 300, 150);
	assert(Cut_balancedLines(text, 3000, tenPerByte, NULL, lines, 2) == 2);
	assert(strlen(lines[0]) == 255 && !strcmp(lines[1], eAcutes(want, 105)));
	// a stray continuation byte after a space at the cut: the word before it stays whole (299 "a", 210 "b")
	memset(text + 300, 'b', 210);
	memcpy(text + 510, " \xA9", 3);
	assert(Cut_balancedLines(text, 3000, tenPerByte, NULL, lines, 2) == 2);
	assert(strlen(lines[1]) == 210 && lines[1][209] == 'b');
}

static void balanced3(void) {
	// fewest lines first: a name that fits one or two keeps them
	assert(breaks3("Mario", 100, 1, "Mario", NULL, NULL));
	assert(breaks3("Super Mario Collection", 150, 2, "Super Mario", "Collection", NULL));
	assert(breaks3("Kirby Super Star", 100, 2, "Kirby", "Super Star", NULL));
	assert(breaks3("aa bb cc dd ee", 100, 2, "aa bb", "cc dd ee", NULL));
	// three lines, the longest shortest (a greedy wrap gives "A Very Long Utility" / "Script Name That Wraps" / "Onto
	// Three Lines"); ties on the longest: the earlier pair of breaks
	const char* name = "A Very Long Utility Script Name That Wraps Onto Three Lines";
	assert(breaks3(name, 220, 3, "A Very Long Utility", "Script Name That", "Wraps Onto Three Lines"));
	assert(breaks3("Alpha Beta Gamma Delta Epsilon", 120, 3, "Alpha Beta", "Gamma Delta", "Epsilon"));
	assert(breaks3("aa bb cc dd ee ff", 50, 3, "aa bb", "cc dd", "ee ff"));
	// ties on the longest: the more even before the earlier ("aa" / "b c d" / "ee ff" spreads 30)
	assert(breaks3("aa b c d ee ff", 50, 3, "aa b", "c d", "ee ff"));
	// no three fit: each line but the last as many words as fit, the rest the caller's to cut
	assert(breaks3(name, 150, 3, "A Very Long", "Utility Script", "Name That Wraps Onto Three Lines"));
	assert(breaks3("Supercalifragilistic Expialidocious Words", 100, 3, "Supercalifragilistic", "Expialidocious",
				   "Words"));
	assert(breaks3("Supercalifragilistic", 100, 1, "Supercalifragilistic", NULL, NULL));
	// a forced break: its first line, the rest balanced on the two left (moved up when the first is empty)
	assert(breaks3("Retro\nAchievements", 200, 2, "Retro", "Achievements", NULL));
	assert(breaks3("Alpha\nBeta Gamma Delta", 100, 3, "Alpha", "Beta Gamma", "Delta"));
	assert(breaks("Alpha\nBeta Gamma Delta", 100, 2, "Alpha", "Beta Gamma Delta"));
	assert(breaks3("\nBeta Gamma Delta", 100, 2, "Beta Gamma", "Delta", NULL));
	assert(breaks3("A\nB\nC\nD", 100, 3, "A", "B", "C D"));
	assert(breaks3("", 100, 0, NULL, NULL, NULL));
	// one line asked for: the whole name, the caller's to cut
	assert(breaksIn(1, "Super Mario Collection", 150, 1, "Super Mario Collection", NULL, NULL));
}

int main(void) {
	row_place();
	vertical();
	look();
	spacing();
	left();
	menu_row();
	menu_alpha();
	count();
	logo();
	names();
	balanced();
	balanced3();
	printf("test_cutout_place: all passed\n");
	return 0;
}
