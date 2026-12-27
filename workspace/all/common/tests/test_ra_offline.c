/*
 * Host-side tests for ra_offline.c
 * Build+run:
 *   cd workspace/all/common/tests && mkdir -p build && \
 *   cc -std=gnu99 -Wall -o build/test_ra_offline test_ra_offline.c ../ra_offline.c -I.. && \
 *   ./build/test_ra_offline
 */

#include "ra_offline.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ROOT "build/ra_test_root"
#define GAMES ROOT "/cache/games"
#define CARD "/mnt/SDCARD"

static void reset_root(void) {
	system("rm -rf " ROOT);
	RA_Offline_init(ROOT, CARD);
}

static bool file_exists(const char* rel) {
	char p[512];
	snprintf(p, sizeof(p), ROOT "/%s", rel);
	struct stat st;
	return stat(p, &st) == 0;
}

static bool raw_exists(const char* path) {
	struct stat st;
	return stat(path, &st) == 0;
}

static void test_get_param(void) {
	char v[64];
	const char* pd = "r=login2&u=bob&t=tok123&x=1";
	assert(RA_Offline_getParam(pd, "r", v, sizeof(v)) && !strcmp(v, "login2"));
	assert(RA_Offline_getParam(pd, "u", v, sizeof(v)) && !strcmp(v, "bob"));
	assert(RA_Offline_getParam(pd, "x", v, sizeof(v)) && !strcmp(v, "1"));
	assert(!RA_Offline_getParam(pd, "t2", v, sizeof(v)));
	assert(!RA_Offline_getParam(pd, "og", v, sizeof(v))); // must not match inside "login2"... key match is anchored
	assert(!RA_Offline_getParam(NULL, "r", v, sizeof(v)));
	printf("ok test_get_param\n");
}

static void test_cache_classification(void) {
	reset_root();
	const char* login_body = "{\"Success\":true,\"User\":\"bob\",\"Token\":\"tok\",\"Score\":100,\"SoftcoreScore\":5}";
	RA_Offline_cacheResponse("r=login2&u=bob&p=xx", login_body, strlen(login_body));
	assert(file_exists("cache/login.json"));
	assert(RA_Offline_hasLoginCache());
	// token-form login2 (what the pak's RA_OfflineNet_cacheLogin sends)
	// lands in the same file; the legacy pak "r=login" never did (issue #105)
	reset_root();
	RA_Offline_cacheResponse("r=login&u=bob&p=xx", login_body, strlen(login_body));
	assert(!RA_Offline_hasLoginCache());
	RA_Offline_cacheResponse("r=login2&u=bob&t=tok", login_body, strlen(login_body));
	assert(RA_Offline_hasLoginCache());

	const char* gid = "{\"Success\":true,\"GameID\":1446}";
	RA_Offline_cacheResponse("r=gameid&m=abcdef0123456789abcdef0123456789", gid, strlen(gid));
	assert(file_exists("cache/games/abcdef0123456789abcdef0123456789/gameid.json"));
	assert(!strcmp(RA_Offline_currentGameHash(), "abcdef0123456789abcdef0123456789"));

	const char* sets = "{\"Success\":true,\"GameId\":1446,\"Title\":\"Test Game\",\"Sets\":[]}";
	RA_Offline_cacheResponse("r=achievementsets&u=bob&t=tok&m=abcdef0123456789abcdef0123456789",
							 sets, strlen(sets));
	assert(file_exists("cache/games/abcdef0123456789abcdef0123456789/sets.json"));
	assert(!strcmp(RA_Offline_gamesDir(), GAMES));
	assert(raw_exists(ROOT "/cache/badges")); // made by init

	const char* sess = "{\"Success\":true,\"Unlocks\":[{\"ID\":1,\"When\":1000}],\"HardcoreUnlocks\":[]}";
	RA_Offline_cacheResponse("r=startsession&u=bob&t=tok&g=1446", sess, strlen(sess));
	assert(file_exists("cache/sessions/1446.json"));
	assert(raw_exists(ROOT "/cache/sessions/1446.json"));

	// non-cacheable / failed responses must not be written
	RA_Offline_cacheResponse("r=ping&u=bob&t=tok&g=1446", "{\"Success\":true}", 16);
	char* kept = NULL;
	size_t kept_len = 0;
	assert(RA_Offline_readCacheFile("cache/sessions/1446.json", &kept, &kept_len));
	assert(kept_len == strlen(sess) && !strcmp(kept, sess)); // same game id: the session file is untouched
	free(kept);
	const char* fail = "{\"Success\":false,\"Error\":\"nope\"}";
	RA_Offline_cacheResponse("r=startsession&u=bob&t=tok&g=999", fail, strlen(fail));
	assert(!file_exists("cache/sessions/999.json"));
	// path traversal must be rejected
	RA_Offline_cacheResponse("r=gameid&m=../evil", gid, strlen(gid));
	assert(!file_exists("cache/games/../evil/gameid.json"));

	// read back
	char* body = NULL;
	size_t len = 0;
	assert(RA_Offline_readCacheFile("cache/login.json", &body, &len));
	assert(len == strlen(login_body) && !strcmp(body, login_body));
	free(body);
	assert(!RA_Offline_readCacheFile("cache/nope.json", &body, &len));
	printf("ok test_cache_classification\n");
}

