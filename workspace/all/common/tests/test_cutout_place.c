// CutPlace (nextui/cutout_place.c): the cut-out Carousel's centred row (slot, spacing by drawn width, fade, grey,
// vertical place) and left-anchored places per device.
#include "../../nextui/cutout_place.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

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
	assert(near(Cut_nbTop(351.68f, 195), 85.340f));
	assert(near(Cut_selTop(369.6f, 195, 22, 68.057f), 49.272f));
	assert(near(Cut_nbTop(369.6f, 195), 94.300f));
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

int main(void) {
	row_place();
	vertical();
	look();
	spacing();
	left();
	printf("test_cutout_place: all passed\n");
	return 0;
}
