// Host unit test for play_cands.c (pure; the file checks are faked): the paths a game's play is looked up under, their
// order, and that later candidates cost their checks only after a miss. Run via run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../nextui/play_cands.h"

static int dir_calls, game_calls, disc_calls;
static const char* fake_dir;  // the one directory
static const char* fake_game; // its folder game file, NULL none
static const char* fake_disc; // every .m3u's first disc, NULL none

static bool isDir(const char* path) {
	dir_calls++;
	return fake_dir && strcmp(path, fake_dir) == 0;
}

static bool dirGame(const char* dir, char out[PLAY_CANDS_PATH]) {
	(void)dir;
	game_calls++;
	if (!fake_game)
		return false;
	snprintf(out, PLAY_CANDS_PATH, "%s", fake_game);
	return true;
}

static bool firstDisc(const char* m3u, char out[PLAY_CANDS_PATH]) {
	(void)m3u;
	disc_calls++;
	if (!fake_disc)
		return false;
	snprintf(out, PLAY_CANDS_PATH, "%s", fake_disc);
	return true;
}

static const PlayCandsOps ops = {isDir, dirGame, firstDisc};

typedef struct {
	char seen[4][PLAY_CANDS_PATH];
	int n;
	const char* hit; // the candidate that is logged, NULL none
} Visits;

static bool visit(const char* cand, void* ctx) {
	Visits* v = ctx;
	assert(v->n < 4);
	snprintf(v->seen[v->n++], PLAY_CANDS_PATH, "%s", cand);
	return v->hit && strcmp(cand, v->hit) == 0;
}

static void reset(const char* dir, const char* game, const char* disc) {
	dir_calls = game_calls = disc_calls = 0;
	fake_dir = dir;
	fake_game = game;
	fake_disc = disc;
}

static void test_direct_hit_costs_nothing(void) {
	reset(NULL, NULL, "/R/PS/d1.bin");
	Visits v = {.hit = "/R/GB/Tetris.gb"};
	assert(PlayCands_each("/R/GB/Tetris.gb", &ops, visit, &v));
	assert(v.n == 1 && dir_calls == 0 && game_calls == 0 && disc_calls == 0);
	// an .m3u logged by its own path never reads its discs
	Visits m = {.hit = "/R/PS/FF7.m3u"};
	assert(PlayCands_each("/R/PS/FF7.m3u", &ops, visit, &m));
	assert(m.n == 1 && dir_calls == 0 && disc_calls == 0);
}

static void test_plain_miss(void) {
	reset(NULL, NULL, NULL);
	Visits v = {0};
	assert(!PlayCands_each("/R/GB/Tetris.gb", &ops, visit, &v));
	assert(v.n == 1 && dir_calls == 1 && game_calls == 0 && disc_calls == 0);
}

static void test_folder_cue(void) {
	reset("/R/PS/Game", "/R/PS/Game/Game.cue", "/R/PS/d1.bin");
	Visits v = {.hit = "/R/PS/Game/Game.cue"};
	assert(PlayCands_each("/R/PS/Game", &ops, visit, &v));
	assert(v.n == 2 && strcmp(v.seen[0], "/R/PS/Game") == 0 && strcmp(v.seen[1], "/R/PS/Game/Game.cue") == 0);
	assert(disc_calls == 0);
	// a .cue is not an .m3u: a miss stops there
	Visits miss = {0};
	assert(!PlayCands_each("/R/PS/Game", &ops, visit, &miss));
	assert(miss.n == 2 && disc_calls == 0);
}

