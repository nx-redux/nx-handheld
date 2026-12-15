#ifndef LIST_TITLE_H
#define LIST_TITLE_H

// A game list's title (Layouts > Games > PAGE TITLE: Name, Count): "Game Boy Advance  3 / 15", the list's name then
// the selection's place in it after two spaces. Either part hidden closes up, both hidden leave "" (no title; the
// status icons stay). Pure, host-tested (common/tests/test_list_title.c).

#include <stdbool.h>
#include <stddef.h>

// The whole title into out (n bytes, always terminated when n > 0): name and count, the name alone, the count alone
// ("3 / 15") or "". place is 1-based and clamped into 1..total; a list with no entries (total <= 0) has no count. A
// NULL or empty name reads as a hidden one.
void GameList_titleText(char* out, size_t n, const char* name, int place, int total, bool show_name, bool show_count);

// The same title in its two drawn parts: the name (the part a long title cuts) into name_out, the count (never cut)
// into count_out, with its two leading spaces only when a name precedes it. Either may come back "".
void GameList_titleParts(char* name_out, size_t name_n, char* count_out, size_t count_n, const char* name, int place,
						 int total, bool show_name, bool show_count);

#endif
