#ifndef CAROUSEL_PLACE_H
#define CAROUSEL_PLACE_H

#include <stdbool.h>

#include "../common/config.h" // UNSELECTED_ART_*

// The Carousel's card row in dp, centred (the selected card mid-screen, its caption under it) and left-anchored (the
// selected card at the left inset, its caption beside or under it), its items' look and its caption's text sizes.
// SDL-free, host-tested (common/tests/test_carousel_place.c).

// The full-size row before it fits its box: the selected card, its first neighbours' scale and the gap.
#define CAR_SPEC_W 340.0f
#define CAR_SPEC_H 240.0f
#define CAR_SPEC_SCALE 0.62f
#define CAR_SPEC_GAP 16.0f
#define CAR_RING_ROOM 4.0f		// the room a selection ring takes over the card
#define CAR_MAX_W 300.0f		// the selected card is never wider
#define CAR_TILE_MAX_SHARE 0.6f // nor wider than this share of the body, so its neighbours show
#define CAR_SIDE_SCALE 0.75f	// the first neighbour, of the selected card
#define CAR_TAPER 0.8f			// each further neighbour, of the one before
#define CAR_TAPER_STEPS 3.0f	// steps out past which the neighbours stop shrinking
#define CAR_REACH_MIN 4.0f		// steps out an item shows, at least
#define CAR_REACH_MAX 24		// and at most, whatever the width
#define CAR_CAPTION_GAP 16.0f	// the selected card to its caption
#define CAR_BLOCK_MARGIN 24.0f	// the least room over and under the card and caption block
#define CAR_BLOCK_DROP 7.0f		// the block below the box's centre: a centred block looks high
#define CAR_SIDE_DROP 0.075f	// a side card's centre under the selected card's, of its height
#define CAR_CAPTION_MAX_ROWS 3	// the most info rows a caption keeps room for
#define CAR_ROW_GAP 3.0f		// before each info row
// A row's window: a reach is at most CAR_REACH_MAX + 1.
#define CAR_ORDER_MAX (2 * (CAR_REACH_MAX + 1))
#define CAR_ASPECT_LANDSCAPE (920.0f / 430.0f)
#define CAR_ASPECT_PORTRAIT (2.0f / 3.0f)
#define CAR_ASPECT_WIDE (340.0f / 240.0f) // a card with no art shape of its own
// The black layer over an item: 0.6 d up to one step, then min(0.85, 0.45 + 0.15 d).
#define CAR_DIM_NEAR 0.6f
#define CAR_DIM_BASE 0.45f
#define CAR_DIM_STEP 0.15f
#define CAR_DIM_MAX 0.85f
#define CAR_EDGE_FADE_DP 20.0f // the row's fade at the body's edges
#define CAR_SLIDE_MS 300	   // one step's slide
#define CAR_LIT_MS 150		   // a card lighting up or going out as the selection moves
#define CAR_GLIDE_MS 300	   // the row's glide to a new caption's place
#define CAR_DRAIN_LEVEL 115	   // a greying unlit card: 45 % over black, as HomeArt_drain's level (x 256)
#define CAR_INK_EDGE_DP 2.0f   // the border on every game card
#define CAR_INK_EDGE_ALPHA 20  // its colour: the main colour at 8 %
// Left-anchored: the side cards one size, their bottoms on the selected card's, the caption over them.
#define CAR_LEFT_SIDE_SCALE 0.65f				// the side cards, of the selected card's height
#define CAR_LEFT_SIDE_MIN 0.55f					// their least share before the caption drops its info row
#define CAR_LEFT_NAME_LINES 2					// the caption's name lines beside the card
#define CAR_LEFT_SIDE_GAP 12.0f					// between side cards
#define CAR_LEFT_FIRST_GAP 16.0f				// the card to the first side card, where the caption starts too
#define CAR_LEFT_CARD_MARGIN 12.5f				// over and under the selected card in the box
#define CAR_LEFT_CAPTION_DROP 6.0f				// the caption under the card's top: its letters line up with the edge
#define CAR_LEFT_CAPTION_ROW_GAP 13.5f			// the caption's last line box to the side cards
#define CAR_LEFT_UNDER_NAME_GAP 10.5f			// under the row: the selected card to the name's line box
#define CAR_LEFT_UNDER_BOTTOM 3.0f				// under the row: the info row's line box to the box's bottom
#define CAR_LEFT_WIDE_CARD_SHARE 0.85f			// under the row: the card, of the height filling the box
#define CAR_LEFT_CUTOUT_SHARE 0.88f				// a cut-out's share of a card's place: a 3D box reads larger
#define CAR_LEFT_MIX_SIDE_MIN 0.47f				// a Mix is wider: smaller sides keep its caption beside it
#define CAR_LEFT_SQUARE_SHARE 0.92f				// a square card at full size crowds its caption and side cards
#define CAR_LEFT_CARD_MAX_SHARE 0.5f			// the selected card's most of the body's width
#define CAR_LEFT_PEEK (CAR_EDGE_FADE_DP + 8.0f) // the least of the cut side card shown and hidden: more than the fade
// Caption text, dp: a card's name (19.2 dp = 16 sp, matching Grid's TEXT_HOME_NAME) and info (14.4 dp = 12 sp,
// matching TEXT_HOME_REASON).
#define CAR_NAME_DP 19.2f
#define CAR_SMALL_NAME_DP 16.0f
#define CAR_INFO_SHARE 0.75f
#define CAR_SMALL_INFO_SHARE 0.75f
#define CAR_LEFT_NAME_DP 19.2f
#define CAR_STACK_INFO_DP 14.4f

