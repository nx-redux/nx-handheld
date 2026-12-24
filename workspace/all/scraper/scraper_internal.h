#ifndef SCRAPER_INTERNAL_H
#define SCRAPER_INTERNAL_H
// What the Artwork Manager's screens (scraper.c, scraper_library.c,
// scraper_optimize_ui.c, scraper_settings_ui.c) share.
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "sdl.h"
#include "ui_listview.h"

#include "scrape_queue.h"
#include "scraper_prefs.h"

#define MAX_SYSTEMS 128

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

// ---- scraper.c ----

extern SDL_Surface* screen;
extern ScreenState current_screen;
extern ListView systems_view;
extern ListView roms_view;

void showNotice(const char* title, const char* subtitle, uint32_t hold_ms);

// ---- scraper_library.c ----

// Every access to the queue holds queue_mutex
extern ScrapeQueue scrape_queue;
extern pthread_mutex_t queue_mutex;
extern pthread_cond_t queue_cond; // an item was queued, or the worker must stop
extern pthread_t scraper_thread;
extern volatile bool scraper_running;
extern volatile bool scraper_thread_started;
extern volatile bool queue_dirty;

extern SystemEntry systems[MAX_SYSTEMS];
extern int system_count;
// grows as a system is scanned (no fixed cap: big arcade sets have thousands)
extern ROMEntry* roms;
extern int rom_count;

// Download preferences (Settings rows); also decide when a game counts as scraped.
extern ScraperPrefs scraper_prefs;

void scanSystems(void);
void scanROMs(SystemEntry* sys);
int deleteAllArtwork(void);
bool isROMQueued(const char* rom_path);
bool getROMQueueStatus(const char* rom_path, ScrapeStatus* out);
bool queueAddROM(ROMEntry* rom, SystemEntry* sys, bool force);
int queueAddAllROMs(SystemEntry* sys);
int queueAddAllSystems(void);
void queueGetStats(int* done, int* total, int* failed);
void queueDropFinished(void);
bool queueIsBusy(void);
void refreshFinishedRoms(void);

// ---- scraper_optimize_ui.c ----

void optimizeImagesFlow(void);

// ---- scraper_settings_ui.c ----

void loadCredentials(void);
void runSettingsPage(void);

#endif
