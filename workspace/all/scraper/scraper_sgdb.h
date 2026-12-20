#ifndef SCRAPER_SGDB_H
#define SCRAPER_SGDB_H

#include <stdbool.h>
#include <stddef.h>

// Pure SteamGridDB API v2 rules: URLs, JSON parsing, 3-tier game matching,
// and asset filtering/ranking. No HTTP or SDL: host-tested directly.

#define SGDB_API_BASE "https://www.steamgriddb.com/api/v2"
#define SGDB_CHECK_TERM "tetris"

typedef enum {
	SGDB_SLOT_SQUARE = 0,
	SGDB_SLOT_LANDSCAPE,
	SGDB_SLOT_PORTRAIT,
	SGDB_SLOT_HERO,
	SGDB_SLOT_LOGO,
	SGDB_SLOT_COUNT
} SgdbSlot;

typedef struct {
	int id;
	char name[256];
	bool verified;
} SgdbGame;

typedef struct {
	int id;
	char url[1024];
	int width;
	int height;
	char mime[64];
	int score;
	bool nsfw;
	bool humor;
	bool epilepsy;
} SgdbAsset;

// Build API request URLs.
void Sgdb_searchUrl(const char* name, char* out, size_t out_size);
void Sgdb_slotUrl(int game_id, SgdbSlot slot, char* out, size_t out_size);

// Parse `search/autocomplete` JSON into `out` (up to `max_games`). Returns count.
int Sgdb_parseGames(const char* json, SgdbGame* out, int max_games);

// Match `name` against parsed games (exact -> loose -> head-if-first-and-oneTitle;
// within tier verified first, then API order). Returns matched game ID or -1.
int Sgdb_matchGame(const SgdbGame* games, int count, const char* name);

// Parse `grids/game`, `heroes/game`, or `logos/game` JSON into `out`. Returns count.
int Sgdb_parseAssets(const char* json, SgdbAsset* out, int max_assets);

// Pick the highest-ranked eligible asset for `slot` (static PNG/JPEG, untagged,
// slot aspect ratio, score desc then id asc). Returns index in `assets` or -1.
int Sgdb_bestAsset(const SgdbAsset* assets, int count, SgdbSlot slot);

// Variant folder name in `.media/` for `slot` ("square", "landscape", "portrait",
// "hero", "wheel").
const char* Sgdb_slotVariant(SgdbSlot slot);

#endif // SCRAPER_SGDB_H