// A centred row: the selected card w x h, the first side scale, the gap and the further sides' taper.
typedef struct {
	float w, h, scale, gap, taper;
} CarGeom;
// The scale of an item d (>= 0) steps out: linear 1 to scale over one step, then x taper a step, held from
// CAR_TAPER_STEPS on; continuous, so a sliding card's size never jumps.
float Car_sideScale(const CarGeom* g, float d);
// The centre of an item d (>= 0) steps out from the selection's: the first step linear, then the running integral of
// the side widths and gaps, so a sliding card's speed follows its size.
float Car_restDx(const CarGeom* g, float d);

typedef struct {
	float dx, scale, dim, alpha; // dx: signed, from the selection's centre
	bool visible;
} CarItem;
// The item distance (index - pos) steps from the selection, the row laid out to reach steps: alpha fades over the
// last step, hidden from reach on.
CarItem Car_item(const CarGeom* g, float distance, float reach);

// A card's width over its height for a CAROUSEL_ART_* art type: Landscape and Portrait their shapes, every other 1.
float Car_cardAspect(int car_art);
// A card of aspect (w / h) in a room_w x room_h room: a wider shape takes the width, a narrower one the height.
void Car_cardInRoom(float room_w, float room_h, float aspect, float* w, float* h);
// The row's fit to its box: clamp((box - CAR_RING_ROOM - caption) / item_h, 0, 1).
float Car_rowFactor(float item_h, float box, float caption);

// A game list's centred row in its box: dp from the box's top. per_game: the caption reserve holds more than one info
// row, which not every game fills, so the row moves with the caption drawn (Car_shift).
typedef struct {
	CarGeom g;
	float sel_top, caption_top, caption_h;
	bool per_game;
} CarPlace;
// The usual card (sized for a one-row caption, usual_caption_h) with the block (card and caption_h under it) centred
// and dropped; the whole row shrinks where the block would leave less than CAR_BLOCK_MARGIN over or under it.
CarPlace Car_gamePlace(float box, float body_w, float aspect, float caption_h, float usual_caption_h);
// How far the row and caption sit under their place for a caption drawn_h tall: half what it falls short of the
// reserve; none for a one-row reserve or an unmeasured caption.
float Car_shift(const CarPlace* p, float drawn_h);
// The top of an item_h tall card scaled by scale about its centre: centred CAR_SIDE_DROP of item_h under the
// selection's centre, or higher where its bottom would pass the selection's.
float Car_sideTop(float sel_top, float item_h, float scale);
float Car_cardTop(const CarPlace* p, float d); // the card d (>= 0) steps out
// A caption's reserve: the name's line and rows info rows, CAR_ROW_GAP before each.
float Car_captionH(float name_h, float row_h, int rows);
// The info rows a caption keeps, from the box alone: the most, up to CAR_CAPTION_MAX_ROWS, with which the usual card
// still leaves CAR_BLOCK_MARGIN over and under the block; else one.
int Car_captionRowCount(float box, float body_w, float aspect, float name_h, float row_h);
// Steps out the row lays out on a body 2 half_w wide: one past the first neighbour whose near edge is past the
// body's edge at rest, so the row runs to both edges; within CAR_REACH_MIN .. CAR_REACH_MAX.
float Car_reach(const CarGeom* g, float half_w);
// The indices within reach of pos, clamped to the count; last < first when count <= 0.
void Car_window(float pos, int count, float reach, int* first, int* last);
// The window first .. last trimmed to at most max items, the ones nearest pos kept: a frame asks for no more pictures
// than the pool that holds them.
void Car_windowCap(float pos, int max, int* first, int* last);
// Items first .. last (at most max of them, from first) into order in drawing order, far to near from pos: the nearer
// lands on top where items overlap, the selection last. Returns the count.
int Car_farToNear(float pos, int first, int last, int* order, int max);
// The items within reach of pos (Car_window), at most cap of them, the nearest (Car_windowCap), into order far to near
// (Car_farToNear, at most max); their count. *first and *last (either may be NULL): the capped window's ends.
int Car_windowOrder(float pos, int n, float reach, int cap, int* order, int max, int* first, int* last);

