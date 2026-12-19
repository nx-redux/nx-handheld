#include "home_shelves_model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HOMESHELF_DAY_S 86400LL
#define HOMESHELF_MAGIC "homeshelves 1"

unsigned HomeShelves_rank(const char* path, int day) {
	unsigned h = 2166136261u; // FNV-1a
	for (const unsigned char* p = (const unsigned char*)(path ? path : ""); *p; p++) {
		h ^= *p;
		h *= 16777619u;
	}
	// the day only flips a few low bits: the finaliser spreads them, so the whole order changes from day to day
	h ^= (unsigned)day;
	h ^= h >> 16;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0xc2b2ae35u;
	h ^= h >> 16;
	return h;
}

static const char* str(const char* s) {
	return s ? s : "";
}

// Played games: the most played first, then by name and path, so equal totals keep one order.
static int comparePlayed(const void* a, const void* b) {
	const HomeShelfRow* x = *(const HomeShelfRow* const*)a;
	const HomeShelfRow* y = *(const HomeShelfRow* const*)b;
	if (x->seconds != y->seconds)
		return x->seconds > y->seconds ? -1 : 1;
	int c = strcasecmp(str(x->name), str(y->name));
	return c ? c : strcmp(str(x->path), str(y->path));
}

typedef struct {
	unsigned rank;
	const HomeShelfRow* row;
} Ranked;

static int compareRanked(const void* a, const void* b) {
	const Ranked* x = a;
	const Ranked* y = b;
	if (x->rank != y->rank)
		return x->rank < y->rank ? -1 : 1;
	return strcmp(str(x->row->path), str(y->row->path));
}

static void setGame(HomeShelfGame* g, const HomeShelfRow* r) {
	snprintf(g->path, sizeof(g->path), "%s", str(r->path));
	snprintf(g->name, sizeof(g->name), "%s", str(r->name));
	g->seconds = r->seconds;
	g->last = r->last;
}

void HomeShelves_candidates(const HomeShelfRow* rows, int n, long long now, int day, HomeShelfCands* out) {
	out->games = n > 0 ? n : 0;
	out->nmost = out->npick = out->nfresh = 0;
	if (n <= 0)
		return;
	const HomeShelfRow** played = malloc(n * sizeof(*played));
	const HomeShelfRow** old = malloc(n * sizeof(*old));
	Ranked* fresh = malloc(n * sizeof(*fresh));
	if (!played || !old || !fresh) {
		free(played);
		free(old);
		free(fresh);
		return;
	}
	int nplayed = 0, nold = 0, nfresh = 0;
	for (int i = 0; i < n; i++) {
		const HomeShelfRow* r = &rows[i];
		if (r->seconds > 0) {
			played[nplayed++] = r;
			if (now - r->last > HOMESHELF_PICK_UP_DAYS * HOMESHELF_DAY_S)
				old[nold++] = r;
		} else
			fresh[nfresh++] = (Ranked){HomeShelves_rank(r->path, day), r};
	}
	qsort(played, nplayed, sizeof(*played), comparePlayed);
	qsort(old, nold, sizeof(*old), comparePlayed);
	qsort(fresh, nfresh, sizeof(*fresh), compareRanked);

	for (int i = 0; i < nplayed && out->nmost < HOMESHELF_CAND_MOST; i++)
		setGame(&out->most[out->nmost++], played[i]);
	for (int i = 0; i < nold && out->npick < HOMESHELF_CAND_PICK_UP; i++)
		setGame(&out->pick[out->npick++], old[i]);
	for (int i = 0; i < nfresh && out->nfresh < HOMESHELF_CAND_FRESH; i++)
		setGame(&out->fresh[out->nfresh++], fresh[i].row);
	free(played);
	free(old);
	free(fresh);
}

const HomeShelfGame* HomeShelves_game(const HomeShelfCands* c, HomeShelfItem it) {
	switch (it.shelf) {
	case HOME_SHELF_MOST_PLAYED:
		return it.cand >= 0 && it.cand < c->nmost ? &c->most[it.cand] : NULL;
	case HOME_SHELF_NOT_STARTED:
		return it.cand >= 0 && it.cand < c->nfresh ? &c->fresh[it.cand] : NULL;
	case HOME_SHELF_PICK_UP:
		return it.cand >= 0 && it.cand < c->npick ? &c->pick[it.cand] : NULL;
	}
	return NULL;
}

static bool listed(const char* path, const char* const* list, int n) {
	for (int i = 0; i < n; i++) {
		if (list[i] && strcmp(list[i], path) == 0)
			return true;
	}
	return false;
}

int HomeShelves_pick(const HomeShelfCands* c, const char* const* exclude, int nexclude, const char* const* recent,
					 int nrecent, const bool shown[HOME_SHELF_COUNT], HomeShelfItem* out) {
	int n = 0;
	for (int shelf = 0; shelf < HOME_SHELF_COUNT; shelf++) {
		if (!shown[shelf])
			continue; // a hidden shelf takes nothing, so a later one can show its games
		int taken = 0;
		for (int k = 0; taken < HOMESHELF_MAX; k++) {
			const HomeShelfGame* g = HomeShelves_game(c, (HomeShelfItem){shelf, k});
			if (!g)
				break;
			if (listed(g->path, exclude, nexclude))
				continue;
			if (shelf == HOME_SHELF_NOT_STARTED && listed(g->path, recent, nrecent))
				continue;
			bool earlier = false;
			for (int i = 0; i < n && !earlier; i++)
				earlier = strcmp(HomeShelves_game(c, out[i])->path, g->path) == 0;
			if (earlier)
				continue;
			out[n++] = (HomeShelfItem){shelf, k};
			taken++;
		}
	}
	return n;
}

