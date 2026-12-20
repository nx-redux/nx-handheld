#include "ma_cheat_match.h"
#include "../common/str_trim.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdlib.h>

#define CM_MAX_TOKENS 8
#define CM_TOK_LEN 48
#define CM_STEM_LEN 256

// Recognised cheat-source tags (lowercased). A parenthesised token matching
// one of these is the file's cheat SOURCE; every other token is a
// region/version QUALIFIER used for matching.
static const char* const CM_SOURCES[] = {
	"code breaker", "codebreaker", "gameshark", "game shark",
	"action replay", "pro action replay", "game genie", "gamegenie",
	"rumbles", "xploder", "game buster", "gamebuster", "raw", "wip",
	NULL};

static int cm_is_source(const char* lc) {
	for (int i = 0; CM_SOURCES[i]; i++)
		if (strcmp(lc, CM_SOURCES[i]) == 0)
			return 1;
	return 0;
}

static void cm_lower(char* s) {
	for (; *s; s++)
		*s = (char)tolower((unsigned char)*s);
}

// A parsed filename: stem plus classified tokens.
typedef struct {
	char stem[CM_STEM_LEN];				   // text before first " (", trimmed
	char quals[CM_MAX_TOKENS][CM_TOK_LEN]; // lowercased region/version tokens
	int nquals;
	char source[CM_TOK_LEN]; // original-case source label or ""
} CmParsed;

// Strip a trailing ".cht" (case-insensitive) if present.
static void cm_strip_cht(char* s) {
	size_t n = strlen(s);
	if (n >= 4 && strcasecmp(s + n - 4, ".cht") == 0)
		s[n - 4] = '\0';
}

// Add one comma-split token (already isolated) to the parse, classifying it.
static void cm_add_token(CmParsed* p, const char* raw) {
	char tok[CM_TOK_LEN];
	snprintf(tok, sizeof(tok), "%s", raw);
	strTrimSpaceInPlace(tok);
	if (tok[0] == '\0')
		return;
	char lc[CM_TOK_LEN];
	snprintf(lc, sizeof(lc), "%s", tok);
	cm_lower(lc);
	if (cm_is_source(lc)) {
		if (p->source[0] == '\0')
			snprintf(p->source, sizeof(p->source), "%s", tok); // keep case
		return;
	}
	if (p->nquals < CM_MAX_TOKENS)
		snprintf(p->quals[p->nquals++], CM_TOK_LEN, "%s", lc);
}

// Short region codes in "[..]" groups (the libretro PSP set: "Name [US] [ULUS-10041]")
// mapped to the No-Intro words ROM names use ("Name (USA)"), so they compare.
static const char* const CM_REGION_CODES[][2] = {
	{"us", "usa"}, {"usa", "usa"}, {"eu", "europe"}, {"jp", "japan"}, {"kr", "korea"}, {"as", "asia"}, {"cn", "china"}, {"hk", "hong kong"}, {"de", "germany"}, {"fr", "france"}, {"it", "italy"}, {"es", "spain"}, {"spa", "spain"}, {"nl", "netherlands"}, {"ru", "russia"}, {"pl", "poland"}, {"pt", "portugal"}, {"no", "norway"}, {NULL, NULL}};

static const char* cm_region_word(const char* lc) {
	for (int i = 0; CM_REGION_CODES[i][0]; i++)
		if (strcmp(lc, CM_REGION_CODES[i][0]) == 0)
			return CM_REGION_CODES[i][1];
	return NULL;
}

