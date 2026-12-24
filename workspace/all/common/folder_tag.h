#ifndef FOLDER_TAG_H
#define FOLDER_TAG_H

// Roms folder tag, sort-prefix, console display name, and hidden-entry rules,
// shared by utils.c, nextui, ratools, scraper, and sync. Header-only and
// dependency-free so pure modules (and host tests) need not link utils.c.
// Tested in common/tests/test_folder_tag.c.

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

enum {
	FOLDER_TAG_TRUNCATE = 1,   // cut a tag that doesn't fit out_size (default: reject it)
	FOLDER_TAG_LAST_CLOSE = 2, // end at the name's last ')' (default: the first ')' after the '(')
};

// "Game Boy (GB)" -> "GB": the text inside the name's last '(' and its ')'.
// Returns false, with out = "", when there's no '(', no ')' after it, an empty
// "()", or (without FOLDER_TAG_TRUNCATE) a tag of out_size bytes or more.
static inline bool folderTag(const char* name, char* out, size_t out_size, int flags) {
	if (!out_size)
		return false;
	out[0] = '\0';
	const char* open = name ? strrchr(name, '(') : NULL;
	if (!open)
		return false;
	const char* close = (flags & FOLDER_TAG_LAST_CLOSE) ? strrchr(open, ')') : strchr(open, ')');
	if (!close || close <= open + 1)
		return false;
	size_t len = (size_t)(close - open - 1);
	if (len >= out_size) {
		if (!(flags & FOLDER_TAG_TRUNCATE))
			return false;
		len = out_size - 1;
	}
	memcpy(out, open + 1, len);
	out[len] = '\0';
	return true;
}

// Advance past a leading "<1+ digits>) " sort prefix (matching utils.c
// trimSortingMeta). Returns `s` unchanged when no numeric prefix matches.
static inline const char* folderStripSortPrefix(const char* s) {
	if (!s)
		return s;
	const char* p = s;
	while (isdigit((unsigned char)*p))
		p++;
	if (p == s || *p != ')')
		return s;
	p++;
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

// Extract the console display name before the last "(TAG)", stripping leading
// numeric sort prefixes ("01) Game Boy (GB)" -> "Game Boy"):
// - strict_tag == true  (sync_console_display): requires trailing "(TAG)" with
//   non-empty parenthesis-free tag and a non-empty result fitting out_size.
// - strict_tag == false (Scraper_extractDisplayName): strips trailing " (...)"
//   when non-empty text precedes '(' (falling back to whole dirname otherwise),
//   strips sort prefix, and truncates to out_size.
static inline bool folderConsoleDisplay(const char* dirname, bool strict_tag, char* out, size_t out_size) {
	if (!dirname || !out || out_size == 0)
		return false;

	if (strict_tag) {
		size_t len = strlen(dirname);
		while (len && isspace((unsigned char)dirname[len - 1]))
			len--;
		if (!len || dirname[len - 1] != ')')
			return false;
		const char* open = NULL;
		for (const char* p = dirname; p < dirname + len - 1; p++)
			if (*p == '(')
				open = p;
		if (!open)
			return false;
		bool has_tag = false;
		for (const char* p = open + 1; p < dirname + len - 1; p++) {
			if (*p == ')')
				return false;
			if (!isspace((unsigned char)*p))
				has_tag = true;
		}
		if (!has_tag)
			return false;
		const char* start = dirname;
		const char* end = open;
		while (start < end && isspace((unsigned char)*start))
			start++;
		while (end > start && isspace((unsigned char)end[-1]))
			end--;
		const char* stripped = folderStripSortPrefix(start);
		if (stripped <= end)
			start = stripped;
		if (end <= start || (size_t)(end - start) >= out_size)
			return false;
		memcpy(out, start, (size_t)(end - start));
		out[end - start] = '\0';
		return true;
	}

	const char* open = strrchr(dirname, '(');
	if (open && open > dirname) {
		size_t len = (size_t)(open - dirname);
		while (len > 0 && dirname[len - 1] == ' ')
			len--;
		if (len > 0 && len < out_size) {
			memcpy(out, dirname, len);
			out[len] = '\0';
		} else {
			snprintf(out, out_size, "%s", dirname);
		}
	} else {
		snprintf(out, out_size, "%s", dirname);
	}
	const char* stripped = folderStripSortPrefix(out);
	if (stripped != out)
		memmove(out, stripped, strlen(stripped) + 1);
	return out[0] != '\0';
}

static inline bool folder_has_suffix_ci(const char* name, const char* suf) {
	size_t ln = strlen(name), ls = strlen(suf);
	return ln >= ls && strcasecmp(name + ln - ls, suf) == 0;
}

// Shared hidden-entry check (empty, dotfile, case-insensitive "map.txt" or
// ".disabled"). When `hide_patches` is true (game lists & scraper), also hides
// ROM patch sidecars (.ips, .ups, .bps, .xdelta); Device Sync passes false so
// companion patch files still sync alongside ROMs.
static inline bool folderEntryHidden(const char* name, bool hide_patches) {
	if (!name || !name[0] || name[0] == '.')
		return true;
	if (strcasecmp(name, "map.txt") == 0 || folder_has_suffix_ci(name, ".disabled"))
		return true;
	if (hide_patches &&
		(folder_has_suffix_ci(name, ".ips") || folder_has_suffix_ci(name, ".ups") ||
		 folder_has_suffix_ci(name, ".bps") || folder_has_suffix_ci(name, ".xdelta")))
		return true;
	return false;
}

#endif // FOLDER_TAG_H