bool HomeShelves_keyEqual(const HomeShelvesKey* a, const HomeShelvesKey* b) {
	return a->day == b->day && a->db_a == b->db_a && a->db_b == b->db_b && a->index_a == b->index_a &&
		   a->index_b == b->index_b;
}

// A path or name on one field of its line: no tab, no line break.
static void flatten(const char* s, char* out, size_t size) {
	snprintf(out, size, "%s", s);
	for (char* p = out; *p; p++) {
		if (*p == '\t' || *p == '\n' || *p == '\r')
			*p = ' ';
	}
}

size_t HomeShelves_format(const HomeShelvesKey* key, const HomeShelfCands* c, char* buf, size_t size) {
	if (size == 0)
		return 0;
	size_t len = 0;
	int w;
#define APPEND(...)                                       \
	do {                                                  \
		w = snprintf(buf + len, size - len, __VA_ARGS__); \
		if (w < 0 || (size_t)w >= size - len)             \
			return 0;                                     \
		len += (size_t)w;                                 \
	} while (0)
	APPEND("%s\nkey %d %lld %lld %lld %lld\ngames %d %d %d %d\n", HOMESHELF_MAGIC, key->day, key->db_a, key->db_b,
		   key->index_a, key->index_b, c->games, c->nmost, c->npick, c->nfresh);
	char path[HOMESHELF_PATH], name[HOMESHELF_NAME];
	for (int i = 0; i < c->nmost; i++) {
		flatten(c->most[i].path, path, sizeof(path));
		flatten(c->most[i].name, name, sizeof(name));
		APPEND("m %d %lld %s\t%s\n", c->most[i].seconds, c->most[i].last, path, name);
	}
	for (int i = 0; i < c->npick; i++) {
		flatten(c->pick[i].path, path, sizeof(path));
		flatten(c->pick[i].name, name, sizeof(name));
		APPEND("p %d %lld %s\t%s\n", c->pick[i].seconds, c->pick[i].last, path, name);
	}
	for (int i = 0; i < c->nfresh; i++) {
		flatten(c->fresh[i].path, path, sizeof(path));
		flatten(c->fresh[i].name, name, sizeof(name));
		APPEND("f %s\t%s\n", path, name);
	}
	APPEND("end\n");
#undef APPEND
	return len;
}

// The next line of *text into line (without its newline); false at the end or when it doesn't fit.
static bool nextLine(const char** text, char* line, size_t size) {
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

// "<path>\t<name>" into g; false without the tab or when either is too long.
static bool parsePathName(const char* s, HomeShelfGame* g) {
	const char* tab = strchr(s, '\t');
	if (!tab || (size_t)(tab - s) >= sizeof(g->path) || strlen(tab + 1) >= sizeof(g->name))
		return false;
	memcpy(g->path, s, tab - s);
	g->path[tab - s] = '\0';
	snprintf(g->name, sizeof(g->name), "%s", tab + 1);
	return true;
}

// One "<tag> <seconds> <last> <path>\t<name>" line.
static bool parsePlayed(const char* line, char tag, HomeShelfGame* g) {
	int at = 0;
	char t = 0;
	if (sscanf(line, "%c %d %lld %n", &t, &g->seconds, &g->last, &at) != 3 || t != tag || at == 0)
		return false;
	return parsePathName(line + at, g);
}

bool HomeShelves_parse(const char* text, HomeShelvesKey* key, HomeShelfCands* out) {
	if (!text)
		return false;
	char line[HOMESHELF_PATH + HOMESHELF_NAME + 64];
	if (!nextLine(&text, line, sizeof(line)) || strcmp(line, HOMESHELF_MAGIC) != 0)
		return false;
	HomeShelvesKey k;
	int end = 0;
	if (!nextLine(&text, line, sizeof(line)) ||
		sscanf(line, "key %d %lld %lld %lld %lld%n", &k.day, &k.db_a, &k.db_b, &k.index_a, &k.index_b, &end) != 5 ||
		line[end] != '\0')
		return false;

	HomeShelfCands* c = calloc(1, sizeof(*c));
	if (!c)
		return false;
	bool ok = nextLine(&text, line, sizeof(line)) &&
			  sscanf(line, "games %d %d %d %d%n", &c->games, &c->nmost, &c->npick, &c->nfresh, &end) == 4 &&
			  line[end] == '\0' && c->games >= 0 && c->nmost >= 0 && c->nmost <= HOMESHELF_CAND_MOST &&
			  c->npick >= 0 && c->npick <= HOMESHELF_CAND_PICK_UP && c->nfresh >= 0 &&
			  c->nfresh <= HOMESHELF_CAND_FRESH;
	for (int i = 0; ok && i < c->nmost; i++)
		ok = nextLine(&text, line, sizeof(line)) && parsePlayed(line, 'm', &c->most[i]);
	for (int i = 0; ok && i < c->npick; i++)
		ok = nextLine(&text, line, sizeof(line)) && parsePlayed(line, 'p', &c->pick[i]);
	for (int i = 0; ok && i < c->nfresh; i++)
		ok = nextLine(&text, line, sizeof(line)) && strncmp(line, "f ", 2) == 0 &&
			 parsePathName(line + 2, &c->fresh[i]);
	ok = ok && nextLine(&text, line, sizeof(line)) && strcmp(line, "end") == 0;
	if (ok) {
		*key = k;
		*out = *c;
	}
	free(c);
	return ok;
}
