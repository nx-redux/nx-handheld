#include "scraper_libretro.h"
#include "scraper_systems.h"
#include "scraper_title.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char* FBNEO = "FBNeo - Arcade Games";
static const char* MAME = "MAME";

static int set1(const char* out[LIBRETRO_MAX_SYSTEMS], const char* a) {
	out[0] = a;
	return 1;
}

static int set2(const char* out[LIBRETRO_MAX_SYSTEMS], const char* a, const char* b) {
	out[0] = a;
	out[1] = b;
	return 2;
}

static int set3(const char* out[LIBRETRO_MAX_SYSTEMS], const char* a, const char* b, const char* c) {
	out[0] = a;
	out[1] = b;
	out[2] = c;
	return 3;
}

int Libretro_systems(const char* tag, const char* rom_path, const char* out[LIBRETRO_MAX_SYSTEMS]) {
	if (!tag || !tag[0] || !out)
		return 0;

	if (strcasecmp(tag, "PORTS") == 0 || strcasecmp(tag, "CUSTOM") == 0 || strcasecmp(tag, "EXTRAS") == 0)
		return 0;

	int base_id = ScraperSystems_getId(tag);
	int id = ScraperSystems_getIdForRom(tag, rom_path);
	if (id < 0)
		return 0;

	// DC zip/7z (refined to Arcade 75) -> NAOMI / Atomiswave
	if (id == 75 && base_id == 23)
		return set3(out, "Sega - Naomi", "Sega - Naomi 2", "Atomiswave");
	if (id == 135 && (strcasecmp(tag, "PRBOOM") == 0 || strcasecmp(tag, "DOOM") == 0))
		return set1(out, "DOOM");

	switch (id) {
	case 1:
		return set1(out, "Sega - Mega Drive - Genesis");
	case 2:
		return set1(out, "Sega - Master System - Mark III");
	case 3:
		return set1(out, "Nintendo - Nintendo Entertainment System");
	case 4:
		return set1(out, "Nintendo - Super Nintendo Entertainment System");
	case 6:
	case 7:
	case 8:
	case 75:
		return set2(out, FBNEO, MAME);
	case 9:
		return set1(out, "Nintendo - Game Boy");
	case 10:
		return set1(out, "Nintendo - Game Boy Color");
	case 11:
		return set1(out, "Nintendo - Virtual Boy");
	case 12:
		return set1(out, "Nintendo - Game Boy Advance");
	case 13:
		return set1(out, "Nintendo - GameCube");
	case 14:
		return set1(out, "Nintendo - Nintendo 64");
	case 15:
		return set1(out, "Nintendo - Nintendo DS");
	case 16:
		return set1(out, "Nintendo - Wii");
	case 17:
		return set1(out, "Nintendo - Nintendo 3DS");
	case 18:
		return set1(out, "Nintendo - Wii U");
	case 19:
		return set1(out, "Sega - 32X");
	case 20:
		return set1(out, "Sega - Mega-CD - Sega CD");
	case 21:
		return set1(out, "Sega - Game Gear");
	case 22:
		return set1(out, "Sega - Saturn");
	case 23:
		return set1(out, "Sega - Dreamcast");
	case 25:
		return set1(out, "SNK - Neo Geo Pocket");
	case 26:
		return set1(out, "Atari - 2600");
	case 27:
		return set1(out, "Atari - Jaguar");
	case 28:
		return set1(out, "Atari - Lynx");
	case 29:
		return set1(out, "The 3DO Company - 3DO");
	case 31:
		return set1(out, "NEC - PC Engine - TurboGrafx 16");
	case 40:
		return set1(out, "Atari - 5200");
	case 41:
		return set1(out, "Atari - 7800");
	case 42:
		return set1(out, "Atari - ST");
	case 43:
		return set1(out, "Atari - 8-bit");
	case 45:
		return set1(out, "Bandai - WonderSwan");
	case 46:
		return set1(out, "Bandai - WonderSwan Color");
	case 48:
		return set1(out, "Coleco - ColecoVision");
	case 52:
		return set1(out, "Handheld Electronic Game");
	case 57:
		return set1(out, "Sony - PlayStation");
	case 58:
		return set1(out, "Sony - PlayStation 2");
	case 61:
		return set1(out, "Sony - PlayStation Portable");
	case 64:
		return set1(out, "Commodore - Amiga");
	case 65:
		return set1(out, "Amstrad - CPC");
	case 66:
		return set1(out, "Commodore - 64");
	case 70:
		return set1(out, "SNK - Neo Geo CD");
	case 72:
		return set1(out, "NEC - PC-FX");
	case 73:
		return set1(out, "Commodore - VIC-20");
	case 76:
		return set1(out, "Sinclair - ZX Spectrum");
	case 79:
		return set1(out, "Sharp - X68000");
	case 80:
		return set1(out, "Fairchild - Channel F");
	case 82:
		return set1(out, "SNK - Neo Geo Pocket Color");
	case 99:
		return set1(out, "Commodore - Plus-4");
	case 102:
		return set1(out, "GCE - Vectrex");
	case 104:
		return set1(out, "Magnavox - Odyssey2");
	case 105:
		return set1(out, "NEC - PC Engine SuperGrafx");
	case 106:
		return set1(out, "Nintendo - Family Computer Disk System");
	case 109:
		return set1(out, "Sega - SG-1000");
	case 113:
		return set1(out, "Microsoft - MSX");
	case 114:
		return set1(out, "NEC - PC Engine CD - TurboGrafx-CD");
	case 115:
		return set1(out, "Mattel - Intellivision");
	case 116:
		return set1(out, "Microsoft - MSX2");
	case 123:
		return set1(out, "ScummVM");
	case 135:
		return set1(out, "DOS");
	case 142:
		return set2(out, "SNK - Neo Geo", FBNEO);
	case 207:
		return set1(out, "Watara - Supervision");
	case 211:
		return set1(out, "Nintendo - Pokemon Mini");
	case 222:
		return set1(out, "TIC-80");
	case 240:
		return set1(out, "Commodore - PET");
	case 263:
		return set1(out, "Arduboy Inc - Arduboy");
	default:
		return 0; // includes 90 (Mega Duck), 234 (PICO-8)
	}
}