static void test_folder_m3u(void) {
	reset("/R/PS/FF7", "/R/PS/FF7/FF7.m3u", "/R/PS/FF7/FF7 (Disc 1).chd");
	Visits v = {.hit = "/R/PS/FF7/FF7 (Disc 1).chd"};
	assert(PlayCands_each("/R/PS/FF7", &ops, visit, &v));
	assert(v.n == 3 && strcmp(v.seen[1], "/R/PS/FF7/FF7.m3u") == 0 &&
		   strcmp(v.seen[2], "/R/PS/FF7/FF7 (Disc 1).chd") == 0);
	// found by the folder's file: the disc is never read
	reset("/R/PS/FF7", "/R/PS/FF7/FF7.m3u", "/R/PS/FF7/FF7 (Disc 1).chd");
	Visits at_file = {.hit = "/R/PS/FF7/FF7.m3u"};
	assert(PlayCands_each("/R/PS/FF7", &ops, visit, &at_file));
	assert(at_file.n == 2 && disc_calls == 0);
	// a folder without its game file: the directory alone
	reset("/R/PS/Misc", NULL, "/R/PS/d1.bin");
	Visits none = {0};
	assert(!PlayCands_each("/R/PS/Misc", &ops, visit, &none));
	assert(none.n == 1 && game_calls == 1 && disc_calls == 0);
}

static void test_m3u_file(void) {
	reset(NULL, NULL, "/R/PS/Disc1.cue");
	Visits v = {.hit = "/R/PS/Disc1.cue"};
	assert(PlayCands_each("/R/PS/Game.M3U", &ops, visit, &v)); // the suffix in any case
	assert(v.n == 2 && strcmp(v.seen[1], "/R/PS/Disc1.cue") == 0);
	// no readable disc: the path alone
	reset(NULL, NULL, NULL);
	Visits no_disc = {0};
	assert(!PlayCands_each("/R/PS/Game.m3u", &ops, visit, &no_disc));
	assert(no_disc.n == 1 && disc_calls == 1);
}

static void test_disc_not_repeated(void) {
	reset(NULL, NULL, "/R/PS/Game.m3u"); // a disc naming the playlist itself
	Visits v = {0};
	assert(!PlayCands_each("/R/PS/Game.m3u", &ops, visit, &v));
	assert(v.n == 1);
	reset("/R/PS/G", "/R/PS/G/G.m3u", "/R/PS/G/G.m3u");
	Visits f = {0};
	assert(!PlayCands_each("/R/PS/G", &ops, visit, &f));
	assert(f.n == 2);
}

static void test_empty(void) {
	reset(NULL, NULL, NULL);
	Visits v = {0};
	assert(!PlayCands_each("", &ops, visit, &v));
	assert(!PlayCands_each(NULL, &ops, visit, &v));
	assert(v.n == 0 && dir_calls == 0);
}

static void norm(const char* in, const char* want) {
	char out[PLAY_CANDS_PATH];
	PlayCands_normalise(in, out);
	if (strcmp(out, want) != 0) {
		printf("normalise(%s) = %s, want %s\n", in, out, want);
		assert(0);
	}
}

static void test_normalise(void) {
	norm("/R/PS/./Game (Disc 1).chd", "/R/PS/Game (Disc 1).chd");
	norm("/R/PS/FF7/../Game/Disc 1.cue", "/R/PS/Game/Disc 1.cue");
	norm("/R//PS///a.bin", "/R/PS/a.bin");
	norm("/R/PS/a/b/../../c.bin", "/R/PS/c.bin");
	norm("/R/PS/dir/", "/R/PS/dir");
	norm("/R/PS/.hidden/./x.bin", "/R/PS/.hidden/x.bin"); // a dot-named segment is kept
	norm("/R/PS/..x/y", "/R/PS/..x/y");
	norm("/../a", "/a"); // ".." never climbs above the root
	norm("/", "/");
	norm("a/./b/../c", "a/c");
	norm("../a", "a");
	norm("", "");
	norm("/R/PS/Game.chd", "/R/PS/Game.chd"); // already clean: unchanged
	// cut to the buffer, still terminated
	char longp[PLAY_CANDS_PATH * 2];
	memset(longp, 'x', sizeof(longp) - 1);
	longp[0] = '/';
	longp[sizeof(longp) - 1] = '\0';
	char out[PLAY_CANDS_PATH];
	PlayCands_normalise(longp, out);
	assert(strlen(out) == PLAY_CANDS_PATH - 1);
}

int main(void) {
	test_direct_hit_costs_nothing();
	test_plain_miss();
	test_folder_cue();
	test_folder_m3u();
	test_m3u_file();
	test_disc_not_repeated();
	test_empty();
	test_normalise();
	printf("test_play_cands: ok\n");
	return 0;
}
