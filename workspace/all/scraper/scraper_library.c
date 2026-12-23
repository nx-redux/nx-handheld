// Artwork Manager's library: the systems and ROMs on the card with their art state,
// the locked scrape queue and the thread that works through it.
#include <dirent.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "defines.h"
#include "api.h"
#include "ui_listview.h"
#include "utils.h"
#include "map_alias.h"

#include "scraper_core.h"
#include "scraper_libretro.h"
#include "scraper_names.h"
#include "scraper_scan.h"
#include "scraper_sources.h"
#include "scraper_systems.h"
#include "scraper_internal.h"

// ============================================
// Scrape Queue (scrape_queue.c; every access holds queue_mutex)
// ============================================

ScrapeQueue scrape_queue = {0};
pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t queue_cond = PTHREAD_COND_INITIALIZER;
pthread_t scraper_thread = 0;
volatile bool scraper_running = false;
volatile bool scraper_thread_started = false;
volatile bool queue_dirty = false;

// ============================================
// Library State
// ============================================

SystemEntry systems[MAX_SYSTEMS] = {0};
int system_count = 0;

ROMEntry* roms = NULL;
static int roms_cap = 0;
int rom_count = 0;

ScraperPrefs scraper_prefs = {0};

// ============================================
// System Scanner
// ============================================

typedef struct {
	int roms;
	int scraped;
} GameCounts;

static bool count_game_cb(const ScanGame* g, void* ud) {
	GameCounts* c = ud;
	c->roms++;
	// each picture as a .png, or a .jpg/.jpeg of the same name (the companion app's art)
	char variant[512];
	Scraper_variantPath(g->art_png, "screenshot", variant, sizeof(variant));
	bool has_screenshot = ROM_artExists(variant, sizeof(variant));
	Scraper_variantPath(g->art_png, "boxart", variant, sizeof(variant));
	bool has_boxart = ROM_artExists(variant, sizeof(variant));
	if (!has_boxart) {
		Scraper_variantPath(g->art_png, "boxart2d", variant, sizeof(variant));
		has_boxart = ROM_artExists(variant, sizeof(variant));
	}
	Scraper_variantPath(g->art_png, "mix", variant, sizeof(variant));
	bool has_mix = ROM_artExists(variant, sizeof(variant));
	if (ScraperPrefs_isComplete(&scraper_prefs, has_screenshot, has_boxart, has_mix))
		c->scraped++;
	return true;
}

// Count games the way nextui lists them (any non-hidden file, folder games
// as one, nested folders included) and how many are already scraped (ScraperPrefs_isComplete).
static GameCounts countGames(const char* dirpath) {
	GameCounts c = {0, 0};
	Scan_walk(dirpath, count_game_cb, &c);
	return c;
}

// Folders that hold standalone games rather than one console's ROMs: there is
// no ScreenScraper system to query, so they are left out of the Library rather
// than listed as unsupported. nextui's "Fetch art" excludes the same tags.
static bool isLibraryExcludedTag(const char* tag) {
	static const char* excluded[] = {"PORTS", "CUSTOM", "EXTRAS", NULL};
	for (int i = 0; excluded[i]; i++)
		if (strcasecmp(tag, excluded[i]) == 0)
			return true;
	return false;
}

static int systemCompare(const void* a, const void* b) {
	return strcasecmp(((const SystemEntry*)a)->name, ((const SystemEntry*)b)->name);
}

void scanSystems(void) {
	system_count = 0;
	DIR* dir = opendir(ROMS_PATH);
	if (!dir)
		return;

	struct dirent* entry;
	while ((entry = readdir(dir)) != NULL && system_count < MAX_SYSTEMS) {
		if (entry->d_name[0] == '.')
			continue;
		char sys_path[512];
		snprintf(sys_path, sizeof(sys_path), "%s/%s", ROMS_PATH, entry->d_name);
		if (!Scan_isDirEntry(sys_path, entry))
			continue;

		char tag[64];
		Scraper_extractTag(entry->d_name, tag, sizeof(tag));
		if (tag[0] == '\0' || isLibraryExcludedTag(tag))
			continue;

		// Unknown tags stay in the list, marked unsupported, so a folder that
		// cannot be scraped is visible instead of silently missing.
		int sid = ScraperSystems_getId(tag);
		const char* lr_sys[LIBRETRO_MAX_SYSTEMS];
		bool has_lr = Libretro_systems(tag, NULL, lr_sys) > 0;

		SystemEntry* sys = &systems[system_count];
		Scraper_extractDisplayName(entry->d_name, sys->name, sizeof(sys->name));
		snprintf(sys->tag, sizeof(sys->tag), "%s", tag);
		snprintf(sys->path, sizeof(sys->path), "%s", sys_path);
		sys->system_id = sid;
		sys->supported = (sid >= 0) || has_lr || ScraperSources_hasSgdbKey();
		GameCounts counts = countGames(sys->path);
		sys->rom_count = counts.roms;
		sys->scraped_count = counts.scraped;

		if (sys->rom_count > 0)
			system_count++;
	}
	closedir(dir);

	qsort(systems, system_count, sizeof(SystemEntry), systemCompare);
}

