#include "home_shelves.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "api.h"
#include "defines.h"
#include "games_sort.h"
#include "gametimedb.h"
#include "home_stats_model.h"
#include "entry_cache.h"
#include "gameinfo.h"
#include "types.h"
#include "utils.h"

// The cache's text: about 70 KB for every candidate at full path length.
#define SHELVES_TEXT_MAX (128 * 1024)

///////////////////////////////////////
// Inputs (worker thread only)

static void cachePath(char* out, size_t size) {
	snprintf(out, size, "%s/.minui/home_shelves.txt", SHARED_USERDATA_PATH);
}

static void fileSig(const char* path, long long* a, long long* b) {
	struct stat st;
	if (stat(path, &st) != 0) {
		*a = *b = -1;
		return;
	}
	*a = (long long)st.st_mtime;
	*b = (long long)st.st_size;
}

// What the result depends on: the day (Not started's order and Pick up again's 14 days), the play log and the
// library. A game played or the library rescanned changes the file's mtime or size.
static void readKey(HomeShelvesKey* key, long long now) {
	char path[MAX_PATH];
	memset(key, 0, sizeof(*key));
	key->day = HomeStats_localDay(now);
	snprintf(path, sizeof(path), "%s/game_logs.sqlite", SHARED_USERDATA_PATH);
	fileSig(path, &key->db_a, &key->db_b);
	fileSig(ROMINDEX_CACHE_PATH, &key->index_a, &key->index_b);
}

// The cache file's text (heap, the caller frees it), NULL when there is none.
static char* readCacheText(void) {
	char path[MAX_PATH];
	cachePath(path, sizeof(path));
	FILE* file = fopen(path, "r");
	if (!file)
		return NULL;
	char* text = malloc(SHELVES_TEXT_MAX + 1);
	if (text) {
		size_t len = fread(text, 1, SHELVES_TEXT_MAX, file);
		text[len] = '\0';
	}
	fclose(file);
	return text;
}

static void writeCache(const HomeShelvesKey* key, const HomeShelfCands* c) {
	char* text = malloc(SHELVES_TEXT_MAX);
	if (!text)
		return;
	size_t len = HomeShelves_format(key, c, text, SHELVES_TEXT_MAX);
	if (len > 0) {
		char path[MAX_PATH];
		cachePath(path, sizeof(path));
		writeFileAtomic(path, text, len); // tmp file + rename
	}
	free(text);
}

// Each game's total play and last play, by rom.file_path (relative to ROMS_PATH): GameInfo's own query, so a game's
// shelf always agrees with the play time its info shows. A missing DB is no play at all; false on a DB error.
static bool loadTotals(Hash* totals) {
	char db_path[MAX_PATH];
	snprintf(db_path, sizeof(db_path), "%s/game_logs.sqlite", SHARED_USERDATA_PATH);
	if (!exists(db_path))
		return true; // play_activity_db_open() would create it

	sqlite3* db = play_activity_db_open();
	if (!db)
		return false;
	sqlite3_busy_timeout(db, 500);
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
			Hash_set(totals, path, value);
		}
	}
	sqlite3_finalize(stmt);
	play_activity_db_close(db);
	return rc == SQLITE_DONE;
}

// The play log's form of an SD path: under ROMS_PATH, no leading slash, dot segments resolved (what the tracker stores
// after its realpath). Lexical, not GameInfo's realpath: the index lists ROMS_PATH paths, and a realpath per game would
// cost a library's worth of syscalls; the dot segments come from an .m3u's relative disc lines.
static const char* relPath(const char* path, char out[PLAY_CANDS_PATH]) {
	static const char roms[] = ROMS_PATH "/";
	if (strstr(path, "/.") || strstr(path, "//")) {
		PlayCands_normalise(path, out);
		path = out;
	}
	return strncmp(path, roms, sizeof(roms) - 1) == 0 ? path + sizeof(roms) - 1 : path;
}

typedef struct {
	Hash* totals;
	HomeShelfRow* row;
} PlayLookup;