void Libretro_cleanName(const char* name, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!name)
		return;
	size_t j = 0;
	for (size_t i = 0; name[i] && j + 1 < out_size; i++) {
		char c = name[i];
		if (c == '&' || c == '*' || c == '/' || c == ':' || c == '`' ||
			c == '<' || c == '>' || c == '?' || c == '\\' || c == '|' || c == '"')
			c = '_';
		out[j++] = c;
	}
	out[j] = '\0';
}

void Libretro_imageUrl(const char* system, const char* folder, const char* name,
					   char* out, size_t out_size) {
	char enc_sys[256], cleaned[256], enc_name[768];
	ScraperTitle_pathEncode(system, enc_sys, sizeof(enc_sys));
	Libretro_cleanName(name, cleaned, sizeof(cleaned));
	ScraperTitle_pathEncode(cleaned, enc_name, sizeof(enc_name));
	snprintf(out, out_size, "%s/%s/%s/%s.png", LIBRETRO_BASE_URL, enc_sys, folder, enc_name);
}

void Libretro_listingUrl(const char* system, const char* folder,
						 char* out, size_t out_size) {
	char enc_sys[256];
	ScraperTitle_pathEncode(system, enc_sys, sizeof(enc_sys));
	snprintf(out, out_size, "%s/%s/%s/?F=0", LIBRETRO_BASE_URL, enc_sys, folder);
}

static void stripSquareBrackets(const char* src, char* out, size_t out_size) {
	size_t j = 0;
	int depth = 0;
	for (const char* p = src; *p && j + 1 < out_size; p++) {
		if (*p == '[') {
			depth++;
			continue;
		}
		if (*p == ']' && depth > 0) {
			depth--;
			continue;
		}
		if (depth == 0)
			out[j++] = *p;
	}
	out[j] = '\0';
	size_t start = 0;
	while (start < j && isspace((unsigned char)out[start]))
		start++;
	while (j > start && isspace((unsigned char)out[j - 1]))
		j--;
	if (start > 0)
		memmove(out, out + start, j - start);
	out[j - start] = '\0';
}

