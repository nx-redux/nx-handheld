#ifndef CUTOUT_PLACE_H
#define CUTOUT_PLACE_H

#include <stdbool.h>

#include "carousel_place.h"

// A game list's Carousel with a cut-out Art type (3D box, 2D box, Wheel, Mix) in dp: the centred row (a slot the box
// art is fitted whole into, each picture spaced by its drawn width, the side items fading and stepping down as the
// Portrait cards do) and the left-anchored one (each picture in a place of its own shape). The main-menu tabs' slots
// (Consoles, Collections, Tools), their fades, counts and names, in dp. SDL-free, host-tested
// (common/tests/test_cutout_place.c).

#define CUT_SPEC_W 170.0f // the box art slot at full size
#define CUT_SPEC_H 150.0f
#define CUT_SLOT_MAX 1.3f			 // the most the slot grows into a tall box, of its full size
#define CUT_SLOT_MARGIN 16.0f		 // the grown block's least room over and under it
#define CUT_CAPTION_GAP 18.0f		 // the slot to its caption, x the slot's fit (plus CAR_RING_ROOM)
#define CUT_BOX_MAX_SHARE 0.3f		 // the slot's most of the body's width
#define CUT_PLACEHOLDER_ASPECT 0.72f // the placeholder case: a portrait game case
#define CUT_BOX3D_ASPECT 0.8f		 // a 3D box render's usual shape: a front a little narrower than tall
#define CUT_WHEEL_ASPECT 2.5f		 // a wheel's usual shape: a wide logo
#define CUT_MIX_ASPECT (384.0f / 288.0f)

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

// The main-menu tabs' rows: Consoles' logo slot, the Tools tab's (and the Tools listing's) and the Collections tab's.
typedef enum {
	CUT_MENU_LOGO,
	CUT_MENU_TOOL,
	CUT_MENU_COLLECTION,
} CutMenuSlot;
#define CUT_LOGO_SPEC_W 330.0f // the logo slot at full size
#define CUT_LOGO_SPEC_H 130.0f
#define CUT_LOGO_SELECTED 0.8f // the selected console, of the logo slot: it stands out from its sides
#define CUT_LOGO_SIDE 0.45f	   // the side consoles, of the logo slot
#define CUT_LOGO_GAP 28.0f
#define CUT_TOOL_W 150.0f // sized to a tool, so the focused tool and two each side sit close
#define CUT_COLL_W 240.0f // wider: a collection's name shrinks less
#define CUT_MENU_SLOT_H 160.0f
#define CUT_MENU_SLOT_GAP 14.0f
#define CUT_TOOL_SIDE 0.62f
#define CUT_COLL_SIDE 0.5f	   // the selected collection's name twice its neighbours'
#define CUT_CONTENT_GAP_K 2.0f // Tools and Collections step by their items' content, the slot gap doubled
#define CUT_PAD_MAX_SHARE 0.6f // the selected console's pad, at most, of the body's width
#define CUT_PAD_W_K 2.8f	   // a console's pad box, of its logo slot's height
#define CUT_PAD_H_K 1.8f
#define CUT_SMALL_CONSOLE 0.85f	   // the small screen's Consoles slot: at full size the pad crowds the tabs
#define CUT_MENU_REACH 4.0f		   // steps out an item shows
#define CUT_MENU_FIRST_ALPHA 0.35f // the first neighbour's opacity on Consoles and Collections
#define CUT_MENU_FAR_ALPHA 0.2f	   // from two steps out
#define CUT_COUNT_DP 14.0f		   // a count's text at full size
#define CUT_COUNT_MIN_DP 11.0f	   // the least a count is drawn at under a scaled side item
#define CUT_COUNT_UNDER_LOGO 8.0f  // a console's count under its logo as drawn, scaled with the item
#define CUT_COUNT_UNDER_NAME 6.0f  // a collection's count under its name
#define CUT_NAME_PAD 8.0f		   // a tool's or a collection's name, each side: "Achievements" fits the tool slot whole
#define CUT_SLOT_TEXT_PAD 12.0f	   // a logo-less console's name, each side
#define CUT_NAME_LINE 1.15f		   // a slot name's line step, of its size
#define CUT_NAME_LINES 2
#define CUT_LOGO_NAME_DP 24.0f			 // a logo-less console's name, x k
#define CUT_TOOL_ICON_DP 60.0f			 // x k
#define CUT_TOOL_ICON_GAP 12.0f			 // the icon to the name, x k
#define CUT_TOOL_NAME_DP 17.0f			 // x k
#define CUT_TOOL_LONGEST_EM (12 * 0.62f) // the longest tool name line, "Achievements", in ems, a little generous
#define CUT_COLL_NAME_DP 30.0f			 // x k
#define CUT_COLL_NAME_MIN_DP 17.0f		 // the least it shrinks to, x k
#define CUT_COLL_FIT_MARGIN 1.0f		 // the longest word's room inside the width: rounding never breaks it

