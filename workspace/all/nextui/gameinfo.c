#include "gameinfo.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "api.h"
#include "cjson/cJSON.h"
#include "content.h"
#include "defines.h"
#include "gametimedb.h"
#include "ra_offline.h"
#include "ra_paths.h"
#include "ratools_data.h"
#include "types.h"
#include "utils.h"

// Exported by libgametimedb (not in its header): the SD-relative form the rom table stores.
void __ensure_rel_path(char* rel_path, const char* rom_path);

///////////////////////////////////////
// Data (worker thread only)

static Hash* time_by_path = NULL; // rel path -> "<seconds> <epoch>"
static Hash* hash_by_rom = NULL;  // rom.txt path -> RA hash dir name
static bool time_loaded = false;
static int time_failures = 0; // failed loads; retried up to GAMEINFO_TIME_RETRIES
static bool ra_loaded = false;

#define GAMEINFO_TIME_RETRIES 3

// Leaves time_loaded false on a DB error (e.g. SQLITE_BUSY past the timeout) so a later
// request retries instead of caching a partial table for the whole run.
static void loadTimes(void) {
	// Only read an existing DB: play_activity_db_open() creates one when missing.
	char db_path[MAX_PATH];
	snprintf(db_path, sizeof(db_path), "%s/game_logs.sqlite", SHARED_USERDATA_PATH);
	if (!exists(db_path)) {
		time_by_path = Hash_new();
		time_loaded = true;
		return;
	}

	sqlite3* db = play_activity_db_open();
	if (!db) {
		time_failures++;
		return;
	}
	sqlite3_busy_timeout(db, 500);
	Hash* table = Hash_new();
	sqlite3_stmt* stmt = NULL;
	int rc = sqlite3_prepare_v2(db, GAMETIME_TOTALS_SQL, -1, &stmt, NULL);
	if (rc == SQLITE_OK) {
		while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
			const char* path = (const char*)sqlite3_column_text(stmt, 0);
			if (!path)
				continue;
			char value[64];
			snprintf(value, sizeof(value), "%d %lld", sqlite3_column_int(stmt, 1),
					 (long long)sqlite3_column_int64(stmt, 2));
			Hash_set(table, path, value);
		}
	}
	sqlite3_finalize(stmt);
	play_activity_db_close(db);

	if (rc != SQLITE_DONE) {
		Hash_free(table);
		time_failures++;
		return;
	}
	time_by_path = table;
	time_loaded = true;
}

static void loadRaIndex(void) {
	ra_loaded = true;
	hash_by_rom = Hash_new();

	DIR* d = opendir(RA_GAMES_DIR);
	if (!d)
		return; // no RA cache: skip RA_Offline_init (it would create the dirs)

	if (!RA_Offline_rootDir()) // HomeStats_init sets it at startup, before any lookup reaches here
		RA_Offline_init(RA_USER_DIR, SDCARD_PATH);
	struct dirent* ent;
	while ((ent = readdir(d))) {
		if (ent->d_name[0] == '.')
			continue;
		char rom[MAX_PATH];
		if (RA_Offline_getGameRomPath(ent->d_name, rom, sizeof(rom)))
			Hash_set(hash_by_rom, rom, ent->d_name);
	}
	closedir(d);
}

_Static_assert(PLAY_CANDS_PATH == MAX_PATH, "the candidates are MAX_PATH paths");

static bool candIsDir(const char* path) {
	struct stat st;
	return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool candDirGameFile(const char* dir, char out[PLAY_CANDS_PATH]) {
	return dirGameFile(dir, out) != 0;
}

static bool candFirstDisc(const char* m3u, char out[PLAY_CANDS_PATH]) {
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s", m3u);
	return getFirstDisc(path, out) != 0;
}

static bool candNeverDir(const char* path) {
	(void)path;
	return false;
}

bool GameInfo_eachPlayCandidate(const char* path, bool is_file, PlayCands_visit visit, void* ctx) {
	static const PlayCandsOps ops = {candIsDir, candDirGameFile, candFirstDisc};
	static const PlayCandsOps file_ops = {candNeverDir, candDirGameFile, candFirstDisc};
	return PlayCands_each(path, is_file ? &file_ops : &ops, visit, ctx);
}

typedef struct {
	char cands[3][MAX_PATH];
	int n;
} CandList;

static bool collectCandidate(const char* cand, void* ctx) {
	CandList* list = ctx;
	if (list->n < 3)
		snprintf(list->cands[list->n++], MAX_PATH, "%s", cand);
	return false; // every candidate
}

static void loadDetailsFromJson(const char* json_path, GameInfo* info) {
	FILE* f = fopen(json_path, "rb");
	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 0 || sz > 256 * 1024) {
		fclose(f);
		return;
	}
	char* buf = malloc((size_t)sz + 1);
	if (!buf) {
		fclose(f);
		return;
	}
	size_t n = fread(buf, 1, (size_t)sz, f);
	fclose(f);
	buf[n] = '\0';

	cJSON* root = cJSON_Parse(buf);
	free(buf);
	if (!root || !cJSON_IsObject(root)) {
		if (root)
			cJSON_Delete(root);
		return;
	}

	cJSON* g = cJSON_GetObjectItem(root, "genre");
	if (g && cJSON_IsString(g) && g->valuestring[0])
		snprintf(info->genre, sizeof(info->genre), "%s", g->valuestring);
	cJSON* y = cJSON_GetObjectItem(root, "year");
	if (y && cJSON_IsString(y) && y->valuestring[0])
		snprintf(info->year, sizeof(info->year), "%s", y->valuestring);
	cJSON* p = cJSON_GetObjectItem(root, "publisher");
	if (p && cJSON_IsString(p) && p->valuestring[0])
		snprintf(info->publisher, sizeof(info->publisher), "%s", p->valuestring);
	info->has_details = info->genre[0] || info->year[0] || info->publisher[0];

	cJSON_Delete(root);
}

