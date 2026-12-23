#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <unistd.h>
#include <stdbool.h>
#include <sys/stat.h>
#include <pthread.h>

#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "ui_confirmdialog.h"
#include "ui_emptystate.h"
#include "ui_loadingoverlay.h"
#include "ui_menubar.h"
#include "ui_modal.h"
#include "ui_progressmodal.h"
#include "ui_splash.h"
#include "ui_quitrequest.h"
#include "ui_list.h"
#include "ui_list_layout.h"
#include "ui_listview.h"
#include "utils.h"
#include "file_ops.h"
#include "map_alias.h"

#include "scraper_api.h"
#include "scraper_creds.h"
#include "scraper_libretro.h"
#include "scraper_names.h"
#include "scraper_sources.h"
#include "scraper_systems.h"
#include "scraper_core.h"
#include "scraper_fetch.h"
#include "ui_keyboard.h"
#include "scraper_scan.h"
#include "scraper_optimize.h"
#include "scraper_prefs.h"
#include "scrape_queue.h"
#include "ui_settings_menu.h" // the Settings page: the Settings app's rows (../settings)

// ============================================
// Constants
// ============================================

#define MAX_SYSTEMS 128


// ============================================
// User Credentials (.userdata/shared/scraper.env)
// ============================================

static ScraperCreds creds;

static void loadCredentials(void) {
	ScraperCreds_load(&creds);
	ScraperAPI_setUserCredentials(creds.ss_user, creds.ss_pass);
	ScraperSources_setSgdbKey(creds.sgdb_key);
}

static void saveCredentials(void) {
	ScraperCreds_save(&creds);
	ScraperAPI_setUserCredentials(creds.ss_user, creds.ss_pass);
	ScraperSources_setSgdbKey(creds.sgdb_key);
}

// ============================================
// Data Structures
// ============================================

typedef struct {
	char name[256];	   // Display name (e.g. "Game Boy Advance")
	char tag[64];	   // Tag extracted from folder (e.g. "GBA")
	char path[512];	   // Full path to ROM directory
	int system_id;	   // ScreenScraper system ID
	int rom_count;	   // Total ROMs
	int scraped_count; // ROMs with existing artwork
	bool supported;	   // tag known to ScreenScraper (system_id >= 0)
} SystemEntry;

typedef struct {
	char filename[256];	 // ROM filename (basename; folder games: the .cue/.m3u)
	char path[512];		 // Full path to ROM file
	char label[256];	 // Display name, relative to the system folder
	char art_png[512];	 // .media/<name>.png (nextui ROM_mediaArtPath): the base the variant paths derive from
	bool folder_game;	 // true for <dir>/<name>/<name>.cue|.m3u folder games
	bool has_artwork;	 // scraped per ScraperPrefs_isComplete: a screenshot or box art, plus the mix when it is on
	bool has_screenshot; // Whether the .media/screenshot/ variant exists
	bool has_boxart;	 // Whether .media/boxart/ or .media/boxart2d/ exists
	bool has_mix;		 // Whether the .media/mix/ mix exists
} ROMEntry;

typedef enum {
	SCREEN_MAIN_MENU,
	SCREEN_SYSTEMS,
	SCREEN_ROMS,
	SCREEN_PROGRESS,
} ScreenState;

// ============================================
// Scrape Queue (scrape_queue.c; every access holds queue_mutex)
// ============================================

static ScrapeQueue scrape_queue;
static pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t queue_cond = PTHREAD_COND_INITIALIZER; // an item was queued, or the worker must stop
static pthread_t scraper_thread;
static volatile bool scraper_running = false;
static volatile bool scraper_thread_started = false;
static volatile bool queue_dirty = false;

// ============================================
// Global State
// ============================================

static SDL_Surface* screen;
static ScreenState current_screen = SCREEN_MAIN_MENU;

static SystemEntry systems[MAX_SYSTEMS];
static int system_count = 0;
static ListView systems_view;
static char systems_badge_buf[64];
static char systems_label_buf[340]; // "<name> (<tag>)" for the current row

// grows as a system is scanned (no fixed cap: big arcade sets have thousands)
static ROMEntry* roms = NULL;
static int roms_cap = 0;
static int rom_count = 0;
static ListView roms_view;

static ListView progress_view;


// Settings screen user info cache
static ScraperUserInfo cached_user_info = {0};
static bool user_info_fetched = false;

// Download preferences (Settings rows); also decide when a game counts as scraped.
static ScraperPrefs scraper_prefs;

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

