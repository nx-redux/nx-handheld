#ifndef MINIMAL_BODY_H
#define MINIMAL_BODY_H

#include <stdbool.h>

#include "../common/nx_edge.h"
#include "list_body.h"

// The launcher's Minimal body on the frame: one name a line at one pitch, the selection's on a line a third of the way
// down the band, the others fading by their distance to it. SDL-free, host-tested (common/tests/test_minimal_body.c).

#define MINBODY_PITCH_EXTRA_DP 2.0f // a name's pitch over its size
#define MINBODY_ANCHOR_SHARE 0.33f	// the selection's line down the band
#define MINBODY_GROW 1.04f			// the selected name's scale, from its top left
// The distance ladder: an outline's opacity from the ceiling at the line to the floor at its reach, as (1 - t)^e; a
// thin outline on black is lost well before 0, so the last names before an edge keep the floor.
#define MINBODY_CEILING 0.5f
#define MINBODY_FLOOR 0.14f
// The ladder's exponent: the rows below the line over this, kept to [MIN, MAX]; the screen's gamma (2.2, even to the
// eye) on a tall band, gentler down to linear on a short one so its last rows still read.
#define MINBODY_ROWS_PER_STEP 4.0f
#define MINBODY_MIN_EXP 1.0f
#define MINBODY_MAX_EXP 2.2f
// A name's tag (a word in an outlined box after the name), sized at the dp factor so it keeps its share of the name.
#define MINBODY_TAG_TEXT_DP 13.0f
#define MINBODY_TAG_LINE_DP 20.0f
#define MINBODY_TAG_PAD_X_DP 8.0f
#define MINBODY_TAG_PAD_Y_DP 2.0f
#define MINBODY_TAG_GAP_DP 12.0f
#define MINBODY_TAG_RING_DP 1.0f
#define MINBODY_X_HEIGHT 0.52f // the name font's x-height as a share of its size: the tag centres on its middle

typedef struct {
	int top, bottom;			// the band: the top row's foot .. the content area's end
	int x, row_w;				// the names' left (the side margin) and their width before the grow: (w - 2 x) / 1.04
	int name_px, grown_px;		// (int)(name_dp dp + 0.5); (int)lroundf(name_px * MINBODY_GROW)
	int pitch;					// (int)((name_dp + 2) dp + 0.5)
	int fade;					// the overlay fades: (int)(LISTBODY_FADE_DP dp + 0.5)
	float line;					// the selection's line (its row's centre): MinBody_anchor
	float reach_up, reach_down; // the ladder's reach toward the top and the bottom edge
	float exponent;				// the ladder's exponent from the rows below the line
} MinBody;

// top_row: the top row's height (0: dropped; the band then starts NX_EMPTY_ROW_EDGE_DP under screen top).
// bottom_row: the bottom row's height (0: dropped; the band then ends NX_EMPTY_ROW_EDGE_DP over screen_h).
void MinBody_compute(int screen_w, int screen_h, float px_per_dp, float name_dp, int top_row, int bottom_row,
					 MinBody* out);
// The selection's line: MINBODY_ANCHOR_SHARE down the band, never above half a pitch under its top.
float MinBody_anchor(float top, float bottom, float half_pitch);
// A name's outline opacity at d from the line: MINBODY_CEILING at 0 down to MINBODY_FLOOR at reach and past it.
float MinBody_outlineAlpha(float d, float reach, float exponent); // reach <= 0: 0
float MinBody_exponent(float rows_below);
// The line's distance to an edge and half a pitch past it.
float MinBody_reach(float line_to_edge, float pitch);
// lit false (the bottom row holds the focus): no name fills or grows.
float MinBody_fill(int i, float pos, bool lit);	 // clamp(1 - |i - pos|, 0, 1)
float MinBody_scale(int i, float pos, bool lit); // 1 + (MINBODY_GROW - 1) * fill
// Name i's top at the shown position pos: line - pitch / 2 + (i - pos) * pitch, plus the grow of the names before it
// among floor(pos) .. ceil(pos) (pitch * (MINBODY_GROW - 1) * fill each).
float MinBody_nameY(const MinBody* b, int i, float pos, bool lit);
// Name i's opacity: its ladder place (d = its centre less the line; reach_up above, reach_down below), up to 1 as it
// fills: ladder + (1 - ladder) * fill.
float MinBody_alpha(const MinBody* b, int i, float pos, bool lit);
// The names a frame draws, [*first, *end), one past each edge for the letters' tails (the grow ignored):
// first = max(0, floor(pos - (line - top) / pitch - 0.5)), end = min(count, ceil(pos + (bottom - line) / pitch + 0.5)
// + 1). count <= 0: both 0.
void MinBody_window(const MinBody* b, float pos, int count, int* first, int* end);
bool MinBody_moreAbove(const MinBody* b, float pos, bool lit);			  // nameY(0) < top - 0.5
bool MinBody_moreBelow(const MinBody* b, int count, float pos, bool lit); // nameY(count - 1) + pitch > bottom + 0.5
// A name's room before the grow with a tag taking tag_room (its gap and width; 0: none): max(0, row_w - tag_room).
int MinBody_nameRoom(const MinBody* b, int tag_room);

typedef struct {
	int text_px;				 // the word's font size
	int pad_x, pad_y, ring, gap; // ring: the outline, at least 1 px
	int w, h;					 // text_w + 2 pad_x; the line + 2 pad_y
} MinBodyTag;
// Each value (int)(dp * px_per_dp + 0.5).
MinBodyTag MinBody_tag(float px_per_dp, int text_w);
// The tag's top left for a name at (x, y) drawn at scale whose visible text is name_w wide: its gap after the text,
// centred on the x-height's middle: tx = x + lroundf(scale * (name_w + gap)),
// ty = lroundf(y + scale * (ascent - MINBODY_X_HEIGHT / 2 * name_px)) - h / 2.
void MinBody_tagAt(int x, float y, float scale, int name_w, int ascent, int name_px, const MinBodyTag* t, int* tx,
				   int* ty);

#endif