// False when the game time table failed to load and will be retried: the result is then not
// cached, so the next request for the path recomputes it.
static bool computeInfo(const char* path, GameInfo* info) {
	memset(info, 0, sizeof(*info));

	// Candidates: the path, its folder-game file, an .m3u's first disc (what openRom records). All of them: the play
	// time takes the first one logged, achievements the first one with a cached set.
	CandList list = {.n = 0};
	GameInfo_eachPlayCandidate(path, false, collectCandidate, &list);
	char (*cands)[MAX_PATH] = list.cands;
	int n = list.n;

	if (!time_loaded && time_failures < GAMEINFO_TIME_RETRIES)
		loadTimes();
	for (int i = 0; i < n && time_by_path && !info->has_time; i++) {
		char rel[MAX_PATH];
		__ensure_rel_path(rel, cands[i]);
		const char* value = Hash_get(time_by_path, rel);
		long long last = 0;
		int seconds = 0;
		if (value && sscanf(value, "%d %lld", &seconds, &last) == 2) {
			info->has_time = true;
			info->seconds = seconds;
			info->last_played = (time_t)last;
		}
	}

	if (!ra_loaded)
		loadRaIndex();
	for (int i = 0; i < n; i++) {
		const char* hash = Hash_get(hash_by_rom, cands[i]);
		if (!hash)
			continue;
		if (RAT_progressForHash(hash, &info->unlocked, &info->total, info->next,
								sizeof(info->next))) {
			info->has_ra = true;
			break;
		}
	}
	for (int i = 0; i < n; i++) {
		char json_path[MAX_PATH];
		if (ROM_findInfoJson(cands[i], json_path, sizeof(json_path))) {
			loadDetailsFromJson(json_path, info);
			if (info->has_details)
				break;
		}
	}

	return time_loaded || time_failures >= GAMEINFO_TIME_RETRIES;
}

///////////////////////////////////////
// Worker + result cache

#define GAMEINFO_CACHE_SIZE 32

typedef struct {
	char path[MAX_PATH];
	GameInfo info;
	unsigned age; // 0 = empty slot
} GameInfoSlot;

static pthread_t worker;
static bool worker_running = false;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static bool quitting = false;
static char pending[MAX_PATH];	 // latest request; empty = none
static char ahead[MAX_PATH];	 // latest prefetch (GameInfo_prefetch), served only while pending is empty
static char computing[MAX_PATH]; // the request the worker is on; empty = idle
static GameInfoSlot cache[GAMEINFO_CACHE_SIZE];
static unsigned cache_clock = 0;
static SDL_atomic_t loaded;
static SDL_atomic_t generation; // the worker's results so far (GameInfo_generation)

static void cacheInsert(const char* path, const GameInfo* info) {
	GameInfoSlot* slot = &cache[0];
	for (int i = 0; i < GAMEINFO_CACHE_SIZE; i++) {
		if (cache[i].age < slot->age)
			slot = &cache[i];
	}
	snprintf(slot->path, sizeof(slot->path), "%s", path);
	slot->info = *info;
	slot->age = ++cache_clock;
}

static void* workerMain(void* arg) {
	(void)arg;
	pthread_mutex_lock(&lock);
	for (;;) {
		while (!quitting && !pending[0] && !ahead[0])
			pthread_cond_wait(&wake, &lock);
		if (quitting)
			break;
		char* next = pending[0] ? pending : ahead; // a request before any prefetch
		char path[MAX_PATH];
		snprintf(path, sizeof(path), "%s", next);
		snprintf(computing, sizeof(computing), "%s", next);
		next[0] = '\0';
		pthread_mutex_unlock(&lock);

		GameInfo info;
		bool complete = computeInfo(path, &info);

		pthread_mutex_lock(&lock);
		// an incomplete result is not cached; the redraw it triggers re-requests (a retry)
		if (complete)
			cacheInsert(path, &info);
		computing[0] = '\0';
		SDL_AtomicAdd(&generation, 1);
		SDL_AtomicSet(&loaded, 1);
	}
	pthread_mutex_unlock(&lock);
	return NULL;
}

