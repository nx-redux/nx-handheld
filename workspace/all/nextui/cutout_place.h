#ifndef CUTOUT_PLACE_H
#define CUTOUT_PLACE_H

#include <stdbool.h>

#include "carousel_place.h"

// A game list's Carousel with a cut-out Art type (3D box, 2D box, Wheel, Mix) in dp: the centred row (a slot the
// box art is fitted whole into, each picture spaced by its drawn width, the side items fading and stepping down as
// the Portrait cards do) and the left-anchored one (each picture in a place of its own shape). SDL-free, host-tested
// (common/tests/test_cutout_place.c).

#define CUT_SPEC_W 170.0f // the box art slot at full size
#define CUT_SPEC_H 150.0f
#define CUT_SPEC_GAP 28.0f
#define CUT_SLOT_MAX 1.3f			 // the most the slot grows into a tall box, of its full size
#define CUT_SLOT_MARGIN 16.0f		 // the grown block's least room over and under it
#define CUT_CAPTION_GAP 18.0f		 // the slot to its caption, x the slot's fit (plus CAR_RING_ROOM)
#define CUT_BOX_MAX_SHARE 0.3f		 // the slot's most of the body's width
#define CUT_PLACEHOLDER_ASPECT 0.72f // the placeholder case: a portrait game case
#define CUT_BOX3D_ASPECT 0.8f		 // a 3D box render's usual shape: a front a little narrower than tall
#define CUT_WHEEL_ASPECT 2.5f		 // a wheel's usual shape: a wide logo
#define CUT_MIX_ASPECT (384.0f / 288.0f)
#define CUT_SHADOW_OFF_DP 4.0f // a 3D box's shadow: a black copy this far down, blurred, at 50 %
#define CUT_SHADOW_BLUR_DP 8.0f

// The factor the slot (item_h tall at its height fit) grows by in a box: the block (the slot, its ring room, the
// caption gap and caption_h) fills the box less CUT_SLOT_MARGIN over and under; at least 1, at most a slot
// CUT_SLOT_MAX x the full-size height.
float Cut_slotScale(float box, float caption_h, float item_h);
// The selected slot to its caption, for a caption reserve caption_h: CAR_RING_ROOM + CUT_CAPTION_GAP x the slot's fit.
float Cut_captionGap(float box, float caption_h);

// The centred row: g.w x g.h the slot (each picture fitted whole in it), with the side scale, gap and taper of the
// Portrait cards' row; row_h the row's height; cap_gap the selection to its caption.
typedef struct {
	CarGeom g;
	float row_h, cap_gap;
} CutRow;
// The row in a box with the caption reserve caption_h (one info row: usual_caption_h) on a body body_w wide: the box
// art slot fitted, grown into the box's spare height and held to CUT_BOX_MAX_SHARE of the body; a Wheel's slot a
// Landscape card's width and a Mix's a Square card's height (a box-shaped slot would draw a wide picture small, its
// caption far under it), their reserves counting the wider caption gap; the gap, scale and taper the Portrait cards'.
CutRow Cut_rowPlace(int car_art, float box, float body_w, float caption_h, float usual_caption_h);
// A cut-out Art type's usual picture shape (width over height), before its picture loads.
float Cut_kindAspect(int car_art);
// A picture of aspect fitted whole in a slot_w x slot_h slot: its width; aspect <= 0 (unknown) the slot's.
float Cut_drawnW(float slot_w, float slot_h, float aspect);
// A stat card's shape in a cut-out row: a Landscape card in a Wheel's wide, short slot, else square.
float Cut_statAspect(int car_art);
// The centre of item i (from the selection's) with the row at pos, n items widths[] wide at full size: the selection
// full size, the others at their step's Car_sideScale, g->gap between neighbouring edges whatever their widths; at
// rest on an item it is centred, between two rests each centre moves linearly. One item (or an index outside) follows
// pos at the first width.
float Cut_dx(const CarGeom* g, int i, float pos, const float* widths, int n);
// Car_reach at the narrowest of widths, so a row of the narrowest pictures runs past both screen edges too.
float Cut_reach(const CarGeom* g, const float* widths, int n, float half_w);
// An item d (any sign) steps out: 1 - 0.5 |d| to one step, then 0.5 less 0.12 a step (never under 0.2), faded out
// over the last step before reach; 0 from reach on.
float Cut_alpha(float d, float reach);
// A greying side item's saturation: full on the selection, none from one step out.
float Cut_saturation(float d);
// The selected slot's top: the slot and its caption as drawn (drawn_caption_h, cap_gap under the slot) centred in the
// box, never above CAR_RING_ROOM (unless a side slot is), then CAR_BLOCK_DROP lower as the cards' block.
float Cut_selTop(float box, float row_h, float cap_gap, float drawn_caption_h);
// A side slot's top before it steps down (centred in the box), CAR_BLOCK_DROP lower.
float Cut_nbTop(float box, float row_h);

// The left-anchored row: Car_leftPlace for the Art type's usual shape, a cut-out's share of the selected place (a Mix
// at full share with smaller side items, so its caption keeps beside it).
CarLeft Cut_leftPlace(int car_art, float box, float body_w, float inset, float name_h, float row_h, float over_h);
// A cut-out of aspect at full size: the selected place's height, as wide as its shape makes it up to the room; a wider
// one that wide and shorter. Sized to its picture, so the gaps are between the edges the eye sees.
void CarLeft_cutOutSize(const CarLeft* l, float aspect, float* w, float* h);
// Where the caption starts beside a selected cut-out sel_w wide: CAR_LEFT_FIRST_GAP past its drawn edge.
float CarLeft_cutOutCaptionLeft(const CarLeft* l, float sel_w);
// The left edge of cut-out i with the row at pos, n of them widths[] wide at full size: at rest the selection at the
// left, the next CAR_LEFT_FIRST_GAP past its drawn edge, the rest CAR_LEFT_SIDE_GAP apart at the side scale; between
// two rests each edge moves linearly. Equal widths: CarLeft_itemLeft exactly.
float CarLeft_cutOutLeft(const CarLeft* l, int i, float pos, const float* widths, int n);
// The top of a cut-out h tall at full size d steps out: its bottom on the selected one's.
float CarLeft_cutOutTop(const CarLeft* l, float d, float h);
bool CarLeft_cutOutVisible(const CarLeft* l, int i, float pos, const float* widths, int n); // any of it in the body
// CarLeft_moreAfter / moreBefore for cut-outs widths[] wide.
bool CarLeft_cutOutMoreAfter(const CarLeft* l, float at, const float* widths, int n);
bool CarLeft_cutOutMoreBefore(const CarLeft* l, float at, const float* widths, int n);
// CarLeft_reach for cut-outs no narrower than narrowest at full size.
float CarLeft_cutOutReach(const CarLeft* l, float narrowest);

#endif