static bool hasDiscTag(const char* s) {
	for (const char* p = s; *p; p++) {
		if (strncasecmp(p, "(disc ", 6) == 0 && isdigit((unsigned char)p[6])) {
			const char* q = p + 6;
			while (isdigit((unsigned char)*q))
				q++;
			if (*q == ')')
				return true;
		}
	}
	return false;
}

static void addCandidate(char out[LIBRETRO_MAX_CANDIDATES][256], int* count, const char* cand) {
	if (!cand || !cand[0] || *count >= LIBRETRO_MAX_CANDIDATES)
		return;
	for (int i = 0; i < *count; i++)
		if (strcmp(out[i], cand) == 0)
			return;
	snprintf(out[(*count)++], 256, "%s", cand);
}

int Libretro_candidates(const char* filename, const char* rom_path, bool folder_game,
						char out[LIBRETRO_MAX_CANDIDATES][256]) {
	int count = 0;
	char first[256] = "";
	if (folder_game && rom_path && rom_path[0]) {
		// rom_path is <parent>/<folder>/<folder>.cue -> extract <folder>
		char tmp[512];
		snprintf(tmp, sizeof(tmp), "%s", rom_path);
		char* slash = strrchr(tmp, '/');
		if (slash) {
			*slash = '\0';
			char* prev = strrchr(tmp, '/');
			snprintf(first, sizeof(first), "%.*s", (int)sizeof(first) - 1, prev ? prev + 1 : tmp);
		}
	}
	if (!first[0] && filename) {
		snprintf(first, sizeof(first), "%s", filename);
		char* dot = strrchr(first, '.');
		if (dot && dot != first)
			*dot = '\0';
	}
	if (!first[0])
		return 0;

	addCandidate(out, &count, first);

	char bare[256];
	stripSquareBrackets(first, bare, sizeof(bare));
	if (bare[0])
		addCandidate(out, &count, bare);

	bool is_m3u = false;
	if (filename) {
		size_t flen = strlen(filename);
		is_m3u = flen > 4 && strcasecmp(filename + flen - 4, ".m3u") == 0;
	}
	if ((folder_game || is_m3u) && bare[0] && !hasDiscTag(bare)) {
		char disc1[256];
		snprintf(disc1, sizeof(disc1), "%.*s (Disc 1)", (int)sizeof(disc1) - (int)sizeof(" (Disc 1)"), bare);
		addCandidate(out, &count, disc1);
	}
	return count;
}

static const char* romanDigit(const char* w) {
	if (strcmp(w, "ii") == 0)
		return "2";
	if (strcmp(w, "iii") == 0)
		return "3";
	if (strcmp(w, "iv") == 0)
		return "4";
	if (strcmp(w, "vi") == 0)
		return "6";
	if (strcmp(w, "vii") == 0)
		return "7";
	if (strcmp(w, "viii") == 0)
		return "8";
	if (strcmp(w, "ix") == 0)
		return "9";
	return NULL;
}

void Libretro_matchKey(const char* name, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!name)
		return;

	char bare[512];
	ScraperTitle_queryName(name, bare, sizeof(bare));

	// Move trailing ", The" / ", A" / ", An" to front
	char front[512];
	static const char* articles[] = {", The", ", An", ", A", NULL};
	bool moved = false;
	for (int i = 0; articles[i] && !moved; i++) {
		size_t alen = strlen(articles[i]);
		for (const char* p = bare; *p; p++) {
			if (strncasecmp(p, articles[i], alen) == 0 && p > bare) {
				const char* after = p + alen;
				if (*after == '\0' || strncmp(after, " - ", 3) == 0) {
					snprintf(front, sizeof(front), "%.*s %.*s%s", (int)(alen - 2), p + 2,
							 (int)(p - bare), bare, after);
					moved = true;
					break;
				}
			}
		}
	}
	if (!moved)
		snprintf(front, sizeof(front), "%s", bare);

	char cleaned[512];
	Libretro_cleanName(front, cleaned, sizeof(cleaned));

	// Fold accents/case, drop apostrophes, non-alnum -> space
	char folded[512];
	size_t flen = 0;
	folded[0] = '\0';
	const char* p = cleaned;
	while (*p) {
		unsigned int cp = ScraperTitle_utf8Next(&p);
		if (cp == '\'' || cp == 0x2019)
			continue;
		size_t before = flen;
		ScraperTitle_foldCodepoint(cp, folded, sizeof(folded), &flen);
		if (flen == before + 1 && (unsigned char)folded[before] < 0x80 &&
			!isalnum((unsigned char)folded[before])) {
			folded[before] = ' ';
		} else if (cp >= 0x2000 && cp <= 0x206F) {
			flen = before;
			if (flen + 1 < sizeof(folded)) {
				folded[flen++] = ' ';
				folded[flen] = '\0';
			}
		}
	}

	// Tokenize, map Roman numerals, join with single space
	size_t olen = 0;
	char* tok = folded;
	while (*tok) {
		while (*tok == ' ')
			tok++;
		if (!*tok)
			break;
		char* start = tok;
		while (*tok && *tok != ' ')
			tok++;
		if (*tok)
			*tok++ = '\0';
		const char* r = romanDigit(start);
		const char* w = r ? r : start;
		if (olen > 0 && olen + 1 < out_size)
			out[olen++] = ' ';
		while (*w && olen + 1 < out_size)
			out[olen++] = *w++;
		out[olen] = '\0';
	}
}