void GameInfo_init(void) {
	if (worker_running)
		return;
	quitting = false;
	pending[0] = '\0';
	ahead[0] = '\0';
	computing[0] = '\0';
	memset(cache, 0, sizeof(cache));
	cache_clock = 0;
	SDL_AtomicSet(&loaded, 0);
	worker_running = pthread_create(&worker, NULL, workerMain, NULL) == 0;
}

void GameInfo_quit(void) {
	if (!worker_running)
		return;
	pthread_mutex_lock(&lock);
	quitting = true;
	pthread_cond_signal(&wake);
	pthread_mutex_unlock(&lock);
	pthread_join(worker, NULL);
	worker_running = false;

	if (time_by_path)
		Hash_free(time_by_path);
	if (hash_by_rom)
		Hash_free(hash_by_rom);
	time_by_path = hash_by_rom = NULL;
	time_loaded = ra_loaded = false;
	time_failures = 0;
}

// A cached result into *out (true), else false; the lock held.
static bool cacheGet(const char* path, GameInfo* out) {
	for (int i = 0; i < GAMEINFO_CACHE_SIZE; i++) {
		if (cache[i].age && exactMatch(cache[i].path, path)) {
			*out = cache[i].info;
			cache[i].age = ++cache_clock;
			return true;
		}
	}
	return false;
}

bool GameInfo_get(const char* path, GameInfo* out) {
	if (!worker_running || !path || !path[0] || strlen(path) >= MAX_PATH)
		return false;
	pthread_mutex_lock(&lock);
	bool hit = cacheGet(path, out);
	if (!hit) {
		if (exactMatch(computing, path)) {
			// its result is on the way. A different pending request stays: another caller's, which dropping it would
			// leave without a result until something redraws.
			if (exactMatch(pending, path))
				pending[0] = '\0';
		} else {
			snprintf(pending, sizeof(pending), "%s", path);
			pthread_cond_signal(&wake);
		}
		if (exactMatch(ahead, path))
			ahead[0] = '\0'; // asked for now: no second run of it
	}
	pthread_mutex_unlock(&lock);
	return hit;
}

bool GameInfo_prefetch(const char* path, GameInfo* out) {
	if (!worker_running || !path || !path[0] || strlen(path) >= MAX_PATH)
		return false;
	pthread_mutex_lock(&lock);
	bool hit = cacheGet(path, out);
	if (!hit && !exactMatch(computing, path) && !exactMatch(pending, path)) {
		snprintf(ahead, sizeof(ahead), "%s", path);
		pthread_cond_signal(&wake);
	}
	pthread_mutex_unlock(&lock);
	return hit;
}

bool GameInfo_checkAsyncLoaded(void) {
	return SDL_AtomicSet(&loaded, 0) != 0;
}

unsigned GameInfo_generation(void) {
	return (unsigned)SDL_AtomicGet(&generation);
}

void GameInfo_forget(const char* path) {
	if (!worker_running || !path || !path[0])
		return;
	pthread_mutex_lock(&lock);
	for (int i = 0; i < GAMEINFO_CACHE_SIZE; i++) {
		if (cache[i].age && exactMatch(cache[i].path, path))
			cache[i].age = 0;
	}
	pthread_mutex_unlock(&lock);
	SDL_AtomicAdd(&generation, 1);
	SDL_AtomicSet(&loaded, 1);
}

bool GameInfo_pageShows(InfoPage page) {
	return CFG_getInfoDetails(page) || CFG_getInfoAch(page) || CFG_getInfoTime(page);
}

int GameInfo_segmentsOf(const GameInfo* info, InfoSeg segs[GAMEINFO_MAX_SEGS]) {
	int n = 0;
	if (info->has_details)
		n += GameInfo_detailSegments(info->genre, info->year, info->publisher, segs, GAMEINFO_MAX_SEGS);
	InfoSeg stats[3];
	int ns = GameInfo_segments(time(NULL), info->has_time ? info->last_played : 0, info->has_time ? info->seconds : -1,
							   info->has_ra ? info->unlocked : 0, info->has_ra ? info->total : 0,
							   info->has_ra ? info->next : NULL, true, stats);
	for (int i = 0; i < ns && n < GAMEINFO_MAX_SEGS; i++)
		segs[n++] = stats[i];
	return n;
}

bool GameInfo_forPage(InfoPage page, GameInfo* info) {
	if (!CFG_getInfoDetails(page))
		info->has_details = false;
	if (!CFG_getInfoTime(page))
		info->has_time = false;
	if (!CFG_getInfoAch(page))
		info->has_ra = false;
	return info->has_details || info->has_time || info->has_ra;
}