static int stub_submit_ok(const RA_PendingUnlock* e, uint32_t secs, void* ud) {
	(void)e;
	(void)ud;
	assert(secs >= 1);
	return 0;
}
static int stub_submit_888_only(const RA_PendingUnlock* e, uint32_t secs, void* ud) {
	(void)secs;
	(void)ud;
	return e->achievement_id == 888 ? 0 : -1;
}
static int stub_submit_fail_777(const RA_PendingUnlock* e, uint32_t secs, void* ud) {
	(void)secs;
	(void)ud;
	return (e->achievement_id == 777) ? -1 : 0;
}
static int stub_submit_fail_all(const RA_PendingUnlock* e, uint32_t secs, void* ud) {
	(void)e;
	(void)secs;
	(void)ud;
	return -1;
}

static void test_offline_handling(void) {
	reset_root();
	// prime caches (same bodies as test_cache_classification)
	const char* login_body = "{\"Success\":true,\"User\":\"bob\",\"Token\":\"tok\",\"Score\":100,\"SoftcoreScore\":5}";
	RA_Offline_cacheResponse("r=login2&u=bob&p=xx", login_body, strlen(login_body));
	const char* gid = "{\"Success\":true,\"GameID\":1446}";
	RA_Offline_cacheResponse("r=gameid&m=aaaa1111", gid, strlen(gid));
	const char* sets = "{\"Success\":true,\"GameId\":1446,\"Title\":\"Test Game\"}";
	RA_Offline_cacheResponse("r=achievementsets&u=bob&t=tok&m=aaaa1111", sets, strlen(sets));
	const char* sess = "{\"Success\":true,\"Unlocks\":[{\"ID\":1,\"When\":1000}],\"HardcoreUnlocks\":[]}";
	RA_Offline_cacheResponse("r=startsession&u=bob&t=tok&g=1446", sess, strlen(sess));

	char* body;
	size_t len;
	int status;

	// online mode: never handles
	assert(!RA_Offline_handleRequest("r=ping&u=bob", &body, &len, &status));

	RA_Offline_setMode(RA_NET_OFFLINE);

	// login served from cache when username matches
	assert(RA_Offline_handleRequest("r=login2&u=bob&t=tok", &body, &len, &status));
	assert(status == 200 && strstr(body, "\"User\":\"bob\""));
	free(body);
	// different user -> synthesized failure
	assert(RA_Offline_handleRequest("r=login2&u=alice&t=tok", &body, &len, &status));
	assert(strstr(body, "\"Success\":false"));
	free(body);

	// gameid + sets served from cache
	assert(RA_Offline_handleRequest("r=gameid&m=aaaa1111", &body, &len, &status));
	assert(strstr(body, "\"GameID\":1446"));
	free(body);
	assert(RA_Offline_handleRequest("r=achievementsets&u=bob&t=tok&m=aaaa1111", &body, &len, &status));
	assert(strstr(body, "Test Game"));
	free(body);
	// unknown hash -> synthesized "GameID":0 (rc_client: game not recognized)
	assert(RA_Offline_handleRequest("r=gameid&m=ffff9999", &body, &len, &status));
	assert(strstr(body, "\"GameID\":0"));
	free(body);
	// reset hash back to aaaa1111 for subsequent tests (with Fix 1, hash is updated on cache miss)
	assert(RA_Offline_handleRequest("r=gameid&m=aaaa1111", &body, &len, &status));
	free(body);

	// ping synthesized
	assert(RA_Offline_handleRequest("r=ping&u=bob&t=tok&g=1446", &body, &len, &status));
	assert(strstr(body, "\"Success\":true"));
	free(body);

	// award -> journaled + success synthesized
	assert(RA_Offline_handleRequest("r=awardachievement&u=bob&t=tok&a=777&h=0&m=aaaa1111&v=x",
									&body, &len, &status));
	assert(strstr(body, "\"Success\":true") && strstr(body, "\"AchievementID\":777"));
	free(body);
	assert(RA_Offline_pendingCount() == 1);
	// duplicate award is deduped
	assert(RA_Offline_handleRequest("r=awardachievement&u=bob&t=tok&a=777&h=0&m=aaaa1111&v=x",
									&body, &len, &status));
	free(body);
	assert(RA_Offline_pendingCount() == 1);

	RA_PendingUnlock e[4];
	assert(RA_Offline_readJournal(e, 4) == 1);
	assert(!strcmp(e[0].username, "bob") && e[0].achievement_id == 777 &&
		   !strcmp(e[0].game_hash, "aaaa1111") && e[0].when > 0);

	// startsession: cached body merged with journaled unlock
	assert(RA_Offline_handleRequest("r=startsession&u=bob&t=tok&g=1446", &body, &len, &status));
	assert(strstr(body, "\"ID\":777")); // journaled entry injected
	assert(strstr(body, "\"ID\":1"));	// original server unlock kept
	free(body);
	// startsession with no cache at all -> valid synthesized body w/ journal merge
	// (different game: no journal entries for it either)
	assert(RA_Offline_handleRequest("r=achievementsets&u=bob&t=tok&m=bbbb2222", &body, &len, &status));
	free(body); // sets current hash to bbbb2222 (cache miss -> failure body, still tracks hash)
	assert(RA_Offline_handleRequest("r=startsession&u=bob&t=tok&g=555", &body, &len, &status));
	assert(strstr(body, "\"Success\":true"));
	assert(!strstr(body, "\"ID\":777")); // game 555's session must not inherit game aaaa1111's journal entry
	free(body);

	// unhandled request kinds -> synthesized failure
	assert(RA_Offline_handleRequest("r=submitlbentry&u=bob&t=tok&i=1&s=100", &body, &len, &status));
	assert(strstr(body, "\"Success\":false"));
	free(body);

	RA_Offline_setMode(RA_NET_ONLINE);
	printf("ok test_offline_handling\n");
}

