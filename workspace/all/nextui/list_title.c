#include "list_title.h"

#include <stdio.h>

void GameList_titleParts(char* name_out, size_t name_n, char* count_out, size_t count_n, const char* name, int place,
						 int total, bool show_name, bool show_count) {
	bool has_name = show_name && name && name[0];
	bool has_count = show_count && total > 0;
	if (place < 1)
		place = 1;
	if (place > total)
		place = total;
	if (name_out && name_n > 0)
		snprintf(name_out, name_n, "%s", has_name ? name : "");
	if (count_out && count_n > 0) {
		if (has_count)
			snprintf(count_out, count_n, "%s%d / %d", has_name ? "  " : "", place, total);
		else
			count_out[0] = '\0';
	}
}

void GameList_titleText(char* out, size_t n, const char* name, int place, int total, bool show_name, bool show_count) {
	if (!out || n == 0)
		return;
	char head[512], count[32];
	GameList_titleParts(head, sizeof(head), count, sizeof(count), name, place, total, show_name, show_count);
	snprintf(out, n, "%s%s", head, count);
}
