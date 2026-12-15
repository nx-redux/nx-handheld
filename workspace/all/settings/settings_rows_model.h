#ifndef SETTINGS_ROWS_MODEL_H
#define SETTINGS_ROWS_MODEL_H

// The Settings rows' pure rules (redesign p1b spec §2-3): which control a row draws, what A does, the hint bar, the
// pixel scroll and the help card's place and text. No SDL here, so the host tests build settings_rows_model.c alone;
// settings_rows.c draws with them.

#include <stdbool.h>

#include "settings_page.h"

// The control on a row's right (spec §2 Controls)
typedef enum {
	SR_NONE,	 // nothing (BUTTON, group label, no item)
	SR_SWITCH,	 // a CYCLE of an on/off pair: a 44 x 24 dp switch
	SR_SEGMENTS, // a CYCLE of 2-4 short labels that fit beside the label
	SR_STEPPED,	 // a CYCLE of numbers, and every COLOR: the value (a COLOR's swatch before it)
	SR_PICKER,	 // any other CYCLE: the value then " ›", A opens the picker
	SR_OPENS,	 // SUBMENU (its summary) and TEXT_INPUT (its text), then "›"
	SR_VALUE,	 // STATIC, and a capture row (CYCLE with on_press): the value text only
} SRControl;

// What A does on a row (spec §2 Pad)
typedef enum {
	SR_A_OWN,  // the item's own A as before: on_press (BUTTON, capture rows), SUBMENU, TEXT_INPUT; nothing on STATIC
	SR_A_FLIP, // steps to the next value (a switch)
	SR_A_EDIT, // starts editing: LEFT/RIGHT step it, L1/R1 by 10, A or B ends
	SR_A_PICK, // opens the picker
} SRPadA;

// The index of the "on" label of an on/off pair (On/Off, Show/Hide, Enabled/Disabled, True/False, Yes/No; either
// order, case ignored), -1 when the labels are not exactly two labels of one pair.
int SR_switchOnIndex(const char* const* labels, int count);

// Segments' size rule: 2-4 labels, each at most 10 characters, at most 24 in all (UTF-8 characters, not bytes).
// Whether their text fits beside the row's label in pixels is the renderer's check (segments_fit_px below).
bool SR_segmentsFit(const char* const* labels, int count);

// Whether an item's labels may be segments: SR_segmentsFit, or, on an item marked segments, 2-5 labels of at most 10
// characters each (any total: the renderer's pixel check decides). The renderer still checks they fit in pixels.
#define SR_SEGMENTS_MARKED_MAX 5
bool SR_segmentsAllowed(const SettingItem* item);

// Labels that step as numbers: each a number (an optional + or -, digits with an optional decimal part), optionally
// ending in %, x, ms, s, m or h (case ignored, no space), except that a list of 3 or more may hold ONE other label
// at its first or last place ("Muted", 5%..100%; "Off", 1s..5s; 1..10, "Max"), and a list of 4 or more TWO at its
// first places ("Unchanged", "Muted", 5%..100%). Two labels with a word, words at both ends, or a word in the middle:
// not numeric. False for no labels.
bool SR_numericLabels(const char* const* labels, int count);

// The control for an item (spec §2 table). In order: a CYCLE with on_press (a capture row, A captures) shows its
// value (SR_VALUE); an on/off pair is a switch; numbers step (before segments: "0"/"1"/"2" would fit as segments);
// labels passing SR_segmentsAllowed with segments_fit_px (the renderer's width check) are segments; else the picker.
// A CYCLE without labels shows its value. COLOR steps. SUBMENU/TEXT_INPUT open, STATIC shows its value, the rest
// has nothing.
SRControl SR_controlFor(const SettingItem* item, bool segments_fit_px);

// What A does: OWN for every non-CYCLE/COLOR item; on a CYCLE/COLOR, a capture row (on_press without a_cycles) is
// OWN, then by control alone: SWITCH flips, SEGMENTS/STEPPED edit, PICKER picks, anything else (SR_VALUE, SR_NONE) is
// OWN. a_cycles does not make a row flip (a Layouts row of many values opens its picker or edits like any other).
SRPadA SR_padA(const SettingItem* item, SRControl c);

// The hint bar's pairs (button, LABEL) into out[], NULL-terminated; returns the count of strings written (2 per
// pair, the NULL not counted). Only whole pairs that leave room for the NULL are written (max < 1 writes nothing).
//   no item / a group label: B back
//   is_list:                 B back, X INFO (with info), A OPEN
//   editing:                 LEFT/RIGHT CHANGE, B DONE (then X INFO with info: X still opens it while editing)
//   capture row (CYCLE/COLOR with on_press, A OWN): B back, X CLEAR (only with on_clear), A SET; never X INFO
//   else B back, then X INFO when info (the selected row's description is cut), then A by item:
//     FLIP TOGGLE, PICK CHOOSE, EDIT CHANGE, SUBMENU OPEN, BUTTON SELECT, TEXT_INPUT EDIT, STATIC none
// back is "BACK" or "EXIT". X comes before A: the bar keeps A rightmost.
int SR_hints(const SettingItem* item, SRControl c, bool editing, bool info, bool is_list, const char* back,
			 const char** out, int max);

