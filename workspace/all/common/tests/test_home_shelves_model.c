// Home's shelves (nextui/home_shelves_model.h): the candidates from the library's play, the pick that keeps a game to
// one place on Home, the never-played games' daily order, and the cache text.
#include "../../nextui/home_shelves_model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NOW 1800000000LL
#define DAY 20270115
#define D 86400LL

// path "/R/<n>.gb", name <n>
static HomeShelfRow ROWS[] = {
	{"/R/A.gb", "A", 3600, NOW - 1 * D},
	{"/R/B.gb", "B", 7200, NOW - 20 * D},
	{"/R/C.gb", "C", 100, NOW - 15 * D},
	{"/R/D.gb", "D", 0, 0},
	{"/R/E.gb", "E", 0, 0},
	{"/R/F.gb", "F", 7200, NOW - 2 * D},
	{"/R/G.gb", "G", 10, NOW - 14 * D}, // exactly 14 days: not more than 14
};
#define NROWS ((int)(sizeof(ROWS) / sizeof(ROWS[0])))

static HomeShelfCands* candidates(void) {
	HomeShelfCands* c = calloc(1, sizeof(*c));
	assert(c);
	HomeShelves_candidates(ROWS, NROWS, NOW, DAY, c);
	return c;
}

static void names_are(const HomeShelfGame* games, int n, const char* want) {
	char got[64] = "";
	for (int i = 0; i < n; i++)
		strcat(got, games[i].name);
	if (strcmp(got, want) != 0) {
		printf("got %s, want %s\n", got, want);
		assert(0);
	}
}

// The picked games as "<shelf><name>…", shelf M / N / P.
static void picked_are(const HomeShelfCands* c, const HomeShelfItem* items, int n, const char* want) {
	char got[64] = "";
	for (int i = 0; i < n; i++) {
		char s[8];
		snprintf(s, sizeof(s), "%c%.*s", "MNP"[items[i].shelf], (int)sizeof(s) - 2,
				 HomeShelves_game(c, items[i])->name);
		strcat(got, s);
	}
	if (strcmp(got, want) != 0) {
		printf("got %s, want %s\n", got, want);
		assert(0);
	}
}

// D, E in their rank order for DAY.
static const char* freshOrder(void) {
	return HomeShelves_rank("/R/D.gb", DAY) <= HomeShelves_rank("/R/E.gb", DAY) ? "DE" : "ED";
}

static void with_fresh(char* out, size_t size, const char* before, const char* shelf_tag, const char* after) {
	const char* f = freshOrder();
	snprintf(out, size, "%s%s%c%s%c%s", before, shelf_tag, f[0], shelf_tag, f[1], after);
}

static void candidates_lists(void) {
	HomeShelfCands* c = candidates();
	assert(c->games == 7);
	assert(c->nmost == 5);
	names_are(c->most, c->nmost, "BFACG"); // B before F: same seconds, by name
	assert(c->most[0].seconds == 7200 && c->most[0].last == NOW - 20 * D);
	assert(strcmp(c->most[0].path, "/R/B.gb") == 0);
	assert(c->npick == 2);
	names_are(c->pick, c->npick, "BC"); // G exactly 14 days; A, F recent
	assert(c->nfresh == 2);
	names_are(c->fresh, c->nfresh, freshOrder());
	free(c);
}

static const bool ALL[HOME_SHELF_COUNT] = {true, true, true};

static void pick_all(void) {
	HomeShelfCands* c = candidates();
	HomeShelfItem items[HOMESHELF_ITEMS];
	int n = HomeShelves_pick(c, NULL, 0, NULL, 0, ALL, items);
	char want[64];
	with_fresh(want, sizeof(want), "MBMFMAMC", "N", ""); // Pick up again: B, C taken
	assert(n == 6);
	picked_are(c, items, n, want);
	free(c);
}