static bool lookupPlay(const char* cand, void* ctx) {
	PlayLookup* look = ctx;
	char norm[PLAY_CANDS_PATH];
	const char* value = Hash_get(look->totals, relPath(cand, norm));
	return value && sscanf(value, "%d %lld", &look->row->seconds, &look->row->last) == 2;
}

static SDL_atomic_t cancel_scan; // set by quit: the index pass skips the rest of its lines

typedef struct {
	Hash* totals;
	HomeShelfRow* rows;
	int n, cap;
	bool failed; // out of memory: the result would be missing games
} IndexScan;

static void indexLine(char* path, char* label, void* arg) {
	IndexScan* scan = arg;
	if (scan->failed || SDL_AtomicGet(&cancel_scan) || play_activity_is_excluded(path))
		return;
	if (scan->n == scan->cap) {
		int grown = scan->cap ? scan->cap * 2 : 256;
		HomeShelfRow* bigger = realloc(scan->rows, grown * sizeof(*bigger));
		if (!bigger) {
			scan->failed = true;
			return;
		}
		scan->rows = bigger;
		scan->cap = grown;
	}
	char name[HOMESHELF_NAME], tag[64];
	Content_splitGameLabel(label, name, sizeof(name), tag, sizeof(tag));
	HomeShelfRow* r = &scan->rows[scan->n];
	r->path = strdup(path);
	r->name = strdup(name);
	r->seconds = 0;
	r->last = 0;
	if (!r->path || !r->name) {
		free((char*)r->path);
		free((char*)r->name);
		scan->failed = true;
		return;
	}
	scan->n++;
	// GameInfo's own lookup (a multi-disc game by its first disc), so a game that shows a play time is never Not
	// started; a game found by its own path costs no file check. The index lists files (a folder game by its .cue or
	// .m3u), so the directory check is skipped: it would be a stat per unplayed game on every recompute.
	PlayLookup look = {scan->totals, r};
	if (!GameInfo_eachPlayCandidate(path, true, lookupPlay, &look)) {
		r->seconds = 0;
		r->last = 0;
	}
}

static void freeRows(IndexScan* scan) {
	for (int i = 0; i < scan->n; i++) {
		free((char*)scan->rows[i].path);
		free((char*)scan->rows[i].name);
	}
	free(scan->rows);
}

// The candidates from the play log and the ROM index into out. False when either can't be read (a DB error, no index
// yet, out of memory, quitting): nothing is published or cached and the next request tries again.
static bool compute(long long now, int day, HomeShelfCands* out) {
	Hash* totals = Hash_new();
	if (!totals)
		return false;
	bool ok = loadTotals(totals);
	IndexScan scan = {.totals = totals};
	if (ok)
		ok = EntryCache_forEachLine(ROMINDEX_CACHE_PATH, NULL, NULL, indexLine, &scan) >= 0 && !scan.failed &&
			 !SDL_AtomicGet(&cancel_scan);
	if (ok)
		HomeShelves_candidates(scan.rows, scan.n, now, day, out);
	freeRows(&scan);
	Hash_free(totals);
	return ok;
}

///////////////////////////////////////
// Worker

static pthread_t worker;
static bool worker_running = false;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static bool quitting = false;
static bool pending = false;	  // a recompute is queued
static HomeShelfCands result;	  // the latest published result
static bool have_result = false;  // result holds one
static HomeShelvesKey result_key; // the inputs `result` is current for (worker thread only)
static bool result_keyed = false; // result_key is valid (worker thread only)
static bool cache_tried = false;  // the cache file was read (UI thread only)
static HomeShelvesKey cache_key;  // the inputs the cache file was computed from (under the lock)
static bool cache_keyed = false;  // cache_key waits for the worker's first pass to compare (under the lock)
static HomeShelfCands work;		  // the worker's scratch (worker thread only)
static SDL_atomic_t loaded;		  // set on publish, cleared by HomeShelves_checkAsyncLoaded
static SDL_atomic_t gen;		  // bumped on publish

static void publish(const HomeShelfCands* c) {
	pthread_mutex_lock(&lock);
	result = *c;
	have_result = true;
	pthread_mutex_unlock(&lock);
	SDL_AtomicIncRef(&gen);
	SDL_AtomicSet(&loaded, 1);
}

