// Host unit test for ui/kb_keys.h (the keyboard's layout and highlight moves). Built with AddressSanitizer by run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ui/kb_keys.h"

static const KbKey* key_at(int page, int row, int col) {
	assert(col >= 0 && col < KbKeys_rowLen(page, row));
	return &KbKeys_row(page, row)[col];
}

int main(void) {
	// both pages: five rows, the same bottom row
	for (int p = 0; p < KB_PAGES; p++) {
		assert(KbKeys_rowLen(p, 0) == 10);
		assert(KbKeys_rowLen(p, 1) == 10);
		assert(KbKeys_rowLen(p, 2) == 10);
		assert(KbKeys_rowLen(p, 3) == 10);
		assert(KbKeys_rowLen(p, 4) == 5);
		assert(key_at(p, 3, 0)->kind == KB_KEY_SHIFT);
		assert(key_at(p, 3, 9)->kind == KB_KEY_BACKSPACE);
		assert(key_at(p, 4, 0)->kind == KB_KEY_SYMBOLS);
		assert(key_at(p, 4, 1)->kind == KB_KEY_CHAR && key_at(p, 4, 1)->c == '.');
		assert(key_at(p, 4, 2)->kind == KB_KEY_SPACE);
		assert(key_at(p, 4, 3)->kind == KB_KEY_CHAR && key_at(p, 4, 3)->c == '-');
		assert(key_at(p, 4, 4)->kind == KB_KEY_DONE);
	}
	assert(key_at(KB_PAGE_LETTERS, 1, 0)->c == 'q');
	assert(key_at(KB_PAGE_LETTERS, 2, 9)->c == '@');
	assert(key_at(KB_PAGE_LETTERS, 3, 8)->c == '_');
	assert(key_at(KB_PAGE_SYMBOLS, 1, 0)->c == '!');
	assert(key_at(KB_PAGE_SYMBOLS, 3, 8)->c == '`');

	// every printable ASCII character is typeable from one of the pages (space via the Space key)
	for (int ch = '!'; ch <= '~'; ch++) {
		int found = 0;
		for (int p = 0; p < KB_PAGES && !found; p++)
			for (int r = 0; r < KB_KEY_ROWS && !found; r++)
				for (int c = 0; c < KbKeys_rowLen(p, r) && !found; c++) {
					const KbKey* k = key_at(p, r, c);
					if (k->kind == KB_KEY_CHAR && (k->c == ch || (ch >= 'A' && ch <= 'Z' && k->c == ch - 'A' + 'a')))
						found = 1;
				}
		if (!found)
			fprintf(stderr, "missing '%c'\n", ch);
		assert(found);
	}

	// widths: Space the widest, then the confirm key; the bottom row as wide as the letter rows (10 keys)
	assert(KbKeys_width(KB_KEY_SPACE) == 6);
	assert(KbKeys_width(KB_KEY_DONE) == 5);
	assert(KbKeys_width(KB_KEY_CHAR) == 2);
	assert(KbKeys_rowUnits(KB_PAGE_LETTERS, 4) == 3 + 2 + 6 + 2 + 5);

	// LEFT/RIGHT stop at the row ends
	KbPos at = {2, 0};
	assert(KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_LEFT).col == 0);
	at = (KbPos){2, 9};
	assert(KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_RIGHT).col == 9);
	at = (KbPos){2, 4};
	assert(KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_RIGHT).col == 5);

	// UP from the top row leaves for the field; DOWN on the bottom row holds
	at = (KbPos){0, 3};
	assert(KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_UP).row == KB_FIELD_ROW);
	at = (KbPos){4, 2};
	KbPos to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_DOWN);
	assert(to.row == 4 && to.col == 2);

	// a row change lands on the nearest centre: g (2,4) down -> v? row 3 is shift(3) z..m _ (2 each) backspace(3)
	at = (KbPos){3, 0}; // shift down -> #+=
	to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_DOWN);
	assert(to.row == 4 && to.col == 0);
	at = (KbPos){3, 9}; // backspace down -> Done
	to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_DOWN);
	assert(to.row == 4 && to.col == 4);
	at = (KbPos){3, 4}; // c down -> space
	to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_DOWN);
	assert(to.row == 4 && to.col == 2);
	at = (KbPos){4, 2}; // space up -> a middle key of the z row (v or b)
	to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_UP);
	assert(to.row == 3 && (to.col == 4 || to.col == 5));
	at = (KbPos){4, 4}; // Done up -> _ (its centre is nearer than backspace's)
	to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_UP);
	assert(to.row == 3 && to.col == 8);
	at = (KbPos){1, 6}; // straight rows keep the column
	to = KbKeys_move(KB_PAGE_LETTERS, at, KB_DIR_DOWN);
	assert(to.row == 2 && to.col == 6);

	assert(KB_HOME_ROW == 2 && KB_HOME_COL == 4);
	puts("test_kb_keys: ok");
	return 0;
}