static void pick_exclude(void) {
	HomeShelfCands* c = candidates();
	HomeShelfItem items[HOMESHELF_ITEMS];
	const char* exclude[] = {"/R/B.gb"};
	int n = HomeShelves_pick(c, exclude, 1, NULL, 0, ALL, items);
	char want[64];
	with_fresh(want, sizeof(want), "MFMAMCMG", "N", ""); // Pick up again: B excluded, C taken
	assert(n == 6);
	picked_are(c, items, n, want);
	free(c);
}

static void pick_hidden(void) {
	HomeShelfCands* c = candidates();
	HomeShelfItem items[HOMESHELF_ITEMS];
	bool shown[HOME_SHELF_COUNT] = {false, true, true};
	int n = HomeShelves_pick(c, NULL, 0, NULL, 0, shown, items);
	char want[64];
	with_fresh(want, sizeof(want), "", "N", "PBPC"); // Most played hidden: its games go to Pick up again
	assert(n == 4);
	picked_are(c, items, n, want);
	bool none[HOME_SHELF_COUNT] = {false, false, false};
	assert(HomeShelves_pick(c, NULL, 0, NULL, 0, none, items) == 0);
	free(c);
}

static void pick_recent(void) {
	HomeShelfCands* c = candidates();
	HomeShelfItem items[HOMESHELF_ITEMS];
	const char* recent[] = {"/R/D.gb"};
	int n = HomeShelves_pick(c, NULL, 0, recent, 1, ALL, items);
	assert(n == 5);
	picked_are(c, items, n, "MBMFMAMCNE");
	free(c);
}

static void pick_caps(void) {
	HomeShelfRow rows[10];
	char paths[10][16], names[10][4];
	for (int i = 0; i < 10; i++) {
		snprintf(paths[i], sizeof(paths[i]), "/R/%c.gb", 'a' + i);
		snprintf(names[i], sizeof(names[i]), "%c", 'a' + i);
		rows[i] = (HomeShelfRow){paths[i], names[i], 1000 * (i + 1), NOW - 30 * D}; // j the most played
	}
	HomeShelfCands* c = calloc(1, sizeof(*c));
	HomeShelves_candidates(rows, 10, NOW, DAY, c);
	assert(c->nmost == 10 && c->npick == 10 && c->nfresh == 0);
	HomeShelfItem items[HOMESHELF_ITEMS];
	int n = HomeShelves_pick(c, NULL, 0, NULL, 0, ALL, items);
	assert(n == 8);
	picked_are(c, items, n, "MjMiMhMgPfPePdPc");
	free(c);
}

static void candidate_caps(void) {
	enum { N = 120 };
	HomeShelfRow* rows = calloc(N, sizeof(*rows));
	char (*paths)[16] = calloc(N, 16);
	for (int i = 0; i < N; i++) {
		snprintf(paths[i], 16, "/R/%03d.gb", i);
		rows[i] = (HomeShelfRow){paths[i], paths[i] + 3, i % 2 ? 100 + i : 0, i % 2 ? NOW - 30 * D : 0};
	}
	HomeShelfCands* c = calloc(1, sizeof(*c));
	HomeShelves_candidates(rows, N, NOW, DAY, c);
	assert(c->games == N);
	assert(c->nmost == HOMESHELF_CAND_MOST && c->npick == HOMESHELF_CAND_PICK_UP && c->nfresh == HOMESHELF_CAND_FRESH);
	assert(c->most[0].seconds == 100 + 119);
	for (int i = 1; i < c->nfresh; i++)
		assert(HomeShelves_rank(c->fresh[i - 1].path, DAY) <= HomeShelves_rank(c->fresh[i].path, DAY));
	free(c);
	free(paths);
	free(rows);
}

static void rank(void) {
	assert(HomeShelves_rank("/R/A.gb", DAY) == HomeShelves_rank("/R/A.gb", DAY));
	// the order over 20 paths changes with the day
	int order[2][20];
	for (int d = 0; d < 2; d++) {
		unsigned r[20];
		for (int i = 0; i < 20; i++) {
			char p[8];
			snprintf(p, sizeof(p), "/p/%d", i);
			r[i] = HomeShelves_rank(p, DAY + d);
			order[d][i] = i;
		}
		for (int i = 1; i < 20; i++) // insertion sort by rank
			for (int j = i; j > 0 && r[order[d][j - 1]] > r[order[d][j]]; j--) {
				int t = order[d][j];
				order[d][j] = order[d][j - 1];
				order[d][j - 1] = t;
			}
	}
	assert(memcmp(order[0], order[1], sizeof(order[0])) != 0);
}