// A main-menu row: g its slot (w x h), side scale, gap (Tools and Collections: the content gap, x CUT_CONTENT_GAP_K)
// and taper 1; k the slot's content scale; row_top and centre from the box's top (dp).
typedef struct {
	CarGeom g;
	float k, row_top, centre;
} CutMenuRow;
// A main-menu slot in a box on a body body_w wide: Consoles' the selected part of the logo slot fitted to the box's
// height, then shrunk (gap and all) so its pad is at most CUT_PAD_MAX_SHARE of the body, and CUT_SMALL_CONSOLE of that
// on the small screen; Tools' and Collections' their slot fitted to the box's height. k: the slot's width over its full
// size, at most 1. The row (the slot and its ring room) centred in the box, never above CAR_RING_ROOM. body_w <= 0: no
// pad hold.
CutMenuRow Cut_menuRow(CutMenuSlot slot, float box, float body_w, bool small);
// A Consoles or Collections item's opacity d (any sign) steps out: 1, CUT_MENU_FIRST_ALPHA one step out,
// CUT_MENU_FAR_ALPHA from two to three, out at CUT_MENU_REACH; linear between, so a slide stays smooth.
float Cut_menuAlpha(float d);
float Cut_menuItemAlpha(CutMenuSlot slot, float d); // Cut_menuAlpha; Tools: Cut_alpha at CUT_MENU_REACH
// The extra scale a count takes in an item drawn at scale: back up to CUT_COUNT_MIN_DP as drawn, never shrunk; 1 for
// scale <= 0.
float Cut_countGrowth(float scale);
float Cut_countScale(float scale); // scale x Cut_countGrowth(scale): the count's drawn scale
// The room a console's count takes under its logo in an item at scale, its line line_h tall at full size: the gap
// scaled with the item and the line as drawn; none without a line (line_h <= 0).
float Cut_countRoom(float scale, float line_h);
// A logo of aspect (w / h) fitted whole in a slot_w x slot_h slot: its height; unknown (<= 0) half the slot.
float Cut_logoDrawnH(float slot_w, float slot_h, float aspect);
// A count's top under its logo drawn_h tall, from the item's centre, in an item at scale.
float Cut_logoCountTop(float drawn_h, float scale);
// A collection name's size at content scale k: CUT_COLL_NAME_DP x k, shrunk until its longest word (word_w wide at
// that size) fits CUT_COLL_FIT_MARGIN inside avail, so no word breaks; never under CUT_COLL_NAME_MIN_DP x k.
float Cut_collNameDp(float word_w, float avail, float k);
// A tool name's size in a slot slot_w wide: CUT_TOOL_NAME_DP x k, never wider than "Achievements" fits between the
// name's padding, so a two-word name keeps its two lines.
float Cut_toolNameDp(float slot_w, float k);
// An item's width in a Tools or Collections row: the wider of its parts a and b, plus the name's padding each side; at
// most the slot's.
float Cut_contentW(float a, float b, float slot_w);
typedef struct {
	float w, h;
} CutPadBox;
CutPadBox Cut_padBox(float slot_h); // a console's pad box, the row and the stack alike
// A tool name's two lines as the tiles fix them ("Retro\nAchievements"); else NULL (the name breaks balanced).
const char* Cut_toolLines(const char* name);
#define CUT_LINES_MAX 3 // the most lines Cut_balancedLines breaks a name into
// A slot name on at most max_lines (1 to CUT_LINES_MAX) lines in max_w: fewest lines, then the split whose longest
// line is shortest (ties: the more even, then the earlier); a '\n' a forced break, the rest on the lines left; when no
// split fits, each line but the last as many words as fit and the last the rest (the caller ellipsizes it). Runs of
// spaces count as one. measure(text, ctx): its width in the caller's font. Lines into lines[0..] (each cut to 255
// bytes, the unused ones empty); returns the count (0: empty).
int Cut_balancedLines(const char* text, int max_w, int (*measure)(const char*, void*), void* ctx,
					  char lines[CUT_LINES_MAX][256], int max_lines);

#endif