static uint32_t last_secs;
static int stub_submit_keep_secs(const RA_PendingUnlock* e, uint32_t secs, void* ud) {
	(void)e;
	(void)ud;
	last_secs = secs;
	return 0;
}

// The time since the unlock that a sync at `now` sends for one earned at `when`.
static uint32_t sent_secs(long long when, time_t now) {
	reset_root();
	mkdir(ROOT "/pending", 0755);
	FILE* f = fopen(ROOT "/pending/unlocks.jsonl", "w");
	assert(f);
	fprintf(f, "{\"u\":\"bob\",\"a\":777,\"m\":\"cccc3333\",\"t\":%lld}\n", when);
	fclose(f);
	last_secs = 0;
	assert(RA_Offline_sync("bob", now, stub_submit_keep_secs, NULL, NULL) == 1);
	return last_secs;
}

static void test_sync_unset_clock(void) {
	const time_t now = 1798000000; // 2026-12
	assert(sent_secs(now - 3600, now) == 3600);
	assert(sent_secs(500, now) == 1);		 // earned with the clock unset, synced with it set
	assert(sent_secs(500, 500 + 60) == 60);	 // still unset: both times are from the same clock
	assert(sent_secs(now + 3600, now) == 1); // the clock went back
	printf("ok test_sync_unset_clock\n");
}

static void test_sync(void) {
	reset_root();
	RA_Offline_setMode(RA_NET_OFFLINE);
	char* body;
	size_t len;
	int status;
	// three pending unlocks: two for bob, one for alice
	RA_Offline_handleRequest("r=achievementsets&u=bob&t=tok&m=cccc3333", &body, &len, &status);
	free(body);
	RA_Offline_handleRequest("r=awardachievement&u=bob&t=tok&a=777&h=0&m=cccc3333", &body, &len, &status);
	free(body);
	RA_Offline_handleRequest("r=awardachievement&u=bob&t=tok&a=888&h=0&m=cccc3333", &body, &len, &status);
	free(body);
	RA_Offline_handleRequest("r=awardachievement&u=alice&t=tok&a=999&h=0&m=cccc3333", &body, &len, &status);
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);
	assert(RA_Offline_pendingCount() == 3);
	assert(RA_Offline_lastSyncTime() == 0);

	// partial failure: 777 kept, 888 synced, alice's untouched
	time_t now = time(NULL);
	assert(RA_Offline_sync("bob", now, stub_submit_fail_777, NULL, NULL) == 1);
	assert(RA_Offline_pendingCount() == 2);
	assert(RA_Offline_lastSyncTime() == now);

	// full success for bob; alice's entry survives
	assert(RA_Offline_sync("bob", now + 10, stub_submit_ok, NULL, NULL) == 1);
	assert(RA_Offline_pendingCount() == 1);
	RA_PendingUnlock e[4];
	assert(RA_Offline_readJournal(e, 4) == 1 && !strcmp(e[0].username, "alice"));

	// nothing to sync still updates lastsync and returns 0
	assert(RA_Offline_sync("bob", now + 20, stub_submit_ok, NULL, NULL) == 0);
	assert(RA_Offline_lastSyncTime() == now + 20);

	// all submissions fail: journal + lastsync untouched, returns 0
	RA_Offline_setMode(RA_NET_OFFLINE);
	RA_Offline_handleRequest("r=awardachievement&u=bob&t=tok&a=555&h=0&m=cccc3333", &body, &len, &status);
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);
	assert(RA_Offline_pendingCount() == 2); // alice's 999 + bob's new 555
	assert(RA_Offline_sync("bob", now + 30, stub_submit_fail_all, NULL, NULL) == 0);
	assert(RA_Offline_pendingCount() == 2);		   // nothing dropped
	assert(RA_Offline_lastSyncTime() == now + 20); // lastsync NOT advanced

	// unparseable journal lines survive a rewrite verbatim
	{
		FILE* f = fopen(ROOT "/pending/unlocks.jsonl", "a");
		assert(f);
		fputs("this is not json\n", f);
		fclose(f);
	}
	assert(RA_Offline_sync("alice", now + 40, stub_submit_ok, NULL, NULL) == 1); // alice's 999 syncs, triggers rewrite
	{
		char* jbody = NULL;
		size_t jlen = 0;
		assert(RA_Offline_readCacheFile("pending/unlocks.jsonl", &jbody, &jlen));
		assert(strstr(jbody, "this is not json"));
		free(jbody);
	}

	printf("ok test_sync\n");
}

