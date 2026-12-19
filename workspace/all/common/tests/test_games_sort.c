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

static const char* row(GameRowsKind kind, const char* label, const char* unique, const char* folder_tag, char* tag) {
	static char buf[128];
	return Content_listRowName(kind, label, unique, folder_tag, buf, sizeof(buf), tag, 16);
}

static void row_names_drop_or_keep_the_tag(void) {
	char tag[16];
	// a Games tab row: the name alone, the index's tag dropped
	assert(strcmp(row(GAME_ROWS_GAMES, "Tetris (GB)", NULL, "", tag), "Tetris") == 0 && tag[0] == '\0');
	// a region in the name stays the name's: only the index's last tag goes
	assert(strcmp(row(GAME_ROWS_GAMES, "Tetris (USA) (GB)", NULL, "", tag), "Tetris (USA)") == 0 && !tag[0]);
	// a Search row: the name, and the tag as its own word when it is the ROM folder's
	assert(strcmp(row(GAME_ROWS_SEARCH, "Tetris (GB)", NULL, "GB", tag), "Tetris") == 0 && strcmp(tag, "GB") == 0);
	// a Search row whose last brackets are a region, not the folder's tag: the whole label, no tag
	assert(strcmp(row(GAME_ROWS_SEARCH, "Tetris (USA)", NULL, "GB", tag), "Tetris (USA)") == 0 && !tag[0]);
	// an arcade title with brackets (it replaces the index's label): kept whole
	assert(strcmp(row(GAME_ROWS_SEARCH, "Street Fighter II (World 910522)", NULL, "FBN", tag),
				  "Street Fighter II (World 910522)") == 0 &&
		   !tag[0]);
	// nested parens: the split is at the last " (", so a tag of "v2)" is not the folder's and the label stays whole
	assert(strcmp(row(GAME_ROWS_SEARCH, "Foo (Hack (v2))", NULL, "GB", tag), "Foo (Hack (v2))") == 0 && !tag[0]);
	assert(strcmp(row(GAME_ROWS_SEARCH, "Foo (Hack (v2)) (GB)", NULL, "GB", tag), "Foo (Hack (v2))") == 0 &&
		   strcmp(tag, "GB") == 0);
	// an untagged Roms folder: the index's tag is the folder's name
	assert(strcmp(row(GAME_ROWS_SEARCH, "Doom (Ports)", NULL, "Ports", tag), "Doom") == 0 &&
		   strcmp(tag, "Ports") == 0);
	// a same-named run's unique label wins as it is, on every list
	assert(strcmp(row(GAME_ROWS_SEARCH, "Tetris (GB)", "Tetris (Rev 1).gb", "GB", tag), "Tetris (Rev 1).gb") == 0 &&
		   !tag[0]);
	assert(strcmp(row(GAME_ROWS_GAMES, "Tetris (GB)", "Tetris (Rev 1).gb", "", tag), "Tetris (Rev 1).gb") == 0);
	// any other list: the label as it is
	assert(strcmp(row(GAME_ROWS_OTHER, "Tetris (USA)", NULL, "GB", tag), "Tetris (USA)") == 0 && !tag[0]);
}

int main(void) {
	name_is_case_insensitive();
	tag_breaks_a_tie();
	equal_is_zero();
	labels_split_on_the_last_tag();
	row_names_drop_or_keep_the_tag();
	printf("test_games_sort: ok\n");
	return 0;
}