// Add the contents of one "[..]" group: a region code ("US", or "US-EU" for
// several) becomes its No-Intro word; anything else (a serial like
// "ULUS-10041", "HB") is kept as a plain qualifier.
static void cm_add_bracket(CmParsed* p, const char* raw) {
	char lc[CM_TOK_LEN];
	snprintf(lc, sizeof(lc), "%s", raw);
	strTrimSpaceInPlace(lc);
	cm_lower(lc);
	if (lc[0] == '\0')
		return;

	const char* parts[CM_MAX_TOKENS];
	int nparts = 0;
	char split[CM_TOK_LEN];
	snprintf(split, sizeof(split), "%s", lc);
	for (char* s = strtok(split, "-"); s && nparts < CM_MAX_TOKENS; s = strtok(NULL, "-"))
		parts[nparts++] = s;
	for (int i = 0; i < nparts; i++)
		if (!cm_region_word(parts[i])) {
			cm_add_token(p, lc);
			return;
		}
	for (int i = 0; i < nparts; i++)
		cm_add_token(p, cm_region_word(parts[i]));
}

static void cm_parse(const char* basename, CmParsed* p) {
	memset(p, 0, sizeof(*p));
	char work[CM_STEM_LEN * 2];
	snprintf(work, sizeof(work), "%s", basename);
	cm_strip_cht(work);

	// stem = up to the first " (" or " [" ; if neither, the whole string
	char* paren = strstr(work, " (");
	char* bracket = strstr(work, " [");
	if (bracket && (!paren || bracket < paren))
		paren = bracket;
	if (paren) {
		size_t len = (size_t)(paren - work);
		if (len >= sizeof(p->stem))
			len = sizeof(p->stem) - 1;
		memcpy(p->stem, work, len);
		p->stem[len] = '\0';
	} else {
		snprintf(p->stem, sizeof(p->stem), "%.*s", (int)sizeof(p->stem) - 1, work); // cut like the branch above
	}
	strTrimSpaceInPlace(p->stem);

	// walk each "( ... )" group; split its contents on ", "
	const char* s = work;
	while ((s = strchr(s, '(')) != NULL) {
		const char* end = strchr(s, ')');
		if (!end)
			break;
		char group[CM_STEM_LEN];
		size_t glen = (size_t)(end - s - 1);
		if (glen >= sizeof(group))
			glen = sizeof(group) - 1;
		memcpy(group, s + 1, glen);
		group[glen] = '\0';
		// split on ", "
		char* save = group;
		char* comma;
		while ((comma = strstr(save, ", ")) != NULL) {
			*comma = '\0';
			cm_add_token(p, save);
			save = comma + 2;
		}
		cm_add_token(p, save);
		s = end + 1;
	}

	// then each "[ ... ]" group
	s = work;
	while ((s = strchr(s, '[')) != NULL) {
		const char* end = strchr(s, ']');
		if (!end)
			break;
		char group[CM_TOK_LEN];
		size_t glen = (size_t)(end - s - 1);
		if (glen >= sizeof(group))
			glen = sizeof(group) - 1;
		memcpy(group, s + 1, glen);
		group[glen] = '\0';
		cm_add_bracket(p, group);
		s = end + 1;
	}
}

// Count qualifier tokens of `a` that also appear in `b`.
static int cm_qual_overlap(const CmParsed* a, const CmParsed* b) {
	int c = 0;
	for (int i = 0; i < a->nquals; i++)
		for (int j = 0; j < b->nquals; j++)
			if (strcmp(a->quals[i], b->quals[j]) == 0) {
				c++;
				break;
			}
	return c;
}

// 1 when a qualifier is a retail disc serial ("ulus-10041"), so a tie prefers
// it over a homebrew ID ("hb4b12d3bc") of the same region.
static int cm_has_serial(const CmParsed* p) {
	for (int i = 0; i < p->nquals; i++) {
		const char* q = p->quals[i];
		int ok = strlen(q) == 10 && q[4] == '-';
		for (int j = 0; ok && j < 10; j++)
			if (j < 4)
				ok = islower((unsigned char)q[j]) != 0;
			else if (j > 4)
				ok = isdigit((unsigned char)q[j]) != 0;
		if (ok)
			return 1;
	}
	return 0;
}

