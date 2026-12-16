// The Games tab's order (nextui/games_sort.c): case-insensitive display name, then the console tag.
#include "../../nextui/games_sort.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int sign(int v) {
	if (v < 0)
		return -1;
	return v > 0;
}

static void name_is_case_insensitive(void) {
	assert(Content_compareGames("mario", "GB", "Zelda", "GB") < 0); // not ASCII order ('Z' < 'm')
	assert(Content_compareGames("Zelda", "GB", "mario", "GB") > 0);
	assert(Content_compareGames("Tetris", "GB", "Tetris 2", "GB") < 0); // a prefix first
	// the name decides before the tag
	assert(Content_compareGames("Alpha", "SNES", "Beta", "GB") < 0);
}

static void tag_breaks_a_tie(void) {
	assert(Content_compareGames("Tetris", "GB", "Tetris", "GBA") < 0);
	assert(Content_compareGames("Tetris", "GBA", "Tetris", "GB") > 0);
	assert(Content_compareGames("tetris", "GBC", "TETRIS", "GB") > 0); // names equal ignoring case: the tag
}

static void equal_is_zero(void) {
	assert(Content_compareGames("Tetris", "GB", "Tetris", "GB") == 0);
	assert(Content_compareGames("Tetris", "gb", "TETRIS", "GB") == 0);
	assert(Content_compareGames("", "", "", "") == 0);
	assert(sign(Content_compareGames(NULL, NULL, "", "")) == 0); // NULL reads as ""
}

static void split(const char* label, const char* want_name, const char* want_tag) {
	char name[64], tag[16];
	Content_splitGameLabel(label, name, sizeof(name), tag, sizeof(tag));
	if (strcmp(name, want_name) != 0 || strcmp(tag, want_tag) != 0) {
		printf("split(\"%s\") = \"%s\" / \"%s\", want \"%s\" / \"%s\"\n", label, name, tag, want_name, want_tag);
		assert(0);
	}
}

static void labels_split_on_the_last_tag(void) {
	split("Tetris (GB)", "Tetris", "GB");
	split("Super Mario Land (USA) (GB)", "Super Mario Land (USA)", "GB"); // a map.txt alias keeps its own parens
	split("Metal Slug X (Rev 1) (FBN)", "Metal Slug X (Rev 1)", "FBN");
	split("No tag", "No tag", "");	   // not an index label: all name
	split("Odd (tag", "Odd (tag", ""); // no closing paren
	split("(GB)", "(GB)", "");		   // nothing before the tag: all name
	split("", "", "");
	// too long for the buffers: cut, never overrun
	char name[4], tag[2];
	Content_splitGameLabel("Tetris (GBA)", name, sizeof(name), tag, sizeof(tag));
	assert(strcmp(name, "Tet") == 0 && strcmp(tag, "G") == 0);
}

int main(void) {
	name_is_case_insensitive();
	tag_breaks_a_tie();
	equal_is_zero();
	labels_split_on_the_last_tag();
	printf("test_games_sort: ok\n");
	return 0;
}
