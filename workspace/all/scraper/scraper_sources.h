#ifndef SCRAPER_SOURCES_H
#define SCRAPER_SOURCES_H

#include <stdbool.h>
#include <stddef.h>

#include "scraper_sgdb.h"

typedef enum {
	SGDB_KEY_OK = 0,
	SGDB_KEY_BAD,
	SGDB_KEY_OFFLINE,
	SGDB_KEY_UNAVAILABLE,
} SgdbKeyResult;

// Lifecycle
void ScraperSources_init(void);
void ScraperSources_free(void);

// SteamGridDB API key (stored in memory; sent only in Authorization: Bearer header).
void ScraperSources_setSgdbKey(const char* key);
bool ScraperSources_hasSgdbKey(void);

// Check candidate SteamGridDB key with one autocomplete request (does not save it).
SgdbKeyResult ScraperSources_checkSgdbKey(const char* candidate);

// Download one slot from libretro-thumbnails ("Named_Boxarts" or "Named_Snaps")
// directly to `dest_path`. Uses direct candidate probing then a session-cached
// Apache directory listing (?F=0). Returns true if a valid image was saved.
bool ScraperSources_libretroDownload(const char* tag, const char* rom_path,
									 const char* filename, bool folder_game,
									 const char* folder, const char* dest_path);

// Look up a game ID on SteamGridDB by ROM/display name (session-cached by searchTerm).
// Returns matched game ID (> 0) or -1 if not found / disabled / stopped.
int ScraperSources_sgdbFindGame(const char* name);

// Query SteamGridDB for the best eligible image URL for `slot` of `game_id`.
// Returns true and writes `out_url` on hit.
bool ScraperSources_sgdbBestUrl(int game_id, SgdbSlot slot, char* out_url, size_t out_size);

// True if a source has stopped for the rest of this session (e.g. bad key or repeated 429/5xx).
bool ScraperSources_sgdbStopped(void);
bool ScraperSources_libretroStopped(void);

#endif // SCRAPER_SOURCES_H
