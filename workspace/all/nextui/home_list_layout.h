#ifndef HOME_LIST_LAYOUT_H
#define HOME_LIST_LAYOUT_H

#include <stdbool.h>

// Home's List and Minimal rows: Continue (or the Carousel's Pick a game page), the pinned games in pin order, then the
// shown shelves' games; the outlined reason tag after a row's name; the Minimal's held-key glide. What the rows are,
// not how they draw (gamelist.c's List, home.c's Minimal on the List's rows). Pure, host-tested
// (common/tests/test_home_list_layout.c). Units are screen px.

typedef enum { HOMELIST_CONTINUE,
			   HOMELIST_GAME,
			   HOMELIST_SHELF } HomeListKind;

typedef struct {
	HomeListKind kind;
	int ref; // 0 for Continue, the pinned game's index, the shelf game's index (home.c's shelf_games)
} HomeListItem;

// The rows: Continue (or Pick a game), ngames pins (Continue's own excluded by the caller), nshelf shelf games
// (negative counts read as 0).
int HomeList_count(int ngames, int nshelf);
// Row i (clamped into the list) as its kind and index.
HomeListItem HomeList_item(int i, int ngames, int nshelf);
// A selection kept on a row after a rebuild: the last row when the list got shorter, never below 0.
int HomeList_clampSel(int sel, int ngames, int nshelf);

// The reason tag after a name: its word text_w wide on a th tall line, padded 8 dp across and 1 dp down inside a
// fully round 1 dp outline (line >= 1 px), 12 dp after the name's visible end; each (int)(dp * px_per_dp + 0.5).
typedef struct {
	int pad_x, pad_y, line, gap;
	int w, h; // text_w + 2 pad_x, th + 2 pad_y
} HomeListOutlineTag;
HomeListOutlineTag HomeList_outlineTag(float px_per_dp, int th, int text_w);

// The Minimal's glide (Home's and the tabs' and game lists'): a held UP/DOWN, from its first repeat, moves the names
// at a speed rising from the repeat's (MIN_GLIDE_V0 names/s) to MIN_GLIDE_MAX over MIN_GLIDE_RAMP_MS; let go, they ease
// out (HomeMin_easeOut) into the next name the glide was heading for, never coasting past it, the ease starting at the
// glide's speed (MIN_SETTLE_MIN_MS to MIN_SETTLE_MAX_MS long).
#define MIN_GLIDE_V0 10.0f // PAD_REPEAT_INTERVAL's rate
#define MIN_GLIDE_MAX 24.0f
#define MIN_GLIDE_RAMP_MS 1200
#define MIN_SETTLE_MIN_MS 60
#define MIN_SETTLE_MAX_MS 300 // a one-name slide's
typedef struct {
	int dir;   // +1 down, -1 up; 0 not gliding
	float pos; // the shown position (a name's index)
	float v;   // names/s
	unsigned start, last;
} HomeMinGlide;
void HomeMin_glideStart(HomeMinGlide* g, int dir, float pos, unsigned now);
// A frame at `now`: on at the speed reached, clamped to the n names. Returns the position.
float HomeMin_glideStep(HomeMinGlide* g, unsigned now, int n);
// Let go: the name it settles on (the next whole one ahead, within the n) and the ease's length (*ms); the glide ends.
int HomeMin_glideSettle(HomeMinGlide* g, int n, unsigned* ms);
// Cubic ease out (its start speed 3 x the distance / its length).
float HomeMin_easeOut(float t);

#endif