int Libretro_regionRank(const char* name) {
	static const char* regions[] = {"usa", "world", "europe", "japan"};
	int best = 4;
	if (!name)
		return best;

	for (const char* p = name; *p; p++) {
		if (*p != '(')
			continue;
		const char* end = strchr(p + 1, ')');
		if (!end)
			break;
		const char* cur = p + 1;
		while (cur < end) {
			while (cur < end && (*cur == ',' || isspace((unsigned char)*cur)))
				cur++;
			const char* wstart = cur;
			while (cur < end && *cur != ',')
				cur++;
			const char* wend = cur;
			while (wend > wstart && isspace((unsigned char)wend[-1]))
				wend--;
			size_t wlen = (size_t)(wend - wstart);
			for (int r = 0; r < 4; r++) {
				if (strlen(regions[r]) == wlen && strncasecmp(wstart, regions[r], wlen) == 0) {
					if (r < best)
						best = r;
				}
			}
		}
		p = end;
	}
	return best;
}

static bool hasUnwantedWord(const char* start, const char* end) {
	static const char* bad[] = {
		"beta",
		"proto",
		"prototype",
		"demo",
		"sample",
		"hack",
		"pirate",
		"unl",
		"unlicensed",
		NULL,
	};
	const char* p = start;
	while (p < end) {
		while (p < end && !isalnum((unsigned char)*p))
			p++;
		const char* ws = p;
		while (p < end && isalnum((unsigned char)*p))
			p++;
		size_t wlen = (size_t)(p - ws);
		if (wlen == 0)
			continue;
		for (int i = 0; bad[i]; i++) {
			if (strlen(bad[i]) == wlen && strncasecmp(ws, bad[i], wlen) == 0)
				return true;
		}
	}
	return false;
}

bool Libretro_isUnwanted(const char* name) {
	if (!name)
		return false;
	for (const char* p = name; *p; p++) {
		if (*p == '(') {
			const char* end = strchr(p + 1, ')');
			if (!end)
				break;
			if (hasUnwantedWord(p + 1, end))
				return true;
			p = end;
		} else if (*p == '[') {
			const char* end = strchr(p + 1, ']');
			if (!end)
				break;
			// [b] or [b1] bad dump
			size_t len = (size_t)(end - (p + 1));
			if (len >= 1 && (p[1] == 'b' || p[1] == 'B')) {
				bool all_digits = true;
				for (size_t k = 1; k < len; k++)
					if (!isdigit((unsigned char)p[1 + k]))
						all_digits = false;
				if (all_digits)
					return true;
			}
			if (hasUnwantedWord(p + 1, end))
				return true;
			p = end;
		}
	}
	return false;
}

