#ifndef STACK_MODEL_H
#define STACK_MODEL_H

#include <stdbool.h>

#include "../common/nx_edge.h"
#include "controller_art_model.h" // PAD_CLEAR_DP
#include "carousel_place.h"		  // the cards' shapes
#include "cutout_place.h"		  // the box art's and wheels' shapes

// stack_model.h — the Vertical orientation's stack: the Carousel row stood on end, the same continuous position with
// offsets on Y. Geometry in dp, the d-pad's rules, and nothing else. SDL-free.
//
// The Consoles Carousel-Vertical centres its items, each placed by what it draws (Stack_reachDy); the game lists'
// stacks put the stack at one side and the caption beside it (Stack_carouselGeom, Stack_boxGeom, Stack_wheelGeom).

typedef enum { STACK_MAIN_CONSOLES,				// the logo slot (the only main-menu tab that stands on end)
			   STACK_GAME_BACKDROP,				// a game list's cut-outs (box art, wheels, Mix pictures)
			   STACK_GAME_CAROUSEL } StackKind; // a game list's cards

#define STACK_GUTTER_DP NX_EDGE_DP // a slot's width is held to body width − 2 · this (the side margin, 20 dp)
#define STACK_EDGE_FADE_DP 20.0f   // to transparent at the body's top and bottom
#define STACK_HIDE_D 4.0f		   // items fade out over 3..4 steps and are hidden from 4 on

// One stack's sizes (dp): the selected slot w × h, the neighbour scale, the gap between slots, cap, the room kept
// under the selection (the selection and what hangs under it centred as one block), and k, the slot's content scale
// (the Consoles stack's; 0 in the others).
typedef struct {
	float item_w, item_h, scale, gap, cap, k;
} StackSizes;

// The Consoles Carousel-Vertical: the horizontal row's logo slot on the same body (Cut_menuRow, so a console and its
// pad are the same size whichever way the Carousel runs), its width held to body_w − 2 · STACK_GUTTER_DP, the
// neighbours at STACK_MENU_SCALE, STACK_MENU_GAP between what the items draw, cap the room of a count line line_h
// tall (dp, measured; 0: none) under the selection, and k the held width over CUT_LOGO_SPEC_W (at most 1), so what the
// slot holds shrinks with it.
#define STACK_MENU_SCALE 0.5f
#define STACK_MENU_GAP 16.0f
StackSizes Stack_consoleSizes(float box, float body_w, bool small, float line_h);

// What a Consoles item draws, from its slot's centre at full size (dp): up / down to its mark as drawn, then a count
// line line tall (0: none) under it; pad_up / pad_down the reach of its pad with its clearance while it is the
// selection (0: no pad). The stack is placed by these, so the gap is the same between every count and the next mark.
typedef struct {
	float up, down, line, pad_up, pad_down;
} StackReach;
StackReach Stack_logoReach(float drawn_h, float line_h); // a logo drawn_h tall centred in its slot, its count under it
StackReach Stack_slotReach(float slot_h);				 // a logo-less console: its name fills the slot, no count
float Stack_reachUp(const StackReach* r, float scale);	 // as drawn at scale: the mark scales with the item
float Stack_reachDown(const StackReach* r, float scale); // the mark, then the count's room (Cut_countRoom)
// The pad's centre below the slot's: on the logo and its count as one block.
float Stack_padDy(const StackReach* r);
// r with a pad drawn pad_h tall (fitted in Cut_padBox) centred Stack_padDy below the slot's centre, PAD_CLEAR_DP clear
// of its neighbours either way.
StackReach Stack_withPad(StackReach r, float pad_h);
typedef StackReach (*StackReachFn)(int i, void* ctx);
// Item j's centre (dp) from the selection block's centre when item k is selected: the selection at full size, the
// others at scale, gap from every item's bottom (its count) to the next one's top; the selection's pad takes the place
// of its mark and count in the step to each neighbour when it reaches further.
float Stack_centreAt(int j, int k, float scale, float gap, StackReachFn reach, void* ctx);
// Item i's centre (dp) below Stack_selectionY with the stack at pos of n items: Stack_centreAt eased linearly between
// the selections floor(pos) and the next (k held to 0 .. n − 2, so past an end it carries on linearly), cap / 2 lower
// (the selection block on the body's middle).
float Stack_reachDy(int i, float pos, int n, const StackSizes* s, StackReachFn reach, void* ctx);

