#ifndef SCRAPER_INFO_H
#define SCRAPER_INFO_H

#include <stdbool.h>
#include <stddef.h>

#include "scraper_api.h" // ScraperGameInfo

// Game details JSON stored at .media/info/<base>.json (matching mobile's
// StoredGameInfo schema so SD cards are shared seamlessly). Pure / host-tested.

// Convert .media/<base>.png -> .media/info/<base>.json.
void Scraper_infoPath(const char* out_png, char* out, size_t out_size);

// Save ScreenScraper facts (and optional SteamGridDB game ID) atomically to
// .media/info/<base>.json derived from `out_png`. Preserves existing IDs/facts
// if a file already exists and a field is omitted. Returns true on write.
bool ScraperInfo_save(const char* out_png, const ScraperGameInfo* info, int sgdb_id);

#endif // SCRAPER_INFO_H
