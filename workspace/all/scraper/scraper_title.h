#ifndef SCRAPER_TITLE_H
#define SCRAPER_TITLE_H

#include <stdbool.h>
#include <stddef.h>

// Pure title matching, URL path encoding, and HTML text cleanup shared by
// ScreenScraper, libretro-thumbnails, and SteamGridDB. Host-tested.

// RFC 3986 path-segment percent encoding: unreserved A-Za-z0-9-._~ kept,
// every other byte encoded as %XX (uppercase; space becomes %20).
void ScraperTitle_pathEncode(const char* src, char* dst, size_t dst_size);

// Percent-decode a URL path segment ('+' stays literal).
void ScraperTitle_percentDecode(const char* src, char* dst, size_t dst_size);

// Decode common HTML entities (&amp;, &lt;, &gt;, &quot;, &apos;, &#N;, &#xH;),
// normalize CRLF to LF, and trim leading/trailing whitespace.
void ScraperTitle_cleanHtml(const char* src, char* dst, size_t dst_size);

// Strip (...) and [...] groups and trim (falls back to trimmed input if empty).
void ScraperTitle_queryName(const char* name, char* out, size_t out_size);

// queryName minus trailing version tags ("v1.0", "Rev A", "Ver 2").
void ScraperTitle_searchTerm(const char* name, char* out, size_t out_size);

// Exact-compare normalization: lowercase, Latin accent/ligature fold,
// drop trademark/copyright marks, curly apostrophe -> ', ':' and ' - ' -> space,
// collapse whitespace.
void ScraperTitle_normalise(const char* src, char* out, size_t out_size);

// Loose match key: strip groups when strip_tags=true, move No-Intro trailing
// article (", The" / ", A" / ", An") to front, fold accents/case, drop
// apostrophes/punctuation, '&' -> 'and' (dropped as stopword), drop leading
// "the", drop trailing version/rev words, map Roman numerals II-IV/VI-IX to
// digits, trailing "i" -> "1", drop trailing "1" when >2 words.
void ScraperTitle_loose(const char* name, bool strip_tags, char* out, size_t out_size);

// Loose key of words before the first subtitle separator (": ", " - ", " — ", " – ")
// when there is non-blank text after it and the head has at least two words.
// Returns true and writes out when present; false (and out="") otherwise.
bool ScraperTitle_head(const char* name, bool strip_tags, char* out, size_t out_size);

// Decode one UTF-8 codepoint from *p (advances *p); returns 0 at end.
unsigned int ScraperTitle_utf8Next(const char** p);

// Append folded ASCII/UTF-8 lowercase for a codepoint (accent/ligature fold).
void ScraperTitle_foldCodepoint(unsigned int cp, char* out, size_t out_size, size_t* len);

#endif // SCRAPER_TITLE_H
