#ifndef CAROUSEL_ROW_H
#define CAROUSEL_ROW_H

#include <stdbool.h>

#include "carousel_place.h"
#include "cutout_place.h"

// A game row across the screen, a game list's Carousel row and Home's alike: its place in dp (cards or cut-outs,
// centred or left-anchored), a card's rect on the screen, a cut-out's size and whether it is in view, and where the
// caption sits. Each caller keeps its own inputs (the Art type, the line over the name) and pictures. SDL-free,
// host-tested (common/tests/test_carousel_row.c).

// A game row's place, in dp: its cards (a card Art type) or its cut-outs (a cut-out Art type, cut), centred, or
// left-anchored on a profile that asks for it.
typedef struct {
	int art;		// CAROUSEL_ART_*
	float aspect;	// a card's width over its height; a cut-out's usual one (Cut_kindAspect)
	bool cut;		// cut-outs: pictures fitted whole, each spaced by its drawn width
	bool left;		// left-anchored (lp), else centred (place, or slot for cut-outs)
	CarPlace place; // centred cards
	CutRow slot;	// centred cut-outs: the slot, the side items' step and the caption gap
	float box;		// the box the row is placed in (dp)
	CarLeft lp;		// left-anchored
	float reach;	// steps out an item draws
	CarText text;	// the caption's sizes
	float name_h;	// the caption name's line
	float row_h;	// an info row's line
	float over_h;	// the line over the name and its gap; 0 without one
	int rows;		// centred: the info rows the caption keeps room for
} CarRowGeo;

// A rect on the screen (px).
typedef struct {
	int x, y, w, h;
} CarRowRect;

// Fills c for a game row of Art type art, cut-outs or cards, on a box x body_w dp body: left-anchored or centred, the
// caption's text sizes and its line heights (measured by the caller), the line over the name or not. A card row's
// reach is set here; a cut-out row's comes with its pictures' widths (CarRow_cutReach).
void CarRow_place(CarRowGeo* c, int art, bool cut, float box, float body_w, bool left, CarText text, float name_h,
				  float row_h, bool over_line);
// The selected card, or the room a cut-out is fitted into (dp).
void CarRow_fullSize(const CarRowGeo* c, float* w, float* h);
// The card d steps from the row's position (index - pos), the centred row shifted down by shift (dp, Car_shift): its
// rect on a screen_w px screen (pd px per dp, the box's top box_y dp under the screen's), its alpha (the last step's
// fade) and its dim (the black layer a card that isn't a game takes). False when it isn't drawn: past the reach, or off
// the screen (a card past the body's edge asks for no picture).
bool CarRow_cardRect(const CarRowGeo* c, float pd, float box_y, float screen_w, float d, float shift, CarRowRect* r,
					 float* alpha, float* dim);
// A cut-out of shape aspect at full size (dp): its place of its own shape (left-anchored), or fitted whole in the slot
// (centred; the slot's height).
void CarRow_cutSize(const CarRowGeo* c, float aspect, float* w, float* h);
// The reach a cut-out row's n items give it, extent[i] item i's width at full size, on a body body_w dp wide.
float CarRow_cutReach(const CarRowGeo* c, const float* extent, int n, float body_w);
// Whether cut-out i of n (extent: their widths at full size) lies in view with the row at pos: any of its place inside
// the body's width (body_w dp), within the reach.
bool CarRow_cutInView(const CarRowGeo* c, const float* extent, int n, int i, float pos, float body_w);
// A cut-out's place on the screen (dp, its centre) and its alpha.
typedef struct {
	float cx, cy, alpha;
} CarRowCut;
// A cut-out's scale d steps from the row's position (index - pos): left-anchored, easing to the side scale over the
// first step; centred, the side items' taper.
float CarRow_cutScale(const CarRowGeo* c, float d);
// Cut-out i of n (extent: their widths at full size) with the row at pos, w x h dp at full size (CarRow_cutSize) drawn
// at scale (CarRow_cutScale): its centre (the box's top box_y dp under the screen's; centred, the body's middle mid_x
// dp from the left and the selected slot's top sel_top dp in the box) and its alpha (left-anchored, half gone a step
// out; centred, Cut_alpha). The caller rounds the centre to px.
CarRowCut CarRow_cutCentre(const CarRowGeo* c, const float* extent, int n, int i, float pos, float w, float h,
						   float scale, float box_y, float mid_x, float sel_top);
// Where a caption content_h px tall and w px wide sits (pd px per dp, the box's top box_y dp under the screen's):
// centred, from top (dp in the box); left-anchored, under the row, or beside the selection from beside_left (dp),
// ending on the side items. Its h is content_h.
CarRowRect CarRow_captionRect(const CarRowGeo* c, float pd, float box_y, float top, float beside_left, int w,
							  int content_h);

#endif