// Stable sorted join of qualifier tokens, for a group key.
static void cm_group_key(const CmParsed* p, char* out, size_t out_len) {
	int order[CM_MAX_TOKENS];
	for (int i = 0; i < p->nquals; i++)
		order[i] = i;
	for (int i = 0; i < p->nquals; i++)
		for (int j = i + 1; j < p->nquals; j++)
			if (strcmp(p->quals[order[i]], p->quals[order[j]]) > 0) {
				int t = order[i];
				order[i] = order[j];
				order[j] = t;
			}
	size_t used = (size_t)snprintf(out, out_len, "%s|", p->stem);
	for (int i = 0; i < p->nquals && used < out_len; i++)
		used += (size_t)snprintf(out + used, out_len - used, "%s,", p->quals[order[i]]);
}

// The stem folded to lowercase letters and digits ("Marvel Vs. Capcom 2" ->
// "marvelvscapcom2"), so spellings that differ only in spaces and punctuation compare equal.
static void cm_loose(const char* stem, char* out, size_t out_len) {
	size_t n = 0;
	for (; *stem && n + 1 < out_len; stem++)
		if (isalnum((unsigned char)*stem))
			out[n++] = (char)tolower((unsigned char)*stem);
	out[n] = '\0';
}

void CheatMatch_looseStem(const char* name, char* out, size_t out_len) {
	CmParsed p;
	cm_parse(name, &p);
	cm_loose(p.stem, out, out_len);
}

// 0 for a USA file, 1 World, 2 Europe, 3 anything else: the tie-break when the
// ROM's own name gives no region to go by.
static int cm_region_pref(const CmParsed* p) {
	static const char* const pref[] = {"usa", "world", "europe"};
	int best = 3;
	for (int i = 0; i < p->nquals; i++)
		for (int k = 0; k < best; k++)
			if (strcmp(p->quals[i], pref[k]) == 0)
				best = k;
	return best;
}

void CheatMatch_sourceLabel(const char* basename, char* out, size_t out_len) {
	CmParsed p;
	cm_parse(basename, &p);
	snprintf(out, out_len, "%s", p.source);
}

