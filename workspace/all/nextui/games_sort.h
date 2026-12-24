#ifndef GAMES_SORT_H
#define GAMES_SORT_H

#include <stddef.h>

// The Games tab's order (content_cache.c's Content_allGames), SDL-free so it can be host-tested
// (common/tests/test_games_sort.c).

// Display name, case-insensitive; equal names by console tag (case-insensitive); 0 when both match. NULL reads as "".
int Content_compareGames(const char* name_a, const char* tag_a, const char* name_b, const char* tag_b);

// A ROM index row's label, "<name> (<TAG>)" (content_cache.c's indexRomDir), split at its last " (": name and tag, each cut
// to its buffer. A label not ending in such a tag (or with nothing before it) is all name, tag "".
void Content_splitGameLabel(const char* label, char* name, size_t name_size, char* tag, size_t tag_size);

// The list a row is in, for Content_listRowName: a list of the ROM index's rows (the Games tab, Search) or any other.
typedef enum {
	GAME_ROWS_OTHER,
	GAME_ROWS_GAMES,
	GAME_ROWS_SEARCH,
} GameRowsKind;

// A List row's name and the console tag shown after it (tag: "" for none). The index names its rows "<name> (<TAG>)"
// so they sort by console. The Games tab shows the name alone, the console being no part of a game's name there;
// Search mixes every console under a title that names none, so its rows keep the tag, as a word after the name, but
// only the index's own tag (folder_tag: the tag the index gave the ROM's folder): a label whose last brackets are
// anything else (an arcade title, which replaces the label, or a region) is the name whole. unique (may be NULL), a
// same-named run's label, wins as it is. Returns unique, label, or buf (the name, cut to size).
const char* Content_listRowName(GameRowsKind kind, const char* label, const char* unique, const char* folder_tag,
								char* buf, size_t size, char* tag, size_t tag_size);

#endif
