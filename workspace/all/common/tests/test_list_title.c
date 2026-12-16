// A game list's title (nextui/list_title.c): "Game Boy Advance  3 / 15", either part hidden closing up, both hidden
// leaving nothing (Layouts > Games > PAGE TITLE: Name, Count).
#include "../../nextui/list_title.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

// The whole title (n bytes, always terminated when n > 0): the parts joined, as the list draws them
static void title_text(char* out, size_t n, const char* name, int place, int total, bool show_name,
					   bool show_count) {
	if (!out || n == 0)
		return;
	char head[512], count[32];
	GameList_titleParts(head, sizeof(head), count, sizeof(count), name, place, total, show_name, show_count);
	snprintf(out, n, "%s%s", head, count);
}

static void text_is(const char* name, int place, int total, bool show_name, bool show_count, const char* want) {
	char out[64];
	memset(out, 'x', sizeof(out));
	title_text(out, sizeof(out), name, place, total, show_name, show_count);
	if (strcmp(out, want) != 0) {
		printf("titleText(\"%s\", %d, %d, %d, %d) = \"%s\", want \"%s\"\n", name ? name : "(null)", place, total,
			   show_name, show_count, out, want);
		assert(0);
	}
}

static void parts_are(const char* name, int place, int total, bool show_name, bool show_count, const char* want_name,
					  const char* want_count) {
	char n[64], c[32];
	GameList_titleParts(n, sizeof(n), c, sizeof(c), name, place, total, show_name, show_count);
	if (strcmp(n, want_name) != 0 || strcmp(c, want_count) != 0) {
		printf("titleParts(\"%s\", %d, %d, %d, %d) = \"%s\" + \"%s\", want \"%s\" + \"%s\"\n", name ? name : "(null)",
			   place, total, show_name, show_count, n, c, want_name, want_count);
		assert(0);
	}
}

static void both_parts(void) {
	text_is("Game Boy Advance", 3, 15, true, true, "Game Boy Advance  3 / 15");
}

static void one_part(void) {
	text_is("Game Boy Advance", 3, 15, true, false, "Game Boy Advance");
	text_is("Game Boy Advance", 3, 15, false, true, "3 / 15");
}

static void none(void) {
	text_is("Game Boy Advance", 3, 15, false, false, "");
	text_is("Game Boy Advance", 0, 0, false, true, ""); // no count to show, no name asked for
}

static void empty_list_names_alone(void) {
	text_is("Game Boy Advance", 0, 0, true, true, "Game Boy Advance");
	text_is("Game Boy Advance", 1, 0, true, true, "Game Boy Advance");
}

static void place_clamped(void) {
	text_is("GB", 0, 4, true, true, "GB  1 / 4");
	text_is("GB", 9, 4, true, true, "GB  4 / 4");
}

static void null_name(void) {
	text_is(NULL, 2, 5, true, true, "2 / 5");
	text_is(NULL, 2, 5, true, false, "");
	text_is("", 2, 5, true, true, "2 / 5"); // an empty name closes up as a hidden one
}

static void small_buffer(void) {
	char out[6];
	title_text(out, sizeof(out), "Game Boy Advance", 3, 15, true, true);
	assert(strcmp(out, "Game ") == 0);		   // cut to fit, terminated
	title_text(out, 0, "x", 1, 1, true, true); // a zero size writes nothing
}

// The drawn split: the name (truncatable) and the count (never cut), the count carrying its two leading spaces only
// after a name.
static void parts(void) {
	parts_are("Game Boy Advance", 3, 15, true, true, "Game Boy Advance", "  3 / 15");
	parts_are("Game Boy Advance", 3, 15, true, false, "Game Boy Advance", "");
	parts_are("Game Boy Advance", 3, 15, false, true, "", "3 / 15");
	parts_are("Game Boy Advance", 3, 15, false, false, "", "");
	parts_are("Game Boy Advance", 0, 0, true, true, "Game Boy Advance", "");
}

int main(void) {
	both_parts();
	one_part();
	none();
	empty_list_names_alone();
	place_clamped();
	null_name();
	small_buffer();
	parts();
	printf("test_list_title: all passed\n");
	return 0;
}