static void cache(void) {
	HomeShelfCands* c = candidates();
	HomeShelvesKey key = {DAY, 1799990000, 40960, 1799980000, -1};
	size_t size = 16384;
	char* buf = malloc(size);
	size_t len = HomeShelves_format(&key, c, buf, size);
	assert(len > 0 && len == strlen(buf));
	assert(strncmp(buf, "homeshelves 1\n", 14) == 0);

	HomeShelfCands* back = calloc(1, sizeof(*back));
	HomeShelvesKey k = {0};
	assert(HomeShelves_parse(buf, &k, back));
	assert(HomeShelves_keyEqual(&k, &key));
	assert(back->games == c->games && back->nmost == c->nmost && back->npick == c->npick && back->nfresh == c->nfresh);
	for (int i = 0; i < c->nmost; i++) {
		assert(strcmp(back->most[i].path, c->most[i].path) == 0 && strcmp(back->most[i].name, c->most[i].name) == 0);
		assert(back->most[i].seconds == c->most[i].seconds && back->most[i].last == c->most[i].last);
	}
	for (int i = 0; i < c->npick; i++) {
		assert(strcmp(back->pick[i].path, c->pick[i].path) == 0 && strcmp(back->pick[i].name, c->pick[i].name) == 0);
		assert(back->pick[i].seconds == c->pick[i].seconds && back->pick[i].last == c->pick[i].last);
	}
	for (int i = 0; i < c->nfresh; i++) {
		assert(strcmp(back->fresh[i].path, c->fresh[i].path) == 0);
		assert(strcmp(back->fresh[i].name, c->fresh[i].name) == 0);
	}
	HomeShelvesKey other = key;
	other.index_b = 7;
	assert(!HomeShelves_keyEqual(&other, &key));

	// malformed: out untouched
	HomeShelfCands* untouched = calloc(1, sizeof(*untouched));
	untouched->games = 99;
	char* bad = malloc(size);
	snprintf(bad, size, "%s", buf);
	memcpy(bad, "homeshelves 0", 13); // another version
	assert(!HomeShelves_parse(bad, &k, untouched));
	snprintf(bad, size, "%s", buf);
	char* games = strstr(bad, "games ");
	assert(games);
	games[6] = '9'; // "games 9 5 2 2": the counts still match the lines, the library count alone changes
	assert(HomeShelves_parse(bad, &k, back) && back->games == 9);
	snprintf(bad, size, "%s", buf);
	games = strstr(bad, "games ");
	char rest[16384];
	snprintf(rest, sizeof(rest), "%s", strchr(games, '\n'));
	snprintf(games, size - (games - bad), "games 7 6 2 2%s", rest); // one more Most played than its lines
	assert(!HomeShelves_parse(bad, &k, untouched));
	snprintf(bad, size, "%s", buf);
	char* end = strstr(bad, "end\n");
	assert(end);
	*end = '\0'; // no "end"
	assert(!HomeShelves_parse(bad, &k, untouched));
	assert(!HomeShelves_parse(NULL, &k, untouched));
	assert(!HomeShelves_parse("", &k, untouched));
	assert(untouched->games == 99 && untouched->nmost == 0);

	// no room: nothing
	assert(HomeShelves_format(&key, c, buf, 100) == 0);
	free(bad);
	free(untouched);
	free(back);
	free(buf);
	free(c);
}

int main(void) {
	candidates_lists();
	pick_all();
	pick_exclude();
	pick_hidden();
	pick_recent();
	pick_caps();
	candidate_caps();
	rank();
	cache();
	printf("test_home_shelves_model: ok\n");
	return 0;
}