static void scanSystems(void) {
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

static void scanROMs(SystemEntry* sys) {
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
static int deleteAllArtwork(void) {
	return Scraper_deleteAllArtwork(ROMS_PATH);
}

// ============================================
// Queue Operations
// ============================================

static bool isROMQueued(const char* rom_path) {
	pthread_mutex_lock(&queue_mutex);
	bool queued = ScrapeQueue_find(&scrape_queue, rom_path) >= 0;
	pthread_mutex_unlock(&queue_mutex);
	return queued;
}

// False when the ROM isn't in the queue.
static bool getROMQueueStatus(const char* rom_path, ScrapeStatus* out) {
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

static bool queueAddROM(ROMEntry* rom, SystemEntry* sys, bool force) {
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

static int queueAddAllROMs(SystemEntry* sys) {
	int added = 0;
	for (int i = 0; i < rom_count; i++) {
		if (queueAddROM(&roms[i], sys, false))
			added++;
	}
	return added;
}

static int queueAddAllSystems(void) {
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

static void queueGetStats(int* done, int* total, int* failed) {
	pthread_mutex_lock(&queue_mutex);
	ScrapeQueue_stats(&scrape_queue, done, total, failed);
	pthread_mutex_unlock(&queue_mutex);
}

// Forget finished work (failed rows and the done count); used after Reset
// artwork, when "scraped" no longer describes what is on the card.
static void queueDropFinished(void) {
	pthread_mutex_lock(&queue_mutex);
	ScrapeQueue_dropFinished(&scrape_queue);
	queue_dirty = true;
	pthread_mutex_unlock(&queue_mutex);
}

// True while any queue item is still idle or in progress (i.e. the scraper
// thread has work). Used to refuse a destructive reset mid-scrape. The worker
// marks its item SEARCHING when it claims it and always reports a terminal
// result by rom_path, so this clears once the queue drains.
static bool queueIsBusy(void) {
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
static void refreshFinishedRoms(void) {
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

// ============================================
// Status Text Helpers
// ============================================

static const char* scrapeStatusText(ScrapeStatus status) {
	switch (status) {
	case SCRAPE_STATUS_IDLE:
		return "Queued";
	case SCRAPE_STATUS_SEARCHING:
		return "Searching...";
	case SCRAPE_STATUS_DOWNLOADING:
		return "Downloading...";
	case SCRAPE_STATUS_SAVING:
		return "Saving...";
	case SCRAPE_STATUS_COMPOSITING:
		return "Building mix...";
	case SCRAPE_STATUS_DONE:
		return "Done";
	case SCRAPE_STATUS_NOT_FOUND:
		return "Not Found";
	case SCRAPE_STATUS_ERROR:
		return "Error";
	}
	return "";
}

static const char* romStatusLabel(ROMEntry* rom) {
	ScrapeStatus status;
	bool queued = getROMQueueStatus(rom->path, &status);
	if (rom->has_artwork && (!queued || ScrapeQueue_isTerminal(status))) {
		// Complete only when both stored images are present; otherwise name the missing one, so it is clear
		// what a re-scrape would add.
		if (rom->has_screenshot && rom->has_boxart)
			return "Done";
		if (!rom->has_screenshot)
			return "No screenshot";
		return "No box art";
	}
	return queued ? scrapeStatusText(status) : NULL;
}

// ============================================
// SCREEN_MAIN_MENU
// ============================================

static ListView main_menu_view;
static const char* main_menu_items[] = {"Library", "Progress", "Optimize images", "Settings"};
#define MAIN_MENU_COUNT ((int)(sizeof(main_menu_items) / sizeof(main_menu_items[0])))
static char progress_badge_buf[32];

static void main_menu_get_row(void* ctx, int i, bool selected,
							  ListViewRow* out) {
	(void)ctx;
	(void)selected;
	out->label = main_menu_items[i];
	if (i == 1) {
		int done, total, failed;
		queueGetStats(&done, &total, &failed);
		if (total > 0) {
			snprintf(progress_badge_buf, sizeof(progress_badge_buf), "%d/%d",
					 done, total);
			out->annotation = progress_badge_buf;
		}
	}
}

static void renderMainMenu(void) {
	GFX_clear(screen);
	ListView* v = &main_menu_view;
	v->title = "Artwork Manager";
	v->font = font.large;
	v->count = MAIN_MENU_COUNT;
	v->get_row = main_menu_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)main_menu_items;
	v->hint_pairs = (char*[]){"B", "EXIT", "A", "OPEN", NULL};
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// SCREEN_SYSTEMS (full-mode ListView; in-pill %d/%d badge)
// ============================================

static void systems_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	(void)selected;
	SystemEntry* sys = &systems[i];
	// Show "Game Boy (GB)": the display name (sort prefix already stripped in
	// Scraper_extractDisplayName) with the emulator tag kept, so the console is
	// identifiable without the numeric sort prefix.
	if (sys->tag[0])
		snprintf(systems_label_buf, sizeof(systems_label_buf), "%s (%s)",
				 sys->name, sys->tag);
	else
		snprintf(systems_label_buf, sizeof(systems_label_buf), "%s", sys->name);
	out->label = systems_label_buf;
	if (sys->supported)
		snprintf(systems_badge_buf, sizeof(systems_badge_buf), "%d/%d",
				 sys->scraped_count, sys->rom_count);
	else
		snprintf(systems_badge_buf, sizeof(systems_badge_buf), "Unsupported");
	out->badge = systems_badge_buf;
}

static void renderSystemList(void) {
	GFX_clear(screen);
	// Function-scope arrays: hint_pairs must outlive the UI_listViewRender
	// call below, so a branch-scoped compound literal would be UB (see
	// ui_listview.h).
	char* hints_full[] = {"B", "BACK", "Y", "QUEUE ALL", "A", "OPEN", NULL};
	char* hints_empty[] = {"B", "BACK", NULL};
	ListView* v = &systems_view;
	v->title = "Artwork Manager | Library";
	v->font = font.large;
	v->count = system_count;
	v->get_row = systems_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)systems;
	v->empty_title = "No systems found";
	v->empty_subtitle = "Add ROMs to your SD card";
	if (system_count > 0)
		v->hint_pairs = hints_full;
	else
		v->hint_pairs = hints_empty;
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// SCREEN_ROMS
// ============================================

// A row's status is a walk through the queue; the list asks only for the rows it draws.
static void roms_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	(void)selected;
	out->label = roms[i].label;
	out->annotation = romStatusLabel(&roms[i]);
}

static void renderROMList(void) {
	GFX_clear(screen);

	SystemEntry* sys = &systems[systems_view.selected];
	UI_renderMenuBarPage(screen, "Artwork Manager", sys->name);

	// Function-scope arrays: hint_pairs must outlive the UI_listViewRender call (see ui_listview.h).
	char* hints_full[] = {"B", "BACK", "Y", "QUEUE ALL", "A", "QUEUE", NULL};
	char* hints_empty[] = {"B", "BACK", NULL};
	ListView* v = &roms_view;
	v->title = NULL; // the bar above names the system
	v->font = font.large;
	v->count = rom_count;
	v->get_row = roms_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)sys;
	v->empty_title = "No ROMs found";
	v->hint_pairs = rom_count > 0 ? hints_full : hints_empty;
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// SCREEN_PROGRESS
// ============================================

// The queue's rows as they stood when the frame was drawn (copied under the queue's lock)
typedef struct {
	char filename[256];
	char sys_name[128];
	const char* status;
} ProgressRow;
static ProgressRow* progress_rows = NULL;
static int progress_rows_cap = 0;
static int progress_rows_n = 0;
static char progress_annotation_buf[192];

// The selected row names its system before its status; the others show the status alone.
static void progress_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	if (i < 0 || i >= progress_rows_n) {
		out->label = "";
		return;
	}
	const ProgressRow* r = &progress_rows[i];
	out->label = r->filename;
	if (selected && r->sys_name[0]) {
		snprintf(progress_annotation_buf, sizeof(progress_annotation_buf), "%s - %s", r->sys_name, r->status);
		out->annotation = progress_annotation_buf;
	} else {
		out->annotation = r->status;
	}
}

static void renderProgress(void) {
	GFX_clear(screen);

	// Done rows leave the queue on their own (only the done count stays), so
	// the list holds what is waiting, in progress or failed
	pthread_mutex_lock(&queue_mutex);
	int count = scrape_queue.count;
	int done = 0, total = 0, failed = 0;
	ScrapeQueue_stats(&scrape_queue, &done, &total, &failed);

	if (count == 0) {
		pthread_mutex_unlock(&queue_mutex);
		progress_rows_n = 0;
		UI_listViewReset(&progress_view, 0, &scrape_queue);
		UI_renderMenuBar(screen, "Artwork Manager | Progress");
		char sub[64];
		if (done > 0)
			snprintf(sub, sizeof(sub), "%d scraped", done);
		UI_renderEmptyState(screen, "Queue is empty",
							done > 0 ? sub : "Add ROMs from Library", NULL);
		GFX_flip(screen);
		return;
	}

	// Kept between frames and grown with the queue
	if (count > progress_rows_cap) {
		ProgressRow* grown = realloc(progress_rows, (size_t)count * sizeof(ProgressRow));
		if (!grown) {
			pthread_mutex_unlock(&queue_mutex);
			GFX_flip(screen);
			return;
		}
		progress_rows = grown;
		progress_rows_cap = count;
	}
	for (int i = 0; i < count; i++) {
		const ScrapeQueueItem* q = &scrape_queue.items[i];
		char* base = removeExtension(q->filename);
		snprintf(progress_rows[i].filename, sizeof(progress_rows[i].filename), "%s", base ? base : q->filename);
		if (base)
			free(base);
		snprintf(progress_rows[i].sys_name, sizeof(progress_rows[i].sys_name), "%s", q->system_name);
		progress_rows[i].status = scrapeStatusText(q->status);
	}
	progress_rows_n = count;
	pthread_mutex_unlock(&queue_mutex);

	// the counts ride in the page's name: "Artwork Manager | Progress 3 / 10"
	char page[96];
	if (failed > 0)
		snprintf(page, sizeof(page), "Progress %d / %d, %d failed", done, total, failed);
	else
		snprintf(page, sizeof(page), "Progress %d / %d", done, total);
	UI_renderMenuBarPage(screen, "Artwork Manager", page);

	char* hints[] = {"B", "BACK", NULL};
	ListView* v = &progress_view;
	v->title = NULL;
	v->font = font.large;
	v->count = count;
	v->get_row = progress_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)&scrape_queue;
	v->hint_pairs = hints;
	// rows vanish as they finish: keep the cursor on the list
	if (v->selected >= count)
		v->selected = count - 1;
	if (v->scroll >= count)
		v->scroll = count - 1;
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// Action Helpers
// ============================================

// Fetch and cache ScreenScraper account info when online.
static void fetchUserInfoIfOnline(void) {
	if (ScraperAPI_isOnline()) {
		UI_renderLoadingOverlay(screen, "Loading", "Fetching account info...");
		GFX_flip(screen);
		cached_user_info = ScraperAPI_fetchUserInfo();
		user_info_fetched = true;
	}
}

typedef struct {
	const char* title;
	const char* subtitle;
	SDL_Surface* page; // the page under the overlay (NULL if it could not be copied)
} NoticeCtx;

static void notice_render(SDL_Surface* dst, void* vctx) {
	NoticeCtx* ctx = vctx;
	// the overlay is translucent: from the clean page each time, or a redraw (a wake) would darken it again
	if (ctx->page)
		SDL_BlitSurface(ctx->page, NULL, dst, NULL);
	UI_renderLoadingOverlay(dst, ctx->title, ctx->subtitle);
}

static int notice_handle(void* vctx) {
	(void)vctx;
	return UI_MODAL_CONTINUE; // held for its time: no button closes it
}

// An overlay over the page on screen for hold_ms, with the power button and sleep alive.
static void showNotice(const char* title, const char* subtitle, uint32_t hold_ms) {
	NoticeCtx ctx = {title, subtitle, SDL_ConvertSurface(screen, screen->format, 0)};
	if (ctx.page)
		SDL_SetSurfaceBlendMode(ctx.page, SDL_BLENDMODE_NONE);
	UI_ModalOpts opts = {
		.screen = screen,
		.render = notice_render,
		.handle = notice_handle,
		.ctx = &ctx,
		.quit_flag = &app_quit,
		.timeout_ms = hold_ms,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);
	if (ctx.page)
		SDL_FreeSurface(ctx.page);
}

// Show the "no network" overlay for a fixed dwell.
static void showNoNetworkOverlay(void) {
	showNotice("No Network", "Connect to WiFi first", 1500);
}

// Report how many ROMs were queued (or that nothing needed queuing).
static void reportQueued(int added) {
	if (added > 0) {
		char msg[64];
		snprintf(msg, sizeof(msg), "Queued %d ROMs", added);
		showNotice("Queued", msg, 1000);
	} else {
		showNotice("Nothing to queue", "All ROMs already queued or scraped", 1000);
	}
}

// Confirm-and-delete all downloaded artwork. Refuses while the scrape queue is
// still working; on confirm, deletes the .media variant folders' PNGs (the root
// .media pictures are the user's own and stay), drops stale "Done" rows,
// and refreshes the cached system/ROM counts so the UI reflects the reset.
static void resetArtworkFlow(void) {
	if (queueIsBusy()) {
		showNotice("Scrape in progress", "Wait for the queue to finish", 1500);
		return;
	}

	if (!UI_confirmModal(screen, "Reset artwork?",
						 "Deletes downloaded images only",
						 &app_quit, false, true))
		return;

	int deleted = deleteAllArtwork();
	queueDropFinished(); // the done count and failures describe art that is gone
	scanSystems();		 // refresh scraped_count badges
	// Reset the loaded ROM list's has_artwork flags too, if one is in memory.
	if (rom_count > 0 && systems_view.selected < system_count)
		scanROMs(&systems[systems_view.selected]);

	char msg[64];
	snprintf(msg, sizeof(msg), "Deleted %d files", deleted);
	showNotice("Reset complete", msg, 1000);
}

// ---- Optimize images ------------------------------------------------------
// Rewrites the downloaded screenshots, box art and 2D box art already on the card as
// 256-colour PNGs (scraper_optimize.c; the root .media pictures are left alone)
// on a worker thread, one file at a time, while UI_runProgressLoop draws the
// progress page; B asks the worker to stop after the file in hand (each file is
// replaced by a tmp + rename, so a stop never leaves one half-written).

typedef struct {
	OptimizeList list;
	volatile int index; // file the worker is on
	volatile bool cancel, done;
	int optimized, already, no_gain, failed;
	long long saved;
} OptimizeJob;

static OptimizeJob optimize_job;

static void* optimize_thread_func(void* arg) {
	OptimizeJob* job = arg;
	for (int i = 0; i < job->list.count && !job->cancel; i++) {
		job->index = i;
		long long saved = 0;
		switch (Optimize_file(job->list.paths[i], &saved)) {
		case OPTIMIZE_DONE:
			job->optimized++;
			job->saved += saved;
			break;
		case OPTIMIZE_ALREADY:
			job->already++;
			break;
		case OPTIMIZE_NO_GAIN:
			job->no_gain++;
			break;
		case OPTIMIZE_FAILED:
			job->failed++;
			break;
		}
	}
	job->done = true;
	return NULL;
}

// The system a path belongs to, as the Library names it: the Roms folder name
// with its tag and sort prefix dropped ("1) Game Boy (GB)" -> "Game Boy").
static void optimizeSystemName(const char* path, char* out, int out_size) {
	out[0] = '\0';
	size_t root_len = strlen(ROMS_PATH);
	if (strncmp(path, ROMS_PATH "/", root_len + 1) != 0)
		return;
	const char* folder = path + root_len + 1;
	const char* slash = strchr(folder, '/');
	char dirname[256];
	snprintf(dirname, sizeof(dirname), "%.*s", slash ? (int)(slash - folder) : (int)strlen(folder), folder);
	Scraper_extractDisplayName(dirname, out, out_size);
}

static bool optimize_poll(void* ctx, UIProgressFrame* f) {
	OptimizeJob* job = ctx;
	static char status[300], detail[64]; // read after the return
	if (job->done)
		return true;
	if (app_quit)
		job->cancel = true;

	int total = job->list.count;
	int i = job->index;
	char system[256] = "";
	if (i >= 0 && i < total)
		optimizeSystemName(job->list.paths[i], system, sizeof(system));
	if (job->cancel)
		snprintf(status, sizeof(status), "Stopping...");
	else if (system[0])
		snprintf(status, sizeof(status), "Optimizing %s", system);
	else
		snprintf(status, sizeof(status), "Optimizing images");
	snprintf(detail, sizeof(detail), "%d of %d", i + 1, total);

	f->tool = "Artwork Manager | Optimize images";
	f->status = status;
	f->detail = detail;
	f->progress = total > 0 ? i * 100 / total : 0;
	f->cancellable = !job->cancel;
	return false;
}

static void optimize_cancel(void* ctx) {
	((OptimizeJob*)ctx)->cancel = true;
}

// Confirm, then convert every art PNG under Roms. Refuses while the scrape
// queue is working (the scraper thread writes art into the same folders).
static void optimizeImagesFlow(void) {
	if (queueIsBusy()) {
		showNotice("Scrape in progress", "Wait for the queue to finish", 1500);
		return;
	}

	if (!UI_confirmModal(screen, "Optimize images?",
						 "Shrinks the art files on the card to 256 colours. They look the same "
						 "on screen and take far less space. This can't be undone.",
						 &app_quit, false, true))
		return;

	UI_renderLoadingOverlay(screen, "Optimize images", "Finding art files...");
	GFX_flip(screen);

	OptimizeJob* job = &optimize_job;
	memset(job, 0, sizeof(*job));
	if (!Optimize_collect(ROMS_PATH, &job->list)) {
		showNotice("Optimize images", "Out of memory", 1500);
		return;
	}
	if (job->list.count == 0) {
		showNotice("Nothing to optimize", "No art files found", 1500);
		return;
	}

	pthread_t thread;
	if (pthread_create(&thread, NULL, optimize_thread_func, job) != 0) {
		Optimize_freeList(&job->list);
		showNotice("Optimize images", "Could not start", 1500);
		return;
	}

	// a long job: don't let the device doze off while it runs
	PWR_disableAutosleep();
	UI_runProgressLoop(screen, optimize_poll, optimize_cancel, job, NULL);
	pthread_join(thread, NULL);
	PWR_enableAutosleep();
	bool cancelled = job->cancel;
	Optimize_freeList(&job->list);
	if (app_quit)
		return;

	char summary[256];
	int skipped = job->already + job->no_gain;
	int n = snprintf(summary, sizeof(summary), "Optimized %d %s, saved %.1f MB. Skipped %d (already optimized or no smaller).",
					 job->optimized, job->optimized == 1 ? "file" : "files",
					 job->saved / (1024.0 * 1024.0), skipped);
	if (job->failed > 0 && n > 0 && n < (int)sizeof(summary))
		snprintf(summary + n, sizeof(summary) - n, " %d could not be read.", job->failed);
	UI_confirmModalHints(screen, cancelled ? "Optimize stopped" : "Optimize complete", summary,
						 (char*[]){"A", "OK", NULL}, &app_quit, false, true);
}

// ============================================
// Main
// ============================================

// scraper.elf --scan: print the Library exactly as the GUI would list it
// (system, tag, support, art/total) and every game it would queue. Headless,
// no video; for bug reports and device tests.
static int run_headless_scan(void) {
	ScraperPrefs_load(&scraper_prefs);
	scanSystems();
	for (int i = 0; i < system_count; i++) {
		SystemEntry* sys = &systems[i];
		printf("system\t%s\t(%s)\t%s\t%d/%d\n", sys->name, sys->tag,
			   sys->supported ? "supported" : "unsupported",
			   sys->scraped_count, sys->rom_count);
		if (!sys->supported)
			continue;
		scanROMs(sys);
		for (int r = 0; r < rom_count; r++) {
			// Trailing column reports variant completeness: the same
			// wording the game list shows, or "-" when nothing is scraped yet.
			const char* completeness = romStatusLabel(&roms[r]);
			printf("game\t%s\t%s\t%s\t%s\t%s\n", sys->tag, roms[r].label,
				   roms[r].has_artwork ? "art" : "none", roms[r].path,
				   completeness ? completeness : "-");
		}
	}
	return 0;
}

// ============================================
// Settings: the Settings app's rows and page engine (settings_menu), as the RetroAchievements tool's Settings
// ============================================

static SettingsPage am_settings_page;
static SettingItem am_settings_items[24];
static SettingItem* am_wheel_item;
static SettingItem* am_sgdb_items[4];	 // Square, Landscape, Portrait, Hero: switchable when SGDB key set
static SettingItem* am_account_items[3]; // Requests today, Max requests, Logout: while logged in
static SettingItem* am_sgdb_remove_item; // Remove API key: while SGDB key is set
static const char* am_on_off_labels[] = {"Off", "On"};
static int am_on_off_values[] = {0, 1};

#define AM_WHEEL_DESC "Also download the game's logo (wheel)"
#define AM_WHEEL_MIX_DESC "Needed by Generate mix"
#define AM_NEEDS_SGDB_DESC "Needs a SteamGridDB API key"

static const char* am_sgdb_descs[4] = {
	"Square art for Grid and Square Carousel (SteamGridDB)",
	"Wide art for Landscape Grid and Carousel (SteamGridDB)",
	"Vertical cover art for Portrait Carousel (SteamGridDB)",
	"Banner art for full-screen backgrounds (SteamGridDB)",
};

static bool am_logged_in(void) {
	return creds.ss_user[0] && creds.ss_pass[0];
}

static bool am_has_sgdb_key(void) {
	return creds.sgdb_key[0] != '\0';
}

// The rows that follow the state: Wheel stays on (a value, not a switch) while Generate mix needs it; SteamGridDB art
// toggles are static "Needs key" until a SteamGridDB API key is set; account rows follow login/key state.
static void am_sync_rows(void) {
	if (am_wheel_item) {
		bool locked = scraper_prefs.mix;
		am_wheel_item->type = locked ? ITEM_STATIC : ITEM_CYCLE;
		am_wheel_item->desc = locked ? AM_WHEEL_MIX_DESC : AM_WHEEL_DESC;
	}
	bool has_sgdb = am_has_sgdb_key();
	for (int i = 0; i < 4; i++) {
		if (am_sgdb_items[i]) {
			am_sgdb_items[i]->type = has_sgdb ? ITEM_CYCLE : ITEM_STATIC;
			am_sgdb_items[i]->desc = has_sgdb ? am_sgdb_descs[i] : AM_NEEDS_SGDB_DESC;
		}
	}
	for (int i = 0; i < 3; i++)
		if (am_account_items[i])
			am_account_items[i]->visible = am_logged_in() ? 1 : 0;
	if (am_sgdb_remove_item)
		am_sgdb_remove_item->visible = has_sgdb ? 1 : 0;
	for (int i = 0; i < am_settings_page.item_count; i++)
		settings_item_sync(&am_settings_page.items[i]);
	settings_page_settle(&am_settings_page);
}

static int am_get_box2d(void) {
	return scraper_prefs.box2d ? 1 : 0;
}
static void am_set_box2d(int v) {
	scraper_prefs.box2d = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_wheel(void) {
	return ScraperPrefs_wantWheel(&scraper_prefs) ? 1 : 0;
}
static void am_set_wheel(int v) {
	scraper_prefs.wheel = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static const char* am_wheel_locked_display(void) {
	return "On";
}
static int am_get_mix(void) {
	return scraper_prefs.mix ? 1 : 0;
}
static void am_set_mix(int v) {
	scraper_prefs.mix = v != 0;
	ScraperPrefs_save(&scraper_prefs);
	am_sync_rows();
}
static int am_get_square(void) {
	return scraper_prefs.square ? 1 : 0;
}
static void am_set_square(int v) {
	scraper_prefs.square = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_landscape(void) {
	return scraper_prefs.landscape ? 1 : 0;
}
static void am_set_landscape(int v) {
	scraper_prefs.landscape = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_portrait(void) {
	return scraper_prefs.portrait ? 1 : 0;
}
static void am_set_portrait(int v) {
	scraper_prefs.portrait = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_hero(void) {
	return scraper_prefs.hero ? 1 : 0;
}
static void am_set_hero(int v) {
	scraper_prefs.hero = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static int am_get_browse(void) {
	return scraper_prefs.browse_fetch ? 1 : 0;
}
static void am_set_browse(int v) {
	scraper_prefs.browse_fetch = v != 0;
	ScraperPrefs_save(&scraper_prefs);
}
static const char* am_needs_key_display(void) {
	return "Needs key";
}
static const char* am_always_display(void) {
	return "Always";
}

// A credential from the keyboard: saved to scraper.env, the account's numbers fetched again once both are set
static void am_credential_set(char* field, size_t size, const char* text) {
	snprintf(field, size, "%s", text ? text : "");
	saveCredentials();
	user_info_fetched = false;
	if (am_logged_in())
		fetchUserInfoIfOnline();
	am_sync_rows();
}
static const char* am_username_display(void) {
	return creds.ss_user[0] ? creds.ss_user : "Not set";
}
static void am_username_set(const char* text) {
	am_credential_set(creds.ss_user, sizeof(creds.ss_user), text);
}
static const char* am_password_display(void) {
	return creds.ss_pass[0] ? "********" : "Not set";
}
static void am_password_set(const char* text) {
	am_credential_set(creds.ss_pass, sizeof(creds.ss_pass), text);
}
static const char* am_sgdb_key_display(void) {
	static char buf[24];
	size_t len = strlen(creds.sgdb_key);
	if (len == 0)
		return "Not set";
	if (len > 4) {
		snprintf(buf, sizeof(buf), "****%s", creds.sgdb_key + len - 4);
		return buf;
	}
	return "Set";
}
static void am_sgdb_key_set(const char* text) {
	if (!text)
		return;
	// Trim surrounding whitespace
	while (*text == ' ' || *text == '\t')
		text++;
	char clean[sizeof(creds.sgdb_key)];
	snprintf(clean, sizeof(clean), "%s", text);
	size_t len = strlen(clean);
	while (len > 0 && (clean[len - 1] == ' ' || clean[len - 1] == '\t' ||
					   clean[len - 1] == '\r' || clean[len - 1] == '\n'))
		clean[--len] = '\0';

	if (len == 0) {
		creds.sgdb_key[0] = '\0';
		saveCredentials();
		am_sync_rows();
		return;
	}

	if (ScraperAPI_isOnline()) {
		UI_renderLoadingOverlay(screen, "SteamGridDB", "Checking API key...");
		GFX_flip(screen);
		SgdbKeyResult r = ScraperSources_checkSgdbKey(clean);
		if (r == SGDB_KEY_BAD) {
			showNotice("Invalid key", "SteamGridDB refused this API key", 1500);
			return;
		}
		snprintf(creds.sgdb_key, sizeof(creds.sgdb_key), "%s", clean);
		saveCredentials();
		showNotice("SteamGridDB",
				   r == SGDB_KEY_OK ? "API key verified and saved"
									: "API key saved (could not verify now)",
				   1000);
	} else {
		snprintf(creds.sgdb_key, sizeof(creds.sgdb_key), "%s", clean);
		saveCredentials();
		showNotice("SteamGridDB", "API key saved", 800);
	}
	am_sync_rows();
}
static void am_sgdb_remove(void) {
	creds.sgdb_key[0] = '\0';
	saveCredentials();
	am_sync_rows();
}
static const char* am_requests_display(void) {
	static char buf[32];
	if (user_info_fetched && cached_user_info.valid)
		snprintf(buf, sizeof(buf), "%d", cached_user_info.requests_today);
	else
		snprintf(buf, sizeof(buf), "—");
	return buf;
}
static const char* am_max_requests_display(void) {
	static char buf[32];
	if (user_info_fetched && cached_user_info.valid)
		snprintf(buf, sizeof(buf), "%d", cached_user_info.max_requests_per_day);
	else
		snprintf(buf, sizeof(buf), "—");
	return buf;
}
static void am_reset_artwork(void) {
	resetArtworkFlow();
}
static void am_logout(void) {
	creds.ss_user[0] = '\0';
	creds.ss_pass[0] = '\0';
	saveCredentials();
	user_info_fetched = false;
	cached_user_info = (ScraperUserInfo){0};
	am_sync_rows(); // the account's rows go; the cursor settles on a row still shown
}

static void am_build_settings_page(void) {
	int idx = 0;
	SettingItem* it = am_settings_items;
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("Downloads");
	it[idx++] = (SettingItem)ITEM_STATIC_INIT("3D box art", "Always downloaded", am_always_display);
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("2D box art", "Also download the flat 2D box art", am_on_off_labels, 2,
											 am_on_off_values, am_get_box2d, am_set_box2d, NULL);
	am_wheel_item = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Wheel", AM_WHEEL_DESC, am_on_off_labels, 2, am_on_off_values,
											 am_get_wheel, am_set_wheel, NULL);
	am_wheel_item->get_display = am_wheel_locked_display; // its value while locked on (ITEM_STATIC)
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Generate mix",
		"Build a screenshot + box art + wheel picture on the device for the List layout. Scraping takes longer and uses "
		"more storage",
		am_on_off_labels, 2, am_on_off_values, am_get_mix, am_set_mix, NULL);
	it[idx - 1].desc_short = "One combined picture for the List layout.";

	am_sgdb_items[0] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Square art", am_sgdb_descs[0], am_on_off_labels, 2,
											 am_on_off_values, am_get_square, am_set_square, NULL);
	am_sgdb_items[0]->get_display = am_needs_key_display;

	am_sgdb_items[1] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Landscape art", am_sgdb_descs[1], am_on_off_labels, 2,
											 am_on_off_values, am_get_landscape, am_set_landscape, NULL);
	am_sgdb_items[1]->get_display = am_needs_key_display;

	am_sgdb_items[2] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Portrait art", am_sgdb_descs[2], am_on_off_labels, 2,
											 am_on_off_values, am_get_portrait, am_set_portrait, NULL);
	am_sgdb_items[2]->get_display = am_needs_key_display;

	am_sgdb_items[3] = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Hero art", am_sgdb_descs[3], am_on_off_labels, 2,
											 am_on_off_values, am_get_hero, am_set_hero, NULL);
	am_sgdb_items[3]->get_display = am_needs_key_display;

	it[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Fetch while browsing",
		"Automatically download needed art and details for the highlighted game and its neighbors when idle on WiFi",
		am_on_off_labels, 2, am_on_off_values, am_get_browse, am_set_browse, NULL);
	it[idx - 1].desc_short = "Auto-fetch needed art while browsing on WiFi.";

	it[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset artwork", "Delete every image the scraper downloaded (your own .media pictures are kept)",
		am_reset_artwork);
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("ScreenScraper account");
	it[idx++] = (SettingItem)ITEM_TEXT_INPUT_INIT(
		"Username", "ScreenScraper username (or edit .userdata/shared/scraper.env)", am_username_display,
		am_username_set);
	it[idx++] = (SettingItem)ITEM_TEXT_INPUT_INIT(
		"Password", "ScreenScraper password (or edit .userdata/shared/scraper.env)", am_password_display,
		am_password_set);
	am_account_items[0] = &it[idx];
	it[idx++] = (SettingItem)ITEM_STATIC_INIT("Requests today", "API requests used today", am_requests_display);
	am_account_items[1] = &it[idx];
	it[idx++] = (SettingItem)ITEM_STATIC_INIT("Max requests", "Daily request limit", am_max_requests_display);
	am_account_items[2] = &it[idx];
	it[idx++] = (SettingItem)ITEM_BUTTON_INIT("Logout", "Clear saved ScreenScraper credentials", am_logout);

	it[idx++] = (SettingItem)ITEM_SECTION_INIT("SteamGridDB account");
	it[idx++] = (SettingItem)ITEM_TEXT_INPUT_INIT(
		"API key", "SteamGridDB API key (or edit .userdata/shared/scraper.env)", am_sgdb_key_display,
		am_sgdb_key_set);
	am_sgdb_remove_item = &it[idx];
	it[idx++] = (SettingItem)ITEM_BUTTON_INIT("Remove API key", "Clear saved SteamGridDB key", am_sgdb_remove);

	memset(&am_settings_page, 0, sizeof(am_settings_page));
	am_settings_page.title = "Artwork Manager | Settings";
	am_settings_page.items = am_settings_items;
	am_settings_page.item_count = idx;
	am_settings_page.dynamic_start = -1;
	am_settings_page.max_items = idx;
}

// The Settings page until B: the account's numbers fetched first when logged in; Generate mix or SteamGridDB key
// changes on the way can change which games/systems count as scraped or supported, so rescan on exit.
static void runSettingsPage(void) {
	static bool built = false;
	if (!built) {
		settings_menu_init();
		settings_menu_set_root_back("BACK"); // B returns to Artwork Manager's menu
		am_build_settings_page();
		built = true;
	}
	bool mix_on_entry = scraper_prefs.mix;
	bool sgdb_on_entry = am_has_sgdb_key();
	if (ScraperAPI_hasUserCredentials() && !user_info_fetched)
		fetchUserInfoIfOnline();
	am_settings_page.selected = 0;
	am_settings_page.scroll = 0;
	am_sync_rows();
	UI_settingsMenuRunModal(screen, &am_settings_page, &app_quit);

	if (scraper_prefs.mix != mix_on_entry || am_has_sgdb_key() != sgdb_on_entry) {
		scanSystems();
		if (rom_count > 0 && systems_view.selected < system_count)
			scanROMs(&systems[systems_view.selected]);
	}
}

int main(int argc, char* argv[]) {
	Scraper_removeStaleTmpDirs();
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--fetch") == 0)
			return run_headless_fetch(argc, argv);
		if (strcmp(argv[i], "--worker") == 0)
			return run_headless_worker();
		if (strcmp(argv[i], "--scan") == 0)
			return run_headless_scan();
	}

	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, "Artwork Manager");

	InitSettings();
	PAD_init();
	PWR_init();
	setup_signal_handlers();
	ScraperAPI_init();
	ScraperSources_init();
	loadCredentials();
	ScraperPrefs_load(&scraper_prefs);

	mkdir_p(TMP_DIR);
	scanSystems();

	// Cold-start the main-menu ListView; selection persists across screen
	// changes thereafter (static view).
	UI_listViewReset(&main_menu_view, MAIN_MENU_COUNT, main_menu_items);

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();
		// MENU + SELECT exits (same combo as in-game and the other pak tools).
		bool req_quit = false;
		UI_handleQuitRequest(screen, &req_quit, &dirty, "Exit Artwork Manager?", NULL);
		if (req_quit)
			app_quit = true;

		// Check if background thread made progress
		if (queue_dirty) {
			queue_dirty = false;
			dirty = true;
			refreshFinishedRoms();
		}

		switch (current_screen) {
		case SCREEN_MAIN_MENU: {
			ListViewAction act = UI_listViewHandleInput(&main_menu_view);
			if (act.type == LISTVIEW_BACK) {
				app_quit = true;
				break;
			}
			if (act.type == LISTVIEW_ACTIVATED) {
				switch (act.index) {
				case 0: // Library
					current_screen = SCREEN_SYSTEMS;
					UI_listViewReset(&systems_view, system_count, systems);
					dirty = true;
					break;
				case 1: // Progress
					current_screen = SCREEN_PROGRESS;
					UI_listViewReset(&progress_view, 0, &scrape_queue);
					dirty = true;
					break;
				case 2: // Optimize images
					optimizeImagesFlow();
					dirty = true;
					break;
				case 3: // Settings
					runSettingsPage();
					dirty = true;
					break;
				}
				break;
			}

			break;
		}
		case SCREEN_SYSTEMS: {
			ListViewAction act = UI_listViewHandleInput(&systems_view);
			if (act.type == LISTVIEW_BACK) {
				// Long system names marquee on LAYER_SCROLLTEXT; the band
				// persists across screens unless cleared on the way out.
				GFX_clearLayers(LAYER_SCROLLTEXT);
				current_screen = SCREEN_MAIN_MENU;
				dirty = true;
				break;
			}
			if (act.type == LISTVIEW_ACTIVATED) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				SystemEntry* sys = &systems[act.index];
				if (!sys->supported) {
					char msg[128];
					snprintf(msg, sizeof(msg), "No artwork source maps the (%s) tag", sys->tag);
					showNotice("Unsupported system", msg, 1500);
					dirty = true;
					break;
				}
				scanROMs(sys);
				current_screen = SCREEN_ROMS;
				dirty = true;
				break;
			}
			if (act.type == LISTVIEW_BUTTON && act.btn == BTN_Y &&
				system_count > 0 && act.index >= 0) {
				if (!ScraperAPI_isOnline()) {
					showNoNetworkOverlay();
					dirty = true;
					break;
				}
				reportQueued(queueAddAllSystems());
				dirty = true;
				break;
			}

			break;
		}
		case SCREEN_ROMS: {
			roms_view.count = rom_count;
			// L1 / R1: to the previous / next first letter
			if (PAD_justPressed(BTN_L1) && UI_listViewJumpInitial(&roms_view, -1))
				dirty = true;
			if (PAD_justPressed(BTN_R1) && UI_listViewJumpInitial(&roms_view, +1))
				dirty = true;
			ListViewAction act = UI_listViewHandleInput(&roms_view);
			if (act.type == LISTVIEW_BACK) {
				GFX_clearLayers(LAYER_SCROLLTEXT); // a long name's marquee
				// The Library's count for this system, from the rows on show
				refreshFinishedRoms();
				int scraped = 0;
				for (int i = 0; i < rom_count; i++)
					if (roms[i].has_artwork)
						scraped++;
				systems[systems_view.selected].scraped_count = scraped;
				current_screen = SCREEN_SYSTEMS;
				dirty = true;
				break;
			}

			if (act.type == LISTVIEW_ACTIVATED && rom_count > 0 && act.index >= 0) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				if (!ScraperAPI_isOnline()) {
					showNoNetworkOverlay();
					dirty = true;
					break;
				}
				ROMEntry* rom = &roms[act.index];
				// a finished or failed item is queued again
				if (queueAddROM(rom, &systems[systems_view.selected], true)) {
					showNotice("Queued", rom->filename, 500);
				} else if (isROMQueued(rom->path)) {
					showNotice("Already queued", "ROM is already in the queue", 800);
				}
				dirty = true;
				break;
			}

			if (act.type == LISTVIEW_BUTTON && act.btn == BTN_Y && rom_count > 0) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				if (!ScraperAPI_isOnline()) {
					showNoNetworkOverlay();
					dirty = true;
					break;
				}
				reportQueued(queueAddAllROMs(&systems[systems_view.selected]));
				dirty = true;
				break;
			}

			break;
		}
		case SCREEN_PROGRESS: {
			pthread_mutex_lock(&queue_mutex);
			progress_view.count = scrape_queue.count;
			pthread_mutex_unlock(&queue_mutex);
			ListViewAction act = UI_listViewHandleInput(&progress_view);
			if (act.type == LISTVIEW_BACK) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				current_screen = SCREEN_MAIN_MENU;
				dirty = true;
			}
			break;
		}
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		// Selection-pill glides advance frame-by-frame, so keep redrawing
		// while the active screen's ListView pill is still travelling.
		if ((current_screen == SCREEN_MAIN_MENU &&
			 UI_listViewBusy(&main_menu_view)) ||
			(current_screen == SCREEN_SYSTEMS &&
			 UI_listViewBusy(&systems_view)) ||
			(current_screen == SCREEN_ROMS && UI_listViewBusy(&roms_view)) ||
			(current_screen == SCREEN_PROGRESS && UI_listViewBusy(&progress_view)))
			dirty = true;

		if (dirty) {
			switch (current_screen) {
			case SCREEN_MAIN_MENU:
				renderMainMenu();
				break;
			case SCREEN_SYSTEMS:
				renderSystemList();
				break;
			case SCREEN_ROMS:
				renderROMList();
				break;
			case SCREEN_PROGRESS:
				renderProgress();
				break;
			}
			dirty = false;
		} else {
			if (current_screen == SCREEN_MAIN_MENU)
				UI_listViewTickIdle(&main_menu_view);
			else if (current_screen == SCREEN_SYSTEMS)
				UI_listViewTickIdle(&systems_view);
			else if (current_screen == SCREEN_ROMS)
				UI_listViewTickIdle(&roms_view);
			else if (current_screen == SCREEN_PROGRESS)
				UI_listViewTickIdle(&progress_view);
			GFX_sync();
		}
	}

	// Cleanup: stop background thread
	if (scraper_thread_started) {
		pthread_mutex_lock(&queue_mutex);
		scraper_running = false;
		pthread_cond_signal(&queue_cond);
		pthread_mutex_unlock(&queue_mutex);
		pthread_join(scraper_thread, NULL);
	}
	ScraperSources_free();
	ScrapeQueue_free(&scrape_queue);
	free(roms);

	// Remove temp directory
	FileOps_removeTree(TMP_DIR);

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();

	return EXIT_SUCCESS;
}
