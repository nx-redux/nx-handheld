#ifndef GAMES_SORT_H
#define GAMES_SORT_H

#include <stddef.h>

// The Games tab's order (content.c's Content_allGames), SDL-free so it can be host-tested
// (common/tests/test_games_sort.c).

// Display name, case-insensitive; equal names by console tag (case-insensitive); 0 when both match. NULL reads as "".
int Content_compareGames(const char* name_a, const char* tag_a, const char* name_b, const char* tag_b);

// A ROM index row's label, "<name> (<TAG>)" (content.c's indexRomDir), split at its last " (": name and tag, each cut
// to its buffer. A label not ending in such a tag (or with nothing before it) is all name, tag "".
void Content_splitGameLabel(const char* label, char* name, size_t name_size, char* tag, size_t tag_size);

#endif
