#ifndef __KB_KEYS_H__
#define __KB_KEYS_H__

// The on-screen keyboard's keys and how the highlight moves on them (ui_keyboard.c), the same layout as nx-mobile's
// NX keyboard (NxKeys.kt) minus its Paste key (no clipboard here). Header-only so it can be unit-tested on the host
// without SDL: see tests/test_kb_keys.c. Both pages have the same five rows, so the highlight keeps its place when the
// page flips.

typedef enum {
	KB_KEY_CHAR,
	KB_KEY_SHIFT,
	KB_KEY_SYMBOLS, // flips between the letters and symbols pages
	KB_KEY_SPACE,
	KB_KEY_BACKSPACE,
	KB_KEY_DONE, // the prompt's confirm, labelled with its own word ("OK", "Search")
} KbKeyKind;

typedef struct {
	KbKeyKind kind;
	char c; // KB_KEY_CHAR only: the lowercase / unshifted character
} KbKey;

enum { KB_PAGE_LETTERS,
	   KB_PAGE_SYMBOLS,
	   KB_PAGES };

#define KB_KEY_ROWS 5
#define KB_KEY_COLS_MAX 10
// KbPos.row for the input field: UP from the top key row lands there
#define KB_FIELD_ROW -1
// where the highlight starts: the middle of the letters (g)
#define KB_HOME_ROW 2
#define KB_HOME_COL 4

typedef struct {
	int row, col;
} KbPos;

typedef enum { KB_DIR_UP,
			   KB_DIR_DOWN,
			   KB_DIR_LEFT,
			   KB_DIR_RIGHT } KbDir;

#define KB_C(ch) {KB_KEY_CHAR, ch}
#define KB_K(kind) {kind, 0}
#define KB_BOTTOM_ROW {KB_K(KB_KEY_SYMBOLS), KB_C('.'), KB_K(KB_KEY_SPACE), KB_C('-'), KB_K(KB_KEY_DONE)}

static const KbKey kb_pages[KB_PAGES][KB_KEY_ROWS][KB_KEY_COLS_MAX] = {
	{
		{KB_C('1'), KB_C('2'), KB_C('3'), KB_C('4'), KB_C('5'), KB_C('6'), KB_C('7'), KB_C('8'), KB_C('9'), KB_C('0')},
		{KB_C('q'), KB_C('w'), KB_C('e'), KB_C('r'), KB_C('t'), KB_C('y'), KB_C('u'), KB_C('i'), KB_C('o'), KB_C('p')},
		{KB_C('a'), KB_C('s'), KB_C('d'), KB_C('f'), KB_C('g'), KB_C('h'), KB_C('j'), KB_C('k'), KB_C('l'), KB_C('@')},
		{KB_K(KB_KEY_SHIFT), KB_C('z'), KB_C('x'), KB_C('c'), KB_C('v'), KB_C('b'), KB_C('n'), KB_C('m'), KB_C('_'),
		 KB_K(KB_KEY_BACKSPACE)},
		KB_BOTTOM_ROW,
	},
	{
		{KB_C('1'), KB_C('2'), KB_C('3'), KB_C('4'), KB_C('5'), KB_C('6'), KB_C('7'), KB_C('8'), KB_C('9'), KB_C('0')},
		{KB_C('!'), KB_C('#'), KB_C('$'), KB_C('%'), KB_C('^'), KB_C('&'), KB_C('*'), KB_C('('), KB_C(')'), KB_C('+')},
		{KB_C('='), KB_C('/'), KB_C('\\'), KB_C(':'), KB_C(';'), KB_C('\''), KB_C('"'), KB_C(','), KB_C('?'), KB_C('~')},
		{KB_K(KB_KEY_SHIFT), KB_C('<'), KB_C('>'), KB_C('['), KB_C(']'), KB_C('{'), KB_C('}'), KB_C('|'), KB_C('`'),
		 KB_K(KB_KEY_BACKSPACE)},
		KB_BOTTOM_ROW,
	},
};
static const int kb_row_lens[KB_KEY_ROWS] = {10, 10, 10, 10, 5};

#undef KB_C
#undef KB_K
#undef KB_BOTTOM_ROW

static inline const KbKey* KbKeys_row(int page, int row) {
	return kb_pages[page][row];
}

static inline int KbKeys_rowLen(int page, int row) {
	(void)page;
	return kb_row_lens[row];
}

// A key's width in half key units: Space spans three keys; the confirm key two and a half (its word with room either
// side); shift, backspace and #+= one and a half; the rest one. Every row is stretched to the same width, so its keys
// share it by these weights.
static inline int KbKeys_width(KbKeyKind kind) {
	switch (kind) {
	case KB_KEY_SPACE:
		return 6;
	case KB_KEY_DONE:
		return 5;
	case KB_KEY_SHIFT:
	case KB_KEY_SYMBOLS:
	case KB_KEY_BACKSPACE:
		return 3;
	default:
		return 2;
	}
}

// The row's total width in half key units.
static inline int KbKeys_rowUnits(int page, int row) {
	int total = 0;
	for (int c = 0; c < KbKeys_rowLen(page, row); c++)
		total += KbKeys_width(KbKeys_row(page, row)[c].kind);
	return total;
}

// Key col's centre in the row, in half key units doubled (integral): its left edge * 2 + its width.
static inline int KbKeys_centre2(int page, int row, int col) {
	int left = 0;
	for (int c = 0; c < col; c++)
		left += KbKeys_width(KbKeys_row(page, row)[c].kind);
	return left * 2 + KbKeys_width(KbKeys_row(page, row)[col].kind);
}

// The key in `row` whose centre is nearest `at`'s, each row's centres taken as a share of its own width (rows differ
// in total width); a tie goes to the left key.
static inline int KbKeys_nearest(int page, KbPos at, int row) {
	long from_n = KbKeys_centre2(page, at.row, at.col), from_d = KbKeys_rowUnits(page, at.row);
	long to_d = KbKeys_rowUnits(page, row);
	int best = 0;
	long best_dist = -1;
	for (int c = 0; c < KbKeys_rowLen(page, row); c++) {
		// |to_n/to_d - from_n/from_d| scaled by to_d * from_d
		long d = KbKeys_centre2(page, row, c) * from_d - from_n * to_d;
		if (d < 0)
			d = -d;
		if (best_dist < 0 || d < best_dist)
			best = c, best_dist = d;
	}
	return best;
}

// Where the highlight goes from key `at` on a `dir` press: row ends and the bottom row hold it (a held direction
// stops rather than wraps); UP from the top row leaves for the field (row KB_FIELD_ROW, col kept).
static inline KbPos KbKeys_move(int page, KbPos at, KbDir dir) {
	int last = KbKeys_rowLen(page, at.row) - 1;
	switch (dir) {
	case KB_DIR_LEFT:
		return (KbPos){at.row, at.col > 0 ? at.col - 1 : 0};
	case KB_DIR_RIGHT:
		return (KbPos){at.row, at.col < last ? at.col + 1 : last};
	case KB_DIR_UP:
		if (at.row == 0)
			return (KbPos){KB_FIELD_ROW, at.col};
		return (KbPos){at.row - 1, KbKeys_nearest(page, at, at.row - 1)};
	case KB_DIR_DOWN:
		if (at.row == KB_KEY_ROWS - 1)
			return at;
		return (KbPos){at.row + 1, KbKeys_nearest(page, at, at.row + 1)};
	}
	return at;
}

#endif // __KB_KEYS_H__
