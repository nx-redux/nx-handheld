// A game title cleaned for Home's cards and name line. SDL-free, host-tested by common/tests/test_home_strip.c.

#include "home_strip.h"

#include <stdbool.h>
#include <string.h>

void HomeStrip_cleanTitle(const char* in, char* out, size_t size) {
	if (!out || size == 0)
		return;
	out[0] = '\0';
	if (!in)
		return;
	size_t o = 0;
	bool space = false;
	for (const char* p = in; *p; p++) {
		if (*p == '(' || *p == '[') { // a group to its first closing bracket (either kind), as the mockup's regex
			const char* q = p + 1;
			while (*q && *q != ')' && *q != ']')
				q++;
			if (*q) {
				p = q;
				continue;
			}
		}
		if (*p == ' ' || *p == '\t') {
			space = o > 0;
			continue;
		}
		if (space && o + 1 < size)
			out[o++] = ' ';
		space = false;
		if (o + 1 < size)
			out[o++] = *p;
	}
	out[o] = '\0';
}