// Fix B: a corrupt/truncated cache file must be treated as a cache-miss,
// never served verbatim.
static void test_corrupt_cache(void) {
	reset_root();

	// write garbage directly to each cache slot, bypassing the write-through
	// cache (RA_Offline_cacheResponse would refuse a non-"Success":true body)
	{
		char path[512];
		snprintf(path, sizeof(path), ROOT "/cache/login.json");
		FILE* f = fopen(path, "w");
		assert(f);
		fputs("corrupt", f);
		fclose(f);
	}
	{
		system("mkdir -p " GAMES "/eeee5555");
		char path[512];
		snprintf(path, sizeof(path), GAMES "/eeee5555/sets.json");
		FILE* f = fopen(path, "w");
		assert(f);
		fputs("corrupt", f);
		fclose(f);
	}
	{
		char path[512];
		snprintf(path, sizeof(path), ROOT "/cache/sessions/7777.json");
		FILE* f = fopen(path, "w");
		assert(f);
		fputs("corrupt", f);
		fclose(f);
	}

	RA_Offline_setMode(RA_NET_OFFLINE);
	char* body;
	size_t len;
	int status;

	// corrupt login.json -> "no cached login" failure, not the garbage
	assert(RA_Offline_handleRequest("r=login2&u=bob&t=tok", &body, &len, &status));
	assert(strstr(body, "\"Success\":false") && strstr(body, "no cached login"));
	assert(!strstr(body, "corrupt"));
	free(body);

	// corrupt sets.json -> "no cached achievement data" failure, not the garbage
	assert(RA_Offline_handleRequest("r=achievementsets&u=bob&t=tok&m=eeee5555", &body, &len, &status));
	assert(strstr(body, "\"Success\":false") && strstr(body, "no cached achievement data"));
	assert(!strstr(body, "corrupt"));
	free(body);

	// corrupt session cache -> merge falls back to the synthesized empty base
	assert(RA_Offline_handleRequest("r=startsession&u=bob&t=tok&g=7777", &body, &len, &status));
	assert(strstr(body, "\"Success\":true"));
	assert(!strstr(body, "corrupt"));
	free(body);

	RA_Offline_setMode(RA_NET_ONLINE);
	printf("ok test_corrupt_cache\n");
}

// Fix C: a synced (confirmed) unlock must keep suppressing re-triggers
// offline even though the cached session body predates the sync.
static void test_confirmed(void) {
	reset_root();

	RA_Offline_setMode(RA_NET_OFFLINE);
	char* body;
	size_t len;
	int status;
	// sets ra_current_hash = dddd4444 (cache miss -> failure body, side effect only)
	RA_Offline_handleRequest("r=achievementsets&u=carol&t=tok&m=dddd4444", &body, &len, &status);
	free(body);
	RA_Offline_handleRequest("r=awardachievement&u=carol&t=tok&a=4242&h=0&m=dddd4444",
							 &body, &len, &status);
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);
	assert(RA_Offline_pendingCount() == 1);

	time_t now = time(NULL);
	assert(RA_Offline_sync("carol", now, stub_submit_ok, NULL, NULL) == 1);
	assert(RA_Offline_pendingCount() == 0); // confirmed entries are NOT pending

	// offline again: startsession for the same game must still carry the
	// synced achievement (sourced from confirmed.jsonl; no cached session
	// exists here so the merge starts from the empty base)
	RA_Offline_setMode(RA_NET_OFFLINE);
	assert(RA_Offline_handleRequest("r=startsession&u=carol&t=tok&g=9001", &body, &len, &status));
	assert(strstr(body, "\"ID\":4242"));
	free(body);
	assert(RA_Offline_pendingCount() == 0);
	RA_Offline_setMode(RA_NET_ONLINE);

	// duplicate suppression: a cached session whose body already lists the
	// confirmed ID must not get it injected a second time
	const char* sess_dup = "{\"Success\":true,\"Unlocks\":[{\"ID\":4242,\"When\":123}],\"HardcoreUnlocks\":[]}";
	RA_Offline_cacheResponse("r=startsession&u=carol&t=tok&g=7001", sess_dup, strlen(sess_dup));
	RA_Offline_setMode(RA_NET_OFFLINE);
	assert(RA_Offline_handleRequest("r=startsession&u=carol&t=tok&g=7001", &body, &len, &status));
	char* first = strstr(body, "\"ID\":4242");
	assert(first);
	char* second = strstr(first + 1, "\"ID\":4242");
	assert(!second);
	free(body);

	RA_Offline_setMode(RA_NET_ONLINE);
	printf("ok test_confirmed\n");
}

