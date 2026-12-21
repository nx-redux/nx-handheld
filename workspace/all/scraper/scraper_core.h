#ifndef SCRAPER_CORE_H
#define SCRAPER_CORE_H

#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>

#include "defines.h" // SHARED_USERDATA_PATH, MAX_PATH

// One temp folder per process: the GUI, a headless fetch and the worker can run
// at the same time and must not share file names.
#define SCRAPER_TMP_ROOT "/tmp/scraper"
static inline const char* scraper_tmp_dir(void) {
	static char buf[64];
	if (!buf[0])
		snprintf(buf, sizeof(buf), SCRAPER_TMP_ROOT "/%d", (int)getpid());
	return buf;
}
#define TMP_DIR scraper_tmp_dir()

// Removes the temp folders of scraper processes that are gone (killed or
// crashed mid-download): tmpfs holds them until reboot otherwise.
void Scraper_removeStaleTmpDirs(void);

// Credential paths under SHARED_USERDATA_PATH, built with snprintf. static
// inline so each TU that doesn't call one doesn't warn about an unused static
// function.
static inline char* creds_dir(void) {
	static char buf[MAX_PATH];
	snprintf(buf, sizeof(buf), "%s/.scraper", SHARED_USERDATA_PATH);
	return buf;
}
static inline char* creds_user_path(void) {
	static char buf[MAX_PATH];
	snprintf(buf, sizeof(buf), "%s/.scraper/ss_user.txt", SHARED_USERDATA_PATH);
	return buf;
}
static inline char* creds_pass_path(void) {
	static char buf[MAX_PATH];
	snprintf(buf, sizeof(buf), "%s/.scraper/ss_pass.txt", SHARED_USERDATA_PATH);
	return buf;
}

typedef enum {
	SCRAPE_RESULT_OK = 0,
	SCRAPE_RESULT_ERROR = 1,
	SCRAPE_RESULT_NOTFOUND = 2,
} ScrapeResult;

// stage is one of: "searching", "downloading", "saving", "compositing"
typedef void (*ScrapeProgressCb)(const char* stage, void* userdata);

// Variant art path: /Roms/GBA/.media/Game.png + "screenshot" ->
// /Roms/GBA/.media/screenshot/Game.png. A NULL/empty variant copies out_png.
void Scraper_variantPath(const char* out_png, const char* variant,
						 char* out, size_t out_size);

// Reset artwork for one .media directory: delete the pictures (.png, .jpg, .jpeg, .webp) in each scraper variant
// folder (screenshot/, boxart/, boxart2d/, wheel/, mix/, square/, landscape/, portrait/, hero/) and JSON files in
// info/, removing each folder once empty. The root .media pictures are the user's own art (Ports, hand-made pictures)
// and the folder backgrounds: never touched. Returns the number of files deleted.
int Scraper_deleteMediaArtwork(const char* media_path);

// Reset artwork across `roms_root`: Scraper_deleteMediaArtwork for every folder's .media, nested game folders too
// (e.g. Roms/GB/Hacks/.media), skipping hidden folders. Returns the number of files deleted.
int Scraper_deleteAllArtwork(const char* roms_root);

// Fetch artwork and metadata across sources in order: ScreenScraper -> libretro-thumbnails -> SteamGridDB, then
// optionally build the local .media/mix/ composite. Reports each stage via `cb` (may be NULL). Pure worker: no GFX,
// no UI globals — safe to call from the GUI queue thread or headless --fetch. OK when any artwork variant saved.
ScrapeResult scrapeOne(const char* filename, const char* rom_path, const char* tag,
					   int system_id, bool folder_game, const char* out_png,
					   ScrapeProgressCb cb, void* userdata);

// Layout-aware slot-scoped fetch for background browsing (--worker): fetches only the slots in `slot_mask`
// (ARTMASK_* from art_fetch_mask.h) that are still missing on disk, following each slot's fallback order
// (SteamGridDB first for square/landscape/portrait/hero, then libretro/ScreenScraper). Returns true if any
// artwork or game details file was saved.
bool scrapeSlots(const char* filename, const char* rom_path, const char* tag,
				 int system_id, bool folder_game, const char* out_png, unsigned int slot_mask);

#endif // SCRAPER_CORE_H