int CheatMatch_select(const char* rom_display, const char* rom_fullname,
					  const char* const* candidate_basenames, int n,
					  int* out_indices, int out_cap) {
	if (n <= 0 || out_cap <= 0)
		return 0;

	CmParsed rom;
	cm_parse(rom_fullname, &rom);
	// rom_display is already region-stripped by the caller; trust it as the
	// authoritative stem for the exact-match gate.
	char rom_stem[CM_STEM_LEN];
	snprintf(rom_stem, sizeof(rom_stem), "%s", rom_display);
	strTrimSpaceInPlace(rom_stem);

	// Parse candidates; qualify those whose stem == rom_display (case-insensitive).
	CmParsed* cp = calloc((size_t)n, sizeof(CmParsed));
	if (!cp)
		return 0;
	int* qualified = calloc((size_t)n, sizeof(int));
	if (!qualified) {
		free(cp);
		return 0;
	}

	int any = 0;
	for (int i = 0; i < n; i++) {
		cm_parse(candidate_basenames[i], &cp[i]);
		qualified[i] = (strcasecmp(cp[i].stem, rom_stem) == 0);
		if (qualified[i])
			any = 1;
	}
	// No exact stem: compare letters and digits only, so "Soulcalibur" finds
	// "Soul Calibur" and "Marvel vs Capcom 2" finds "Marvel Vs. Capcom 2".
	if (!any) {
		char rom_loose[CM_STEM_LEN];
		cm_loose(rom_stem, rom_loose, sizeof(rom_loose));
		for (int i = 0; i < n && rom_loose[0]; i++) {
			char loose[CM_STEM_LEN];
			cm_loose(cp[i].stem, loose, sizeof(loose));
			qualified[i] = (strcmp(loose, rom_loose) == 0);
			if (qualified[i])
				any = 1;
		}
	}
	if (!any) {
		free(cp);
		free(qualified);
		return 0;
	}

	// Choose the winning group: max region overlap; then a group with a file
	// that has no source tag (a lone "(Rumbles)" pack has no region tokens, so
	// it used to win the next step over the full "(USA)" set); then min extra
	// qualifier tokens (those the candidate has but the ROM lacks); then a
	// retail disc serial; then USA, World, Europe; then the lexically smallest
	// group key for determinism.
	char best_key[CM_STEM_LEN + CM_MAX_TOKENS * (CM_TOK_LEN + 1)] = {0};
	int best_overlap = -1, best_plain = 0, best_extra = 0, best_serial = 0, best_pref = 0, have_best = 0;

	for (int i = 0; i < n; i++) {
		if (!qualified[i])
			continue;
		int overlap = cm_qual_overlap(&rom, &cp[i]);
		int extra = cp[i].nquals - overlap; // qualifier tokens not in the ROM
		int serial = cm_has_serial(&cp[i]);
		int pref = cm_region_pref(&cp[i]);
		char key[sizeof(best_key)];
		cm_group_key(&cp[i], key, sizeof(key));
		int plain = 0;
		for (int j = 0; j < n && !plain; j++) {
			if (!qualified[j] || cp[j].source[0] != '\0')
				continue;
			char other[sizeof(best_key)];
			cm_group_key(&cp[j], other, sizeof(other));
			plain = (strcmp(other, key) == 0);
		}

		int better = 0;
		if (!have_best)
			better = 1;
		else if (overlap != best_overlap)
			better = (overlap > best_overlap);
		else if (plain != best_plain)
			better = plain;
		else if (extra != best_extra)
			better = (extra < best_extra);
		else if (serial != best_serial)
			better = serial;
		else if (pref != best_pref)
			better = (pref < best_pref);
		else
			better = (strcmp(key, best_key) < 0);

		if (better) {
			have_best = 1;
			best_overlap = overlap;
			best_plain = plain;
			best_extra = extra;
			best_serial = serial;
			best_pref = pref;
			snprintf(best_key, sizeof(best_key), "%s", key);
		}
	}

	// Collect all members of the winning group, ordered by source label for
	// determinism (empty source sorts first).
	int count = 0;
	for (int pass_empty = 1; pass_empty >= 0; pass_empty--) {
		for (int i = 0; i < n && count < out_cap; i++) {
			if (!qualified[i])
				continue;
			char key[sizeof(best_key)];
			cm_group_key(&cp[i], key, sizeof(key));
			if (strcmp(key, best_key) != 0)
				continue;
			int is_empty = (cp[i].source[0] == '\0');
			if (is_empty != pass_empty)
				continue;
			out_indices[count++] = i;
		}
	}

	free(cp);
	free(qualified);
	return count;
}

void CheatMatch_consoleFolders(const char* tag, const char* rom_path, const char** first,
							   const char** second) {
	static const char* const same_console[][2] = {
		{"MGBA", "GBA"}, {"SUPA", "SFC"}, {"PSX", "PS"}, {"DCX", "DC"}, {NULL, NULL}};
	*first = tag;
	*second = NULL;
	for (int i = 0; same_console[i][0]; i++)
		if (strcmp(tag, same_console[i][0]) == 0)
			*first = same_console[i][1];

	if (strcmp(tag, "GB") == 0)
		*second = "GBC";
	else if (strcmp(tag, "GBC") == 0)
		*second = "GB";
	else if (strcmp(tag, "GPGX") == 0) {
		static const char* const by_ext[][2] = {
			{"gg", "GG"}, {"sms", "SMS"}, {"sg", "SG1000"}, {"sc", "SG1000"}, {"cue", "SEGACD"}, {"chd", "SEGACD"}, {"iso", "SEGACD"}, {"m3u", "SEGACD"}, {NULL, NULL}};
		*first = "MD";
		const char* dot = rom_path ? strrchr(rom_path, '.') : NULL;
		const char* slash = rom_path ? strrchr(rom_path, '/') : NULL;
		if (dot && (!slash || dot > slash))
			for (int i = 0; by_ext[i][0]; i++)
				if (strcasecmp(dot + 1, by_ext[i][0]) == 0)
					*first = by_ext[i][1];
	}
}