static void test_game_rom_path(void) {
	reset_root();

	// miss returns false, out buffer untouched semantics aside
	char out[256];
	assert(!RA_Offline_getGameRomPath("abcdef0123456789abcdef0123456789", out, sizeof(out)));

	// set -> get roundtrip
	RA_Offline_setGameRomPath("abcdef0123456789abcdef0123456789",
							  "/mnt/SDCARD/Roms/Game Boy (GB)/Some Game (USA).gb");
	assert(file_exists("cache/games/abcdef0123456789abcdef0123456789/rom.txt"));
	assert(RA_Offline_getGameRomPath("abcdef0123456789abcdef0123456789", out, sizeof(out)));
	assert(!strcmp(out, "/mnt/SDCARD/Roms/Game Boy (GB)/Some Game (USA).gb"));

	// stored relative to the card so another OS can resolve it
	{
		FILE* f = fopen(GAMES "/abcdef0123456789abcdef0123456789/rom.txt", "r");
		assert(f);
		char raw[256] = {0};
		assert(fgets(raw, sizeof(raw), f));
		fclose(f);
		assert(!strcmp(raw, "Roms/Game Boy (GB)/Some Game (USA).gb"));
	}

	// overwrite replaces the previous value
	RA_Offline_setGameRomPath("abcdef0123456789abcdef0123456789", "/mnt/SDCARD/Roms/Other.gb");
	assert(RA_Offline_getGameRomPath("abcdef0123456789abcdef0123456789", out, sizeof(out)));
	assert(!strcmp(out, "/mnt/SDCARD/Roms/Other.gb"));

	// legacy absolute record (older builds) reads back unchanged
	{
		FILE* f = fopen(GAMES "/abcdef0123456789abcdef0123456789/rom.txt", "w");
		assert(f);
		fputs("/mnt/SDCARD/Roms/Legacy.gb\n", f);
		fclose(f);
	}
	assert(RA_Offline_getGameRomPath("abcdef0123456789abcdef0123456789", out, sizeof(out)));
	assert(!strcmp(out, "/mnt/SDCARD/Roms/Legacy.gb"));

	// a path off the card is kept as given
	RA_Offline_setGameRomPath("abcdef0123456789abcdef0123456789", "/tmp/elsewhere.gb");
	assert(RA_Offline_getGameRomPath("abcdef0123456789abcdef0123456789", out, sizeof(out)));
	assert(!strcmp(out, "/tmp/elsewhere.gb"));
	// "/mnt/SDCARD2/..." only shares a prefix with the card root
	RA_Offline_setGameRomPath("abcdef0123456789abcdef0123456789", "/mnt/SDCARD2/x.gb");
	assert(RA_Offline_getGameRomPath("abcdef0123456789abcdef0123456789", out, sizeof(out)));
	assert(!strcmp(out, "/mnt/SDCARD2/x.gb"));

	// unsafe hash (path traversal attempt) is rejected on both set and get
	RA_Offline_setGameRomPath("../evil", "/mnt/SDCARD/Roms/x.gb");
	assert(!file_exists("cache/games/../evil/rom.txt"));
	assert(!RA_Offline_getGameRomPath("../evil", out, sizeof(out)));

	// miss for a different (valid) hash
	assert(!RA_Offline_getGameRomPath("ffff9999", out, sizeof(out)));

	printf("ok test_game_rom_path\n");
}


static void test_update_cached_scores(void) {
	reset_root();
	const char* login_body = "{\"Success\":true,\"User\":\"bob\",\"Token\":\"tok\",\"Score\":0,\"SoftcoreScore\":0}";
	RA_Offline_cacheResponse("r=login2&u=bob&p=xx", login_body, strlen(login_body));

	RA_Offline_updateCachedScores(150, 275);

	char* body = NULL;
	size_t len = 0;
	assert(RA_Offline_readCacheFile("cache/login.json", &body, &len));
	assert(strstr(body, "\"Score\":150"));
	assert(strstr(body, "\"SoftcoreScore\":275"));
	assert(strstr(body, "\"User\":\"bob\"")); // rest of the body intact
	assert(strstr(body, "\"Token\":\"tok\""));
	free(body);

	// no cached login: must be a clean no-op
	reset_root();
	RA_Offline_updateCachedScores(1, 2);
	assert(!RA_Offline_readCacheFile("cache/login.json", &body, &len));
	printf("ok test_update_cached_scores\n");
}