// The pixel scroll that keeps the selected row in view (spec §2 Scrolling, §1's keep-clear rule in pixels).
// row_y/row_h: each visible row's top and height in content pixels (row_y ascending, the first usually 0);
// section: which rows are group labels; the content is row_y[count-1] + row_h[count-1] tall; view_h: the list
// area's height; fade_h: the edge fades' height. Returns the scroll in [0, max(0, content - view_h)]:
//   - content that fits: 0.
//   - no valid selection: scroll only clamped.
//   - the selected row fully in view (a row taller than the view: its top).
//   - keep-clear, while a fade shows at an edge: the neighbouring row on that side (the row above / below the
//     selected one, a group label included) is WHOLE in view, so the selected row sits at least that row's height
//     from the edge; and at least fade_h from it, so a fade taller than the neighbour still never covers the
//     selected row. The fade lies over the neighbour, not over the selected row. At the list's ends the
//     neighbour is missing or is the last/first row, so the scroll reaches 0 / the end, no fade shows, and the
//     selected row may touch the edge. Both edges' rules apply together or not at all (a view too small for
//     both: plain keep-in-view, as UI_scrollKeepClear's 1-2 row pages).
//   - group labels directly above the selected row then come into view with it, and when the view still has room
//     the row above them is whole too (the labels clear of the top fade) - each only as far as the rules above
//     still hold.
//   - within what is left, the scroll moves as little as possible from scroll.
int SR_keepInView(const int* row_y, const int* row_h, const bool* section, int count, int selected, int scroll,
				  int view_h, int fade_h);

// The help card (spec §3)
typedef struct {
	int x, y;	// the note's top-left
	int max_h;	// the height the note gets: its own height, or the room it is capped to (the card then scrolls)
	bool below; // under the row (else above it)
} SRHelpPlace;

// The note's width: the row's width clamped to [min_w, max_w], then to the screen less margin each side.
// (row_x is not used: SR_helpPlace moves the note left to keep it on the screen.)
int SR_helpWidth(int screen_w, int row_x, int row_w, int min_w, int max_w, int margin);

// The room below the row for a note gap under it, margin clear of the screen's bottom (>= 0). The room above is the
// same mirrored: SR_helpRoom(screen_h, screen_h - row_y - row_h, row_h, gap, margin) = row_y - gap - margin.
int SR_helpRoom(int screen_h, int row_y, int row_h, int gap, int margin);

// Where the note goes: gap below the row when note_h fits there, else gap above when it fits there, else on the
// roomier side (below on a tie) with max_h that room. x is the row's x clamped margin clear of both screen sides
// (margin when the note is wider than that allows).
SRHelpPlace SR_helpPlace(int screen_w, int screen_h, int row_x, int row_y, int row_w, int row_h, int note_w,
						 int note_h, int gap, int margin);

// SR_helpPlace's place made usable: at least min(min_h, note_h) tall (when neither side has that room the note covers
// the row), never taller than the screen less margin each side, and moved inside [margin, screen_h - margin). A place
// that already fits (max_h == note_h) comes back as it was, however short the note.
SRHelpPlace SR_helpClamp(SRHelpPlace p, int screen_h, int note_h, int min_h, int margin);

// In place: a line break inside a sentence becomes a space (spec §3). Kept: a break after . : ! ? (spaces before the
// break, and closing brackets / quotes after the stop, skipped when looking: ".)", ".\"", "!”"), before or after a blank
// line (a line of nothing but spaces is blank), at the text's start or end. A joined break next to a
// space is dropped rather than doubling the space. NULL is ignored.
void SR_helpFlow(char* text);

// A description that only says the row's name again ("Select Right C Button mapping." for "Right C Button", "Show
// advanced sound options and tweaks." for "Show Advanced Sound Options"): its words, short filler dropped and a
// trailing plural s ignored, at least 3 in 4 the label's and at most two more than the label has. Such a row shows none.
bool SR_descRedundant(const char* label, const char* desc);

// The description's first sentence into out (at a ". ", "! " or "? " not after "e.g." / "i.e." / "etc."), when more
// follows it: a row's short description, the whole one in the X card. False (out empty) for one sentence.
bool SR_descFirstSentence(const char* desc, char* out, int out_size);

#endif // SETTINGS_ROWS_MODEL_H
