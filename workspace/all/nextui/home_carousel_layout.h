#ifndef HOME_CAROUSEL_LAYOUT_H
#define HOME_CAROUSEL_LAYOUT_H

#include <stdbool.h>

#include "home_layout.h"		// HomeDir, HOME_MAX_PINS
#include "home_shelves_model.h" // HOMESHELF_ITEMS

// Home's Carousel (Layouts > Home layout: Carousel): which items its row holds, in order, and its D-pad over the row
// and the bottom row's tools. Pure, host-tested (common/tests/test_home_carousel_layout.c); the row itself is placed
// by carousel_place.h / cutout_place.h as a game list's Carousel is.

// All games, the two stat cards, Continue (or Pick a game), the pins and the shelves' games
#define HOMECAR_MAX (4 + HOME_MAX_PINS + HOMESHELF_ITEMS)

typedef enum { HOMECAR_ALL,					// All games: the library's count over a mosaic of the recent games
			   HOMECAR_MOST,				// the Most played card
			   HOMECAR_MONTH,				// the This month card
			   HOMECAR_CONTINUE,			// the last game played
			   HOMECAR_PICK,				// Pick a game, in Continue's place before anything was played
			   HOMECAR_PIN,					// a pinned game (ref: its index)
			   HOMECAR_SHELF } HomeCarKind; // a shelf's game (ref: the shelf item's index)
typedef struct {
	HomeCarKind kind;
	int ref; // the pin's or shelf game's index, else 0
} HomeCarRow;

typedef struct {
	bool stats;			// Layouts > Home > Stats on
	bool has_continue;	// a game was played
	bool most_has_time; // the stats name a most played game with its time this month
	int npins, nshelf;
} HomeCarIn;
// All games, then Most played (stats, Continue and a time) and This month (stats, Continue), then Continue or Pick a
// game, the pins and the shelf games. The stat cards need a last game: the stats say nothing before the first play.
// Returns the count (at most cap).
int HomeCar_rows(const HomeCarIn* in, HomeCarRow* out, int cap);
// The row Home opens on: Continue or Pick a game (0 when neither is there).
int HomeCar_initial(const HomeCarRow* rows, int n);

typedef enum { HOMECAR_STAY,
			   HOMECAR_TO,
			   HOMECAR_SWITCH_TAB } HomeCarAct;
typedef struct {
	HomeCarAct act;
	int index; // TO: the item or the tool's square
	int dir;   // SWITCH_TAB: -1 the previous tab, +1 the next
} HomeCarMove;
// The D-pad on index: 0..count-1 the row's items, strip_first..strip_last the bottom row's tool squares after them
// (strip_first > strip_last: no tools); back: the item the tools were entered from. Across: LEFT / RIGHT along the
// row, no wrap, past either end the next tab; UP or DOWN to the tools' middle square (of two middles the left, so it
// sits under the selection); on the tools LEFT / RIGHT walk them, past their ends the next tab, UP or DOWN back to
// back. vertical: UP / DOWN along the stack, no wrap, DOWN past its end to the first tool; LEFT / RIGHT the next tab;
// on the tools UP goes back.
HomeCarMove HomeCar_step(int index, int count, HomeDir dir, int strip_first, int strip_last, int back, bool vertical);

#endif