static void test_online_award_journal(void) {
	reset_root();
	// online mode: awards are journaled before sending, regardless of mode
	assert(RA_Offline_getMode() == RA_NET_ONLINE);
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=777&h=0&m=aaaa1111&v=x"));
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=888&h=0&m=aaaa1111&v=x"));
	// rc_client retry of the same unlock is deduped
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=777&h=0&m=aaaa1111&o=5&v=x"));
	assert(RA_Offline_pendingCount() == 2);

	// not an award / missing or unsafe params: rejected, journal untouched
	assert(!RA_Offline_journalAward("r=ping&u=bob&t=tok&g=1"));
	assert(!RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=999&h=0"));
	assert(!RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=0&h=0&m=aaaa1111"));
	assert(!RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=5&h=0&m=../../x"));
	assert(!RA_Offline_journalAward(NULL));
	assert(RA_Offline_pendingCount() == 2);

	// server answered 777: only that entry goes
	RA_Offline_removePending("bob", 777, "aaaa1111");
	RA_PendingUnlock e[4];
	assert(RA_Offline_readJournal(e, 4) == 1);
	assert(e[0].achievement_id == 888);
	// misses (other user / hash / id) are no-ops
	RA_Offline_removePending("alice", 888, "aaaa1111");
	RA_Offline_removePending("bob", 888, "bbbb2222");
	RA_Offline_removePending("bob", 999, "aaaa1111");
	assert(RA_Offline_pendingCount() == 1);
	RA_Offline_removePending("bob", 888, "aaaa1111");
	assert(RA_Offline_pendingCount() == 0);

	// no journal file at all: clean no-op
	reset_root();
	RA_Offline_removePending("bob", 777, "aaaa1111");
	assert(RA_Offline_pendingCount() == 0);
	printf("ok test_online_award_journal\n");
}

// 777 rejected for good, everything else accepted
static int stub_submit_reject_777(const RA_PendingUnlock* e, uint32_t secs, void* ud) {
	(void)secs;
	(void)ud;
	return e->achievement_id == 777 ? 1 : 0;
}

static void test_award_rejection(void) {
	// real server bodies (probed 2026-10-05)
	const char* ok = "{\"Success\":true,\"Score\":10,\"SoftcoreScore\":5,\"AchievementID\":46828}";
	const char* has = "{\"Success\":false,\"Error\":\"User already has this achievement awarded.\"}";
	const char* gone = "{\"Success\":false,\"Status\":404,\"Code\":\"not_found\",\"Error\":\"Unknown achievement.\"}";
	const char* auth = "{\"Success\":false,\"Status\":401,\"Code\":\"invalid_credentials\",\"Error\":\"Invalid user\\/token combination.\"}";
	const char* html = "<html><body>Hotel WiFi login</body></html>";
	assert(RA_Offline_classifyAwardResponse(200, ok, strlen(ok)) == RA_AWARD_ACCEPTED);
	assert(RA_Offline_classifyAwardResponse(200, has, strlen(has)) == RA_AWARD_ACCEPTED);
	assert(RA_Offline_classifyAwardResponse(404, gone, strlen(gone)) == RA_AWARD_REJECTED);
	assert(RA_Offline_classifyAwardResponse(401, auth, strlen(auth)) == RA_AWARD_RETRY);
	assert(RA_Offline_classifyAwardResponse(200, html, strlen(html)) == RA_AWARD_RETRY);
	assert(RA_Offline_classifyAwardResponse(503, ok, strlen(ok)) == RA_AWARD_RETRY);
	assert(RA_Offline_classifyAwardResponse(200, NULL, 0) == RA_AWARD_RETRY);
	// length-bounded: the match must lie inside body_len
	assert(RA_Offline_classifyAwardResponse(200, ok, 5) == RA_AWARD_RETRY);

	// sync: a rejected entry is dropped but neither counted nor confirmed
	reset_root();
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=777&h=0&m=dddd4444"));
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=888&h=0&m=dddd4444"));
	time_t now = time(NULL);
	assert(RA_Offline_sync("bob", now, stub_submit_reject_777, NULL, NULL) == 1);
	assert(RA_Offline_pendingCount() == 0);
	RA_PendingUnlock c[4];
	assert(RA_Offline_readConfirmed(c, 4) == 1 && c[0].achievement_id == 888);

	// only rejections: journal still rewritten, lastsync not advanced
	reset_root();
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=777&h=0&m=dddd4444"));
	assert(RA_Offline_sync("bob", now, stub_submit_reject_777, NULL, NULL) == 0);
	assert(RA_Offline_pendingCount() == 0);
	assert(RA_Offline_lastSyncTime() == 0);
	assert(RA_Offline_readConfirmed(c, 4) == 0);
	printf("ok test_award_rejection\n");
}

static int count_lines(const char* rel) {
	char p[512];
	snprintf(p, sizeof(p), ROOT "/%s", rel);
	FILE* f = fopen(p, "r");
	if (!f)
		return 0;
	int n = 0;
	char line[512];
	while (fgets(line, sizeof(line), f))
		n++;
	fclose(f);
	return n;
}

static void test_confirmed_growth(void) {
	reset_root();
	// a long-lived confirmed file: more old lines (other game) than the
	// per-read cap, then one newer entry for the game being played
	{
		FILE* f = fopen(ROOT "/pending/confirmed.jsonl", "w");
		assert(f);
		for (int i = 0; i < RA_OFFLINE_MAX_PENDING + 100; i++)
			fprintf(f, "{\"u\":\"bob\",\"a\":%d,\"m\":\"eeee5555\",\"t\":1}\n", 100000 + i);
		fputs("{\"u\":\"bob\",\"a\":4242,\"m\":\"ffff6666\",\"t\":2}\n", f);
		fputs("{\"u\":\"alice\",\"a\":4242,\"m\":\"ffff6666\",\"t\":2}\n", f);
		fputs("not json\n", f);
		fclose(f);
	}
	char* body;
	size_t len;
	int status;
	RA_Offline_setMode(RA_NET_OFFLINE);
	RA_Offline_handleRequest("r=achievementsets&u=bob&t=tok&m=ffff6666", &body, &len, &status);
	free(body);
	// the newer entry past the cap still reaches the offline session
	assert(RA_Offline_handleRequest("r=startsession&u=bob&t=tok&g=8001", &body, &len, &status));
	assert(strstr(body, "\"ID\":4242"));
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);

	// whole-file read past the cap keeps the NEWEST entries (oldest first)
	{
		RA_PendingUnlock* all = malloc(sizeof(RA_PendingUnlock) * RA_OFFLINE_MAX_PENDING);
		assert(all);
		int n = RA_Offline_readConfirmed(all, RA_OFFLINE_MAX_PENDING);
		assert(n == RA_OFFLINE_MAX_PENDING);
		assert(all[n - 1].achievement_id == 4242 && !strcmp(all[n - 1].username, "alice"));
		assert(all[n - 2].achievement_id == 4242 && !strcmp(all[n - 2].username, "bob"));
		assert(all[0].achievement_id == 100000 + 102); // 1124 parsed lines, newest 1024 kept
		for (int i = 1; i < n - 2; i++)
			assert(all[i].achievement_id == all[i - 1].achievement_id + 1);
		// small max: still the newest, in order
		RA_PendingUnlock few[3];
		assert(RA_Offline_readConfirmed(few, 3) == 3);
		assert(few[0].achievement_id == 100000 + RA_OFFLINE_MAX_PENDING + 99);
		assert(!strcmp(few[1].username, "bob") && !strcmp(few[2].username, "alice"));
		// per-hash read: any user (NULL) vs one user
		assert(RA_Offline_readConfirmedFor(NULL, "ffff6666", all, RA_OFFLINE_MAX_PENDING) == 2);
		assert(RA_Offline_readConfirmedFor("bob", "ffff6666", all, RA_OFFLINE_MAX_PENDING) == 1);
		assert(RA_Offline_readConfirmedFor("bob", "eeee5555", all, 10) == 10); // bounded by max
		free(all);
	}

	int before = count_lines("pending/confirmed.jsonl");
	// a fresh online session that lists 4242 + one of the old ids prunes
	// exactly bob's copies of those two; alice's and the malformed line stay
	const char* sess = "{\"Success\":true,\"Unlocks\":[{\"ID\":4242,\"When\":5},{\"ID\":100003,\"When\":5}],\"HardcoreUnlocks\":[]}";
	RA_Offline_cacheResponse("r=startsession&u=bob&t=tok&g=8001", sess, strlen(sess));
	assert(count_lines("pending/confirmed.jsonl") == before - 2);
	RA_PendingUnlock* c = malloc(sizeof(RA_PendingUnlock) * (RA_OFFLINE_MAX_PENDING + 200));
	assert(c);
	char* cbody = NULL;
	size_t clen = 0;
	assert(RA_Offline_readCacheFile("pending/confirmed.jsonl", &cbody, &clen));
	assert(!strstr(cbody, "\"u\":\"bob\",\"a\":4242,"));
	assert(!strstr(cbody, "\"a\":100003,"));
	assert(strstr(cbody, "\"u\":\"alice\",\"a\":4242,"));
	assert(strstr(cbody, "not json"));
	free(cbody);
	free(c);

	// non-session responses and failure bodies never prune
	before = count_lines("pending/confirmed.jsonl");
	const char* sets = "{\"Success\":true,\"ID\":100004}";
	RA_Offline_cacheResponse("r=achievementsets&u=bob&t=tok&m=eeee5555", sets, strlen(sets));
	const char* fail = "{\"Success\":false,\"Unlocks\":[{\"ID\":100005}]}";
	RA_Offline_cacheResponse("r=startsession&u=bob&t=tok&g=8001", fail, strlen(fail));
	assert(count_lines("pending/confirmed.jsonl") == before);
	printf("ok test_confirmed_growth\n");
}

// Issue #161: rc_client journals unlocks under the server's case-corrected
// "User" (login2 accepts any spelling), while the sync is handed the username
// typed in Settings. RA usernames are case-insensitive, so the two must match.
static void test_sync_username_case(void) {
	reset_root();
	RA_Offline_setMode(RA_NET_OFFLINE);
	char* body;
	size_t len;
	int status;
	RA_Offline_handleRequest("r=awardachievement&u=alexm&t=tok&a=777&h=0&m=dddd4444", &body, &len, &status);
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);
	assert(RA_Offline_pendingCount() == 1);

	assert(RA_Offline_sync("AlexM", time(NULL), stub_submit_ok, NULL, NULL) == 1);
	assert(RA_Offline_pendingCount() == 0);
	RA_PendingUnlock e[4];
	assert(RA_Offline_readConfirmedFor("ALEXM", "dddd4444", e, 4) == 1);
	printf("ok test_sync_username_case\n");
}

// Issue #161: online, the game's startsession reaches rc_client before the
// background sync has uploaded the offline unlock, so the session must carry
// the journaled (and just-confirmed) unlocks or the achievement shows locked.
static void test_online_session_merge(void) {
	reset_root();
	RA_Offline_setMode(RA_NET_OFFLINE);
	char* body;
	size_t len;
	int status;
	RA_Offline_handleRequest("r=awardachievement&u=alexm&t=tok&a=777&h=0&m=dddd4444", &body, &len, &status);
	free(body);
	RA_Offline_handleRequest("r=awardachievement&u=alexm&t=tok&a=888&h=0&m=dddd4444", &body, &len, &status);
	free(body);
	RA_Offline_handleRequest("r=awardachievement&u=alexm&t=tok&a=999&h=0&m=eeee5555", &body, &len, &status);
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);

	// online: the game's hash comes from its achievementsets response
	const char* sets = "{\"Success\":true,\"GameId\":1446}";
	RA_Offline_cacheResponse("r=achievementsets&u=AlexM&t=tok&m=dddd4444", sets, strlen(sets));

	// 888 synced (confirmed) between the session request and its answer
	assert(RA_Offline_sync("alexm", time(NULL), stub_submit_888_only, NULL, NULL) == 1);

	const char* sess = "{\"Success\":true,\"Unlocks\":[{\"ID\":1,\"When\":1000}],\"HardcoreUnlocks\":[]}";
	const char* post = "r=startsession&u=AlexM&t=tok&g=1446&h=0";
	RA_Offline_cacheResponse(post, sess, strlen(sess));
	body = RA_Offline_mergeSession(post, sess, strlen(sess), &len);
	assert(body && len == strlen(body));
	assert(strstr(body, "\"ID\":1,") && strstr(body, "\"ID\":777,") && strstr(body, "\"ID\":888,"));
	assert(!strstr(body, "\"ID\":999")); // another game's unlock stays out
	free(body);
	// the on-disk cache keeps the server's own body
	char* cached;
	size_t clen;
	assert(RA_Offline_readCacheFile("cache/sessions/1446.json", &cached, &clen));
	assert(!strstr(cached, "\"ID\":777"));
	free(cached);

	// nothing to add, a failure body, or not a session: NULL (use the original)
	const char* full = "{\"Success\":true,\"Unlocks\":[{\"ID\":777,\"When\":1},{\"ID\":888,\"When\":2}]}";
	assert(!RA_Offline_mergeSession(post, full, strlen(full), &len));
	const char* fail = "{\"Success\":false,\"Error\":\"x\"}";
	assert(!RA_Offline_mergeSession(post, fail, strlen(fail), &len));
	assert(!RA_Offline_mergeSession("r=ping&u=AlexM", sess, strlen(sess), &len));
	printf("ok test_online_session_merge\n");
}