static void* workerMain(void* arg) {
	(void)arg;
	pthread_mutex_lock(&lock);
	for (;;) {
		while (!quitting && !pending)
			pthread_cond_wait(&wake, &lock);
		if (quitting)
			break;
		pending = false;
		pthread_mutex_unlock(&lock);

		long long now = (long long)time(NULL);
		HomeShelvesKey key;
		readKey(&key, now);
		if (!result_keyed) {
			pthread_mutex_lock(&lock);
			bool cached = cache_keyed && HomeShelves_keyEqual(&cache_key, &key);
			cache_keyed = false;
			pthread_mutex_unlock(&lock);
			if (cached) {
				LOG_info("shelves: cache current\n");
				result_key = key;
				result_keyed = true;
			}
		}
		if (!result_keyed || !HomeShelves_keyEqual(&key, &result_key)) {
			uint64_t start = getMicroseconds();
			if (compute(now, key.day, &work)) {
				writeCache(&key, &work);
				result_key = key;
				result_keyed = true;
				publish(&work);
				LOG_info("shelves: %d games, %d most, %d pick up, %d not started (%llu ms)\n", work.games, work.nmost,
						 work.npick, work.nfresh, (unsigned long long)((getMicroseconds() - start) / 1000));
			} else if (!SDL_AtomicGet(&cancel_scan)) { // a quit for a launch is not a failure
				LOG_info("shelves: play log or ROM index not read, retried on the next request\n");
			}
		}
		pthread_mutex_lock(&lock);
	}
	pthread_mutex_unlock(&lock);
	return NULL;
}

void HomeShelves_init(void) {
	if (worker_running)
		return;
	quitting = false;
	pending = false;
	have_result = false;
	result_keyed = false;
	cache_tried = false;
	cache_keyed = false;
	SDL_AtomicSet(&cancel_scan, 0);
	SDL_AtomicSet(&loaded, 0);
	worker_running = pthread_create(&worker, NULL, workerMain, NULL) == 0;
}

void HomeShelves_quit(void) {
	if (!worker_running)
		return;
	SDL_AtomicSet(&cancel_scan, 1); // nextui quits on every launch: don't finish a library's pass
	pthread_mutex_lock(&lock);
	quitting = true;
	pthread_cond_signal(&wake);
	pthread_mutex_unlock(&lock);
	pthread_join(worker, NULL);
	worker_running = false;
}

// The cached result, published on the calling thread before the first request reaches the worker or the first get
// returns: whatever its key, since a return from a game always changed the play log, and a stale result on Home's first
// frame beats shelves that append a frame later. Once per process: a read of a few KB (at most SHELVES_TEXT_MAX) and a
// parse of at most 104 candidate lines.
static void loadCacheOnce(void) {
	if (cache_tried)
		return;
	cache_tried = true;
	char* text = readCacheText();
	if (!text)
		return;
	pthread_mutex_lock(&lock);
	HomeShelvesKey key;
	if (HomeShelves_parse(text, &key, &result)) { // result untouched when malformed
		LOG_info("shelves: cached result published\n");
		have_result = true;
		cache_key = key;
		cache_keyed = true;
		SDL_AtomicIncRef(&gen);
	}
	pthread_mutex_unlock(&lock);
	free(text);
}

void HomeShelves_request(void) {
	loadCacheOnce();
	if (!worker_running)
		return;
	pthread_mutex_lock(&lock);
	pending = true; // one queued pass however many requests arrive
	pthread_cond_signal(&wake);
	pthread_mutex_unlock(&lock);
}

unsigned HomeShelves_gen(void) {
	return (unsigned)SDL_AtomicGet(&gen);
}

bool HomeShelves_get(HomeShelfCands* out) {
	loadCacheOnce();
	pthread_mutex_lock(&lock);
	bool ok = have_result;
	if (ok)
		*out = result;
	pthread_mutex_unlock(&lock);
	return ok;
}

bool HomeShelves_checkAsyncLoaded(void) {
	return SDL_AtomicSet(&loaded, 0) != 0;
}
