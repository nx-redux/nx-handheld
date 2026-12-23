// The Games tab's order, SDL-free (common/tests/test_games_sort.c). content_cache.c's Content_allGames applies it.

#include "games_sort.h"

#include <string.h>
#include <strings.h>

int Content_compareGames(const char* name_a, const char* tag_a, const char* name_b, const char* tag_b) {
	int c = strcasecmp(name_a ? name_a : "", name_b ? name_b : "");
	if (c)
		return c;
	return strcasecmp(tag_a ? tag_a : "", tag_b ? tag_b : "");
}

// Copy n bytes of src into out (size > 0), cut to fit, NUL-terminated.
static void copyCut(char* out, size_t size, const char* src, size_t n) {
	if (!out || size == 0)
		return;
	if (n >= size)
		n = size - 1;
	memcpy(out, src, n);
	out[n] = '\0';
}

void Content_splitGameLabel(const char* label, char* name, size_t name_size, char* tag, size_t tag_size) {
	if (!label)
		label = "";
	size_t len = strlen(label);
	const char* open = NULL;
	if (len > 0 && label[len - 1] == ')') {
		// the last " (" before the closing paren: the tag the index appended
		for (const char* p = label + len - 1; p > label; p--) {
			if (*p == '(' && p[-1] == ' ') {
				open = p;
				break;
			}
		}
	}
	if (!open || open - 1 == label) { // no tag, or nothing before it: all name
		copyCut(name, name_size, label, len);
		copyCut(tag, tag_size, "", 0);
		return;
	}
	copyCut(name, name_size, label, (size_t)(open - 1 - label));
	copyCut(tag, tag_size, open + 1, (size_t)(label + len - 1 - (open + 1)));
}

const char* Content_listRowName(GameRowsKind kind, const char* label, const char* unique, const char* folder_tag,
								char* buf, size_t size, char* tag, size_t tag_size) {
	copyCut(tag, tag_size, "", 0);
	if (!label)
		label = "";
	if (unique)
		return unique;
	if (kind == GAME_ROWS_OTHER)
		return label;
	Content_splitGameLabel(label, buf, size, tag, tag_size);
	if (kind == GAME_ROWS_GAMES)
		copyCut(tag, tag_size, "", 0);
	else if (tag && tag[0] && strcmp(tag, folder_tag ? folder_tag : "") != 0) {
		copyCut(tag, tag_size, "", 0); // not the index's tag: the whole label is the name
		return label;
	}
	return buf;
}