// ============================================
// ROM Scanner
// ============================================

static int romCompare(const void* a, const void* b) {
	return strcasecmp(((const ROMEntry*)a)->label, ((const ROMEntry*)b)->label);
}

// ---- map.txt display aliases (nextui "Rename") ---------------------------
// nextui shows a game's map.txt alias in place of its filename. The alias
// lives in <entry's parent dir>/map.txt keyed by the basename nextui lists:
// the filename (with extension) for a flat game, the folder name for a
// folder game. Scan_walk emits a directory's games together, so a single-slot
// cache reads each map.txt at most a handful of times per scan.

typedef struct {
	char* key;
	char* val;
} MapAlias;

static char map_cache_dir[512] = "";
static MapAlias* map_cache = NULL;
static int map_cache_count = 0;

static void mapCacheFree(void) {
	for (int i = 0; i < map_cache_count; i++) {
		free(map_cache[i].key);
		free(map_cache[i].val);
	}
	free(map_cache);
	map_cache = NULL;
	map_cache_count = 0;
	map_cache_dir[0] = '\0';
}

static bool mapCacheVisit(const char* key, const char* val, void* ud) {
	int* cap = (int*)ud;
	if (map_cache_count == *cap) {
		int ncap = *cap ? *cap * 2 : 64;
		MapAlias* grown = realloc(map_cache, (size_t)ncap * sizeof(*grown));
		if (!grown)
			return false;
		map_cache = grown;
		*cap = ncap;
	}
	map_cache[map_cache_count].key = strdup(key);
	map_cache[map_cache_count].val = strdup(val);
	map_cache_count++;
	return true;
}

// Load <dir>/map.txt into the cache (no-op if <dir> is already cached, even
// when it had no map.txt — the empty result is cached too).
static void mapCacheLoad(const char* dir) {
	if (strcmp(dir, map_cache_dir) == 0)
		return;
	mapCacheFree();
	snprintf(map_cache_dir, sizeof(map_cache_dir), "%s", dir);

	char path[600];
	snprintf(path, sizeof(path), "%s/map.txt", dir);
	int cap = 0;
	MapAlias_readFile(path, mapCacheVisit, &cap);
}

static const char* mapAliasFor(const char* dir, const char* key) {
	mapCacheLoad(dir);
	for (int i = 0; i < map_cache_count; i++)
		if (strcmp(map_cache[i].key, key) == 0)
			return map_cache[i].val;
	return NULL;
}

static void refreshRomArt(ROMEntry* rom);

static bool scan_rom_cb(const ScanGame* g, void* ud) {
	(void)ud;
	if (rom_count >= roms_cap) {
		int ncap = roms_cap ? roms_cap * 2 : 512;
		ROMEntry* grown = realloc(roms, (size_t)ncap * sizeof(ROMEntry));
		if (!grown) {
			LOG_error("Scraper: out of memory at %d ROMs, the list is cut short\n", rom_count);
			return false;
		}
		roms = grown;
		roms_cap = ncap;
	}
	ROMEntry* rom = &roms[rom_count++];
	snprintf(rom->filename, sizeof(rom->filename), "%s", g->filename);
	snprintf(rom->path, sizeof(rom->path), "%s", g->path);
	// Show the map.txt alias (nextui "Rename") when the game has one,
	// otherwise the filename-derived label — matching the main game list.
	char map_dir[SCAN_PATH_MAX], map_key[SCAN_NAME_MAX];
	Scraper_mapKeyForGame(g, map_dir, sizeof(map_dir), map_key, sizeof(map_key));
	const char* alias = mapAliasFor(map_dir, map_key);
	snprintf(rom->label, sizeof(rom->label), "%s", (alias && alias[0]) ? alias : g->label);
	snprintf(rom->art_png, sizeof(rom->art_png), "%s", g->art_png);
	rom->folder_game = g->folder_game;
	refreshRomArt(rom);
	return true;
}