// A session body without an "Unlocks":[ array gets one inserted after its opening brace.
static void test_merge_no_unlocks_array(void) {
	reset_root();
	RA_Offline_setMode(RA_NET_OFFLINE);
	char* body;
	size_t len;
	int status;
	RA_Offline_handleRequest("r=awardachievement&u=dana&t=tok&a=777&h=0&m=dddd4444", &body, &len, &status);
	free(body);
	RA_Offline_setMode(RA_NET_ONLINE);
	const char* sess = "{\"Success\":true,\"HardcoreUnlocks\":[]}";
	body = RA_Offline_mergeSession("r=startsession&u=dana&t=tok&g=1&m=dddd4444", sess, strlen(sess), &len);
	assert(body && len == strlen(body));
	const char* head = "{\"Unlocks\":[{\"ID\":777,\"When\":";
	assert(strncmp(body, head, strlen(head)) == 0);
	assert(strstr(body, "}],\"Success\":true,\"HardcoreUnlocks\":[]}"));
	free(body);
	printf("ok test_merge_no_unlocks_array\n");
}

// Journal lines longer than the 512-byte read buffer pass through RA_Offline_removePending whole.
static void test_long_journal_line(void) {
	reset_root();
	char pad[700];
	memset(pad, 'x', sizeof(pad) - 1);
	pad[sizeof(pad) - 1] = '\0';
	const char* keep = "{\"u\":\"bob\",\"a\":1,\"m\":\"aaaa1111\",\"t\":1}\n";
	const char* drop = "{\"u\":\"bob\",\"a\":4242,\"m\":\"aaaa1111\",\"t\":1}\n";
	char want[4096];
	// a long garbage line, then one whose tail past byte 511 reads as the entry being removed
	snprintf(want, sizeof(want), "%s%s\n%.*s%s%s", keep, pad, 511, pad, drop, keep);
	FILE* f = fopen(ROOT "/pending/unlocks.jsonl", "w");
	assert(f);
	fputs(want, f);
	fputs(drop, f);
	fclose(f);
	RA_Offline_removePending("bob", 4242, "aaaa1111");
	f = fopen(ROOT "/pending/unlocks.jsonl", "r");
	assert(f);
	char got[4096] = {0};
	size_t n = fread(got, 1, sizeof(got) - 1, f);
	fclose(f);
	got[n] = '\0';
	// only the whole-line entry went; the long lines (and the head of the second one) are kept verbatim
	assert(strcmp(got, want) == 0);
	printf("ok test_long_journal_line\n");
}