// A left-anchored row: dp in its box.
typedef struct {
	float left, sel_top, sel_w, sel_h, side; // the selected card and the side cards' share of it
	float caption_left, caption_top;		 // beside: caption_top is unused (bottom-anchored, CarLeft_captionBottom)
	int caption_rows, name_lines;
	float body_w, room_w; // room_w: the most a cut-out may be wide in the selected place
	bool under;			  // the caption under the row (wide cards), from caption_top down
} CarLeft;
// The selected card as tall as the box less CAR_LEFT_CARD_MARGIN over and under, at most CAR_LEFT_CARD_MAX_SHARE of
// the body wide, share of that (a square card's or a cut-out's), centred in the box at inset_start (aspect <= 0: the
// wide card). The caption beside it takes the first of (2 name lines + info, 2, 1 + info, 1) that leaves the side cards
// side_min or more; without an info row it goes under the row instead. over_h: a line over the name, the side cards
// shrink for it.
CarLeft Car_leftPlace(float box, float body_w, float aspect, float inset_start, float inset_end, float name_h,
					  float row_h, float share, float side_min, float over_h);
// The side cards' share: the largest from cap down to min (0.005 steps) at which the body's right edge, room past the
// first side card's left, cuts a side card with CAR_LEFT_PEEK or more both shown and hidden; none, cap.
float Car_leftPeekScale(float cap, float sel_w, float room, float min);
float CarLeft_selBottom(const CarLeft* l);
float CarLeft_rowTop(const CarLeft* l);		   // the side cards' top: selBottom - sel_h * side
float CarLeft_captionBottom(const CarLeft* l); // the caption sits on the side cards: rowTop - CAR_LEFT_CAPTION_ROW_GAP
// An item d (index - pos, any sign) steps out: linear between the places, so a slide glides.
float CarLeft_scale(const CarLeft* l, float d);
float CarLeft_itemLeft(const CarLeft* l, float d);
float CarLeft_itemTop(const CarLeft* l, float d); // its bottom on the selected card's
bool CarLeft_visible(const CarLeft* l, float d);  // any of it in the body
float CarLeft_dim(const CarLeft* l, float d);	  // CAR_DIM_NEAR * min(|d|, 1)
// Steps out an item can show: one past the first whose left edge is past the body's right edge.
float CarLeft_reach(const CarLeft* l);
// Whether the last of count games runs past the body's right edge, or the first past its left, with the row at at:
// the edge's fade then shows more follow.
bool CarLeft_moreAfter(const CarLeft* l, float at, int count);
bool CarLeft_moreBefore(const CarLeft* l, float at, int count);

typedef struct {
	float name_dp, info_dp;
} CarText;
CarText Car_centredText(bool small_screen); // a centred caption's: small 16 / 12, else 19.2 / 14.4
CarText Car_leftText(void);					// a left-anchored caption's: 19.2 / 14.4
CarText Car_stackText(void);				// a vertical stack's: 19.2 / 14.4
// Whether a carousel's side cards go grey by Appearance > Unselected art: Full colour never, Greyscale always, Row
// focus while the row does not hold the selection.
bool Car_unselectedGreys(int unselected_art, bool row_focused);

#endif