static void refreshRomArt(ROMEntry* rom) {
	// The scraper stores a screenshot and a box art per game, under .media/<variant>/, each only when
	// ScreenScraper had it. A game with either counts as scraped, and with Generate mix on it also needs the
	// .media/mix/ mix (an old root .media/<name>.png mix doesn't count, so a re-scrape upgrades it); a mix alone
	// doesn't count (a re-scrape adds the images the menus use). A .jpg of the same name (the companion app's art)
	// counts like the .png.
	char variant[512];
	Scraper_variantPath(rom->art_png, "screenshot", variant, sizeof(variant));
	rom->has_screenshot = ROM_artExists(variant, sizeof(variant));
	Scraper_variantPath(rom->art_png, "boxart", variant, sizeof(variant));
	rom->has_boxart = ROM_artExists(variant, sizeof(variant));
	if (!rom->has_boxart) {
		Scraper_variantPath(rom->art_png, "boxart2d", variant, sizeof(variant));
		rom->has_boxart = ROM_artExists(variant, sizeof(variant));
	}
	Scraper_variantPath(rom->art_png, "mix", variant, sizeof(variant));
	rom->has_mix = ROM_artExists(variant, sizeof(variant));
	rom->has_artwork = ScraperPrefs_isComplete(&scraper_prefs, rom->has_screenshot, rom->has_boxart, rom->has_mix);
}

void scanROMs(SystemEntry* sys) {
	rom_count = 0;
	UI_listViewReset(&roms_view, 0, sys);
	Scan_walk(sys->path, scan_rom_cb, NULL);
	roms_view.count = rom_count;
	mapCacheFree(); // release the last directory's map.txt
	qsort(roms, rom_count, sizeof(ROMEntry), romCompare);
}

// Reset artwork: delete every image the scraper downloaded, i.e. the screenshot/, boxart/, boxart2d/, wheel/ and
// mix/ folders under every .media in <ROMS_PATH>, across ALL Roms folders (not just systems the scraper recognises, so
// ports, unknown tags, folder games and orphaned names go too) and nested game folders (Roms/GB/Hacks/.media). The
// root .media/*.png pictures are the user's own art (Ports, hand-made pictures) and the folder backgrounds: kept
// (Scraper_deleteAllArtwork). Returns the number of files deleted.
int deleteAllArtwork(void) {
	return Scraper_deleteAllArtwork(ROMS_PATH);
}

// ============================================
// Queue Operations
// ============================================

bool isROMQueued(const char* rom_path) {
	pthread_mutex_lock(&queue_mutex);
	bool queued = ScrapeQueue_find(&scrape_queue, rom_path) >= 0;
	pthread_mutex_unlock(&queue_mutex);
	return queued;
}

// False when the ROM isn't in the queue.
bool getROMQueueStatus(const char* rom_path, ScrapeStatus* out) {
	pthread_mutex_lock(&queue_mutex);
	int i = ScrapeQueue_find(&scrape_queue, rom_path);
	if (i >= 0)
		*out = scrape_queue.items[i].status;
	pthread_mutex_unlock(&queue_mutex);
	return i >= 0;
}

static void* scraper_thread_func(void* arg);

static void ensureThreadStarted(void) {
	if (!scraper_thread_started) {
		scraper_running = true;
		scraper_thread_started = true;
		pthread_create(&scraper_thread, NULL, scraper_thread_func, NULL);
	}
}

bool queueAddROM(ROMEntry* rom, SystemEntry* sys, bool force) {
	if (!sys->supported)
		return false;
	if (!force && rom->has_artwork)
		return false;

	ScrapeQueueItem item;
	memset(&item, 0, sizeof(item));
	snprintf(item.filename, sizeof(item.filename), "%s", rom->filename);
	snprintf(item.rom_path, sizeof(item.rom_path), "%s", rom->path);
	snprintf(item.system_name, sizeof(item.system_name), "%s", sys->name);
	snprintf(item.tag, sizeof(item.tag), "%s", sys->tag);
	snprintf(item.out_png, sizeof(item.out_png), "%s", rom->art_png);
	// Per ROM, not per system: the MD/GPGX tags cover several Sega systems.
	item.system_id = ScraperSystems_getIdForRom(sys->tag, rom->path);
	item.folder_game = rom->folder_game;

	pthread_mutex_lock(&queue_mutex);
	int added = ScrapeQueue_add(&scrape_queue, &item); // a failed item is retried
	if (added > 0) {
		queue_dirty = true;
		pthread_cond_signal(&queue_cond);
	}
	pthread_mutex_unlock(&queue_mutex);
	if (added < 0)
		LOG_error("Scraper: out of memory queueing %s\n", rom->path);
	if (added <= 0)
		return false;

	ensureThreadStarted();
	return true;
}

int queueAddAllROMs(SystemEntry* sys) {
	int added = 0;
	for (int i = 0; i < rom_count; i++) {
		if (queueAddROM(&roms[i], sys, false))
			added++;
	}
	return added;
}