// A journal line cut short by a power loss must not swallow the next unlock.
static void test_append_after_cut_line(void) {
	reset_root();
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=777&h=0&m=aaaa1111&v=x"));
	const char* cut = "{\"u\":\"bob\",\"a\":555,\"m\":\"aaaa";
	FILE* f = fopen(ROOT "/pending/unlocks.jsonl", "a");
	assert(f);
	fputs(cut, f);
	fclose(f);
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=888&h=0&m=aaaa1111&v=x"));
	assert(RA_Offline_journalAward("r=awardachievement&u=bob&t=tok&a=999&h=0&m=aaaa1111&v=x"));

	RA_PendingUnlock e[4];
	assert(RA_Offline_readJournal(e, 4) == 3);
	assert(e[0].achievement_id == 777 && e[1].achievement_id == 888 && e[2].achievement_id == 999);
	char* body = NULL;
	size_t len = 0;
	assert(RA_Offline_readCacheFile("pending/unlocks.jsonl", &body, &len));
	assert(body[0] == '{' && !strstr(body, "\n\n")); // no blank line where none was needed
	char want[64];
	snprintf(want, sizeof(want), "\n%s\n{", cut);
	assert(strstr(body, want));
	free(body);
	printf("ok test_append_after_cut_line\n");
}

int main(void) {
	test_get_param();
	test_cache_classification();
	test_offline_handling();
	test_sync_unset_clock();
	test_sync();
	test_corrupt_cache();
	test_confirmed();
	test_game_rom_path();
	test_update_cached_scores();
	test_online_award_journal();
	test_award_rejection();
	test_confirmed_growth();
	test_sync_username_case();
	test_online_session_merge();
	test_merge_no_unlocks_array();
	test_long_journal_line();
	test_append_after_cut_line();
	printf("ALL TESTS PASSED\n");
	return 0;
}
