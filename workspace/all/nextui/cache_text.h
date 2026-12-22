#ifndef CACHE_TEXT_H
#define CACHE_TEXT_H

// Reading the line-based text caches Home keeps on the card (home_stats_model.c, home_shelves_model.c). SDL-free.

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

// The next line of *text into line (without its newline); false at the end or when it doesn't fit.
static inline bool CacheText_nextLine(const char** text, char* line, size_t size) {
	const char* p = *text;
	if (!*p)
		return false;
	const char* eol = strchr(p, '\n');
	size_t n = eol ? (size_t)(eol - p) : strlen(p);
	if (n >= size)
		return false;
	memcpy(line, p, n);
	line[n] = '\0';
	*text = eol ? eol + 1 : p + n;
	return true;
}

#endif