int queueAddAllSystems(void) {
	int added = 0;
	// Save/restore current ROM list since scanROMs overwrites globals
	int saved_rom_count = rom_count;
	int saved_rom_selected = roms_view.selected;
	int saved_rom_scroll = roms_view.scroll;

	for (int s = 0; s < system_count; s++) {
		if (!systems[s].supported)
			continue;
		scanROMs(&systems[s]);
		for (int r = 0; r < rom_count; r++) {
			if (queueAddROM(&roms[r], &systems[s], false))
				added++;
		}
	}

	// Restore ROM list for current system if we were viewing one
	if (current_screen == SCREEN_ROMS) {
		scanROMs(&systems[systems_view.selected]);
		roms_view.selected = saved_rom_selected;
		roms_view.scroll = saved_rom_scroll;
	} else {
		rom_count = saved_rom_count;
		roms_view.selected = saved_rom_selected;
		roms_view.scroll = saved_rom_scroll;
	}

	return added;
}

void queueGetStats(int* done, int* total, int* failed) {
	pthread_mutex_lock(&queue_mutex);
	ScrapeQueue_stats(&scrape_queue, done, total, failed);
	pthread_mutex_unlock(&queue_mutex);
}

// Forget finished work (failed rows and the done count); used after Reset
// artwork, when "scraped" no longer describes what is on the card.
void queueDropFinished(void) {
	pthread_mutex_lock(&queue_mutex);
	ScrapeQueue_dropFinished(&scrape_queue);
	queue_dirty = true;
	pthread_mutex_unlock(&queue_mutex);
}

// True while any queue item is still idle or in progress (i.e. the scraper
// thread has work). Used to refuse a destructive reset mid-scrape. The worker
// marks its item SEARCHING when it claims it and always reports a terminal
// result by rom_path, so this clears once the queue drains.
bool queueIsBusy(void) {
	pthread_mutex_lock(&queue_mutex);
	bool busy = ScrapeQueue_isBusy(&scrape_queue);
	pthread_mutex_unlock(&queue_mutex);
	return busy;
}

// ============================================
// Background Scraper Thread
// ============================================

// userdata is the worker's own copy of the item; the queue row is found again
// by rom_path, since finished rows leave the list and move the ones behind
static void scrape_status_cb(const char* stage, void* userdata) {
	const ScrapeQueueItem* item = (const ScrapeQueueItem*)userdata;
	ScrapeStatus s = SCRAPE_STATUS_SEARCHING;
	if (strcmp(stage, "downloading") == 0)
		s = SCRAPE_STATUS_DOWNLOADING;
	else if (strcmp(stage, "saving") == 0)
		s = SCRAPE_STATUS_SAVING;
	else if (strcmp(stage, "compositing") == 0)
		s = SCRAPE_STATUS_COMPOSITING;
	pthread_mutex_lock(&queue_mutex);
	ScrapeQueue_setStatus(&scrape_queue, item->rom_path, s);
	queue_dirty = true;
	pthread_mutex_unlock(&queue_mutex);
}

// Done rows leave the queue, so the ROM list reads a scraped game's state
// from its art again: re-check the rows the worker finished since last time.
void refreshFinishedRoms(void) {
	for (;;) {
		pthread_mutex_lock(&queue_mutex);
		char* path = ScrapeQueue_popFinished(&scrape_queue);
		pthread_mutex_unlock(&queue_mutex);
		if (!path)
			break;
		for (int i = 0; i < rom_count; i++) {
			if (strcmp(roms[i].path, path) == 0) {
				refreshRomArt(&roms[i]);
				break;
			}
		}
		free(path);
	}
}

static void scrapeOneQueueItem(const ScrapeQueueItem* item) {
	ScrapeResult r = scrapeOne(item->filename, item->rom_path, item->tag, item->system_id,
							   item->folder_game, item->out_png, scrape_status_cb, (void*)item);

	pthread_mutex_lock(&queue_mutex);
	ScrapeQueue_finish(&scrape_queue, item->rom_path,
					   (r == SCRAPE_RESULT_OK)		   ? SCRAPE_STATUS_DONE
					   : (r == SCRAPE_RESULT_NOTFOUND) ? SCRAPE_STATUS_NOT_FOUND
													   : SCRAPE_STATUS_ERROR);
	queue_dirty = true;
	pthread_mutex_unlock(&queue_mutex);
}

static void* scraper_thread_func(void* arg) {
	(void)arg;
	for (;;) {
		// Claim the next IDLE item: a copy, so nothing here points into the
		// queue while the scrape runs unlocked
		ScrapeQueueItem item;
		pthread_mutex_lock(&queue_mutex);
		while (scraper_running && !ScrapeQueue_takeNext(&scrape_queue, &item))
			pthread_cond_wait(&queue_cond, &queue_mutex);
		bool stop = !scraper_running;
		queue_dirty = true;
		pthread_mutex_unlock(&queue_mutex);
		if (stop)
			return NULL;

		scrapeOneQueueItem(&item);
	}
}