// The game lists' stacks (landscape family only: our screens), in dp on a body body_w wide and box tall: the selected
// item w x h, its centre cx from the body's left, the caption column from cap_x to body_w - cap_right, the neighbours'
// scale and the gap. One margin max(gutter, round(STACK_SIDE_MARGIN_SHARE · body_w)) left of the stack and right of the
// caption, the caption STACK_SIDE_CAP_GAP_DP past the stack and never under STACK_CAPTION_MIN_DP (the item gives way:
// w = floor(the rest), h = round(w / its shape)); round is floor(v + 0.5). right (Vertical alignment Right): mirrored
// about the body's middle, cx = body_w - cx and the caption's two insets swapped (its text then ends the caption gap
// before the stack). The selection sits on the body's middle.
#define STACK_SIDE_MARGIN_SHARE 0.1f // margin = max(gutter, round(0.1 W))
#define STACK_SIDE_CAP_GAP_DP 32.0f	 // the stack's edge to the caption's
#define STACK_CAPTION_MIN_DP 96.0f	 // the caption column's least width
#define STACK_TILE_SHARE 0.55f		 // card want = clamp(0.55 box, 100, 240)
#define STACK_TILE_MIN 100.0f
#define STACK_BOX_SHARE 0.58f // box want = clamp(0.58 box, 110, 320), held to 0.3 W / 0.75
#define STACK_BOX_MIN 110.0f
#define STACK_BOX_MAX 320.0f
#define STACK_BOX_AR 0.75f
typedef struct {
	float w, h, cx, cap_x, cap_right, scale, gap;
} StackGeom;
// Cards (scale 0.62, gap 16): the wide 340:240 card's room for want = clamp(STACK_TILE_SHARE · box, STACK_TILE_MIN,
// 240), the card of aspect (w / h) inside it, laid out again for its own shape.
StackGeom Stack_carouselGeom(float body_w, float box, float gutter, float aspect, bool right);
// Box art (scale 0.5, gap 16): a STACK_BOX_AR slot for want = clamp(STACK_BOX_SHARE · box, STACK_BOX_MIN, STACK_BOX_MAX),
// no wider than CUT_BOX_MAX_SHARE of the body; wide (a Mix picture): the cards' column wide at that height. Right: the
// caption starts where Left's placeholder case is drawn (min(w, 0.72 h) wide, centred: real box art varies per game, the
// case stands for it), unless that leaves the column under 40% of its mirrored width; a Mix fills its slot, so it keeps
// the mirror.
StackGeom Stack_boxGeom(float body_w, float box, float gutter, bool wide, bool right);
// Wheels (scale 0.5, gap 16): a CUT_WHEEL_ASPECT slot as wide as the Landscape card's, so the logo outweighs its caption.
StackGeom Stack_wheelGeom(float body_w, float box, float gutter, bool right);

// How far a game stack lays out at pos, in steps: one past the first neighbour each way (from the item round(pos)) whose
// near edge is past the area's edge [top, bottom] (dp from the body's top, the selection's centre at sel_y), so the
// stack runs into both fades and an item only appears or fades out of view; never under STACK_HIDE_D, at most
// STACK_MAX_STEPS + 1. dy(i, ctx): item i's centre from the selection's, any index (NULL: Stack_item's); a neighbour's
// half height is item_h × its scale / 2.
#define STACK_MAX_STEPS 24
#define STACK_ORDER_MAX (2 * (STACK_MAX_STEPS + 1) + 1) // a stack's window
#define STACK_CAPTION_NAME_LINES 3						// the column beside a stack has the height for a long name
float Stack_steps(const StackSizes* s, int count, float pos, float sel_y, float top, float bottom,
				  float (*dy)(int i, void* ctx), void* ctx);
// What item i draws as drawn at scale (dp): up and down from its centre.
typedef void (*StackExtentFn)(int i, float scale, void* ctx, float* up, float* down);
// Items within reach of pos with any of what they draw in [top, bottom] (dp from the body's top, the selection's centre
// at sel_y); last < first: none. dy(i, ctx): item i's centre from the selection's (NULL: Stack_item's); extent gets
// item i's Stack_item scale at pos and the same ctx.
void Stack_visibleRange(const StackSizes* s, int n, float pos, float reach, float sel_y, float top, float bottom,
						float (*dy)(int i, void* ctx), StackExtentFn extent, void* ctx, int* first, int* last);
// A cut-out stack's spacing: item i's centre from the selection's (dp) by the drawn heights h[0..n-1] (the cut-out row's
// Cut_dx stood on end, no taper); past either end, or with no heights, by the slot (Stack_item's).
float Stack_cutDy(const StackSizes* s, const float* h, int n, int i, float pos);
// A caption of h px centred on cy, kept inside the body [body_top, body_top + body_h): its top (a caption taller than
// the body: the body's top).
int Stack_captionY(int cy, int h, int body_top, int body_h);
// A card stack's item d steps out, the stack laid out to reach: opaque, fading out over the last step; 0 from reach on.
float Stack_cardAlpha(float d, float reach);

// The selected slot's centre, from the body's top: body_h/2 − cap/2.
float Stack_selectionY(float body_h, float cap);

// An item at `index` with the stack at `pos`: its centre's offset from the selection's centre (dy, down positive), its
// size (1 → scale over the first step), its distance d and whether it shows (d < 4). The step to neighbour 1 is
// h/2 + g + h·s/2, then h·s + g per further step; items below the selection sit a further cap · min(1, index − pos)
// lower.
typedef struct {
	float dy, scale, d;
	bool visible;
} StackItem;
StackItem Stack_item(const StackSizes* s, float index, float pos);

// The edge fade's opacity at y (from the body's top): 0 at the top and bottom edges, rising to 1 over `fade` on a
// smoothstep (3t² − 2t³).
float Stack_edgeAlpha(float y, float body_h, float fade);

// Half-up rounding: floor(v + 0.5), so 196.5 → 197.
int Stack_round(float v);

// The d-pad. UP/DOWN step one item; past an end a fresh press wraps around (UP on the first item to the last,
// DOWN on the last to the first, as the List), a held key stops; an empty tab's UP/DOWN do nothing. On the main menu
// LEFT/RIGHT switch tab on a fresh press (held: nothing; L1/R1 stay the root's own). In a game list LEFT/RIGHT do
// nothing.
typedef enum { STACK_KEY_UP,
			   STACK_KEY_DOWN,
			   STACK_KEY_LEFT,
			   STACK_KEY_RIGHT } StackKey;
typedef enum { STACK_NAV_NONE,		// nothing moves (the key is still the stack's)
			   STACK_NAV_MOVE,		// the selection moves to .sel
			   STACK_NAV_SWITCH_TAB // the tab steps by .dir (−1 / +1)
} StackNavAction;
typedef struct {
	StackNavAction action;
	int sel; // the selection after the key (unchanged unless MOVE)
	int dir; // SWITCH_TAB: −1 or +1
} StackNav;
StackNav Stack_navigate(int n, int sel, StackKey key, bool fresh, bool main_menu);

#endif