bool Libretro_parseListing(const char* html, LibretroListing* out) {
	out->names = NULL;
	out->count = 0;
	if (!html)
		return false;

	int cap = 0;
	const char* p = html;
	while ((p = strstr(p, "href=\"")) != NULL || (p = NULL)) {
		// Case-insensitive search would also catch HREF=", check simple lowercase first
		p += 6;
		const char* end = strchr(p, '"');
		if (!end)
			break;
		size_t hlen = (size_t)(end - p);
		if (hlen > 4 && hlen < 1024) {
			char raw[1024], unescaped[1024], decoded[512];
			memcpy(raw, p, hlen);
			raw[hlen] = '\0';
			ScraperTitle_cleanHtml(raw, unescaped, sizeof(unescaped));
			size_t ulen = strlen(unescaped);
			if (unescaped[0] != '/' && unescaped[0] != '?' && strstr(unescaped, "://") == NULL &&
				ulen > 4 && strcasecmp(unescaped + ulen - 4, ".png") == 0) {
				unescaped[ulen - 4] = '\0';
				ScraperTitle_percentDecode(unescaped, decoded, sizeof(decoded));
				if (decoded[0]) {
					if (out->count == cap) {
						int ncap = cap ? cap * 2 : 256;
						char** grown = realloc(out->names, (size_t)ncap * sizeof(char*));
						if (!grown) {
							Libretro_freeListing(out);
							return false;
						}
						out->names = grown;
						cap = ncap;
					}
					char* dup = strdup(decoded);
					if (!dup) {
						Libretro_freeListing(out);
						return false;
					}
					out->names[out->count++] = dup;
				}
			}
		}
		p = end + 1;
	}
	return true;
}

void Libretro_freeListing(LibretroListing* list) {
	if (!list)
		return;
	for (int i = 0; i < list->count; i++)
		free(list->names[i]);
	free(list->names);
	list->names = NULL;
	list->count = 0;
}

bool Libretro_listingContains(const LibretroListing* list, const char* cleaned_name) {
	if (!list || !cleaned_name)
		return false;
	for (int i = 0; i < list->count; i++)
		if (strcmp(list->names[i], cleaned_name) == 0)
			return true;
	return false;
}

// Compare two candidate listed names: better one returns < 0.
static int compareListed(const char* a, const char* b) {
	bool ua = Libretro_isUnwanted(a), ub = Libretro_isUnwanted(b);
	if (ua != ub)
		return ua ? 1 : -1;
	int ra = Libretro_regionRank(a), rb = Libretro_regionRank(b);
	if (ra != rb)
		return ra - rb;
	size_t la = strlen(a), lb = strlen(b);
	if (la != lb)
		return (la < lb) ? -1 : 1;
	return strcmp(a, b);
}

const char* Libretro_bestListed(const char* name, const LibretroListing* list) {
	if (!name || !list || list->count == 0)
		return NULL;

	char want_key[256];
	Libretro_matchKey(name, want_key, sizeof(want_key));
	if (!want_key[0])
		return NULL;

	// Tier 1: exact matchKey
	const char* best = NULL;
	char cand_key[256];
	for (int i = 0; i < list->count; i++) {
		Libretro_matchKey(list->names[i], cand_key, sizeof(cand_key));
		if (strcmp(cand_key, want_key) == 0) {
			if (!best || compareListed(list->names[i], best) < 0)
				best = list->names[i];
		}
	}
	if (best)
		return best;

	// Tier 2: TitleMatch loose
	char want_loose[256];
	ScraperTitle_loose(name, true, want_loose, sizeof(want_loose));
	if (!want_loose[0])
		return NULL;

	for (int i = 0; i < list->count; i++) {
		ScraperTitle_loose(list->names[i], true, cand_key, sizeof(cand_key));
		if (strcmp(cand_key, want_loose) == 0) {
			if (!best || compareListed(list->names[i], best) < 0)
				best = list->names[i];
		}
	}
	if (best)
		return best;

	// Tier 3: TitleMatch head (only when all head hits share one loose title)
	char first_head_loose[256] = "";
	for (int i = 0; i < list->count; i++) {
		char h[256];
		if (!ScraperTitle_head(list->names[i], true, h, sizeof(h)))
			continue;
		if (strcmp(h, want_loose) != 0)
			continue;
		ScraperTitle_loose(list->names[i], true, cand_key, sizeof(cand_key));
		if (!first_head_loose[0])
			snprintf(first_head_loose, sizeof(first_head_loose), "%s", cand_key);
		else if (strcmp(first_head_loose, cand_key) != 0)
			return NULL; // multiple different games share this head -> ambiguous
		if (!best || compareListed(list->names[i], best) < 0)
			best = list->names[i];
	}
	return best;
}
