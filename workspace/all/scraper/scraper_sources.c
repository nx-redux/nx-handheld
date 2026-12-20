#include "scraper_sources.h"
#include "scraper_api.h"
#include "scraper_libretro.h"
#include "scraper_title.h"
#include "http.h"
#include "api.h" // LOG_info, LOG_warn
#include "utils.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LIBRETRO_RATE_MS 250
#define SGDB_RATE_MS 1000
#define BUSY_WAIT_US (5 * 1000 * 1000)

#define LISTING_CACHE_MAX 64
#define SGDB_SEARCH_CACHE_MAX 64

typedef struct {
	char key[256]; // "<system>/<folder>"
	LibretroListing list;
} ListingCacheEntry;

typedef struct {
	char term[256];
	int game_id; // -1 = searched and not found
} SgdbSearchEntry;

static pthread_mutex_t sources_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t lr_last_req = 0;
static uint64_t sgdb_last_req = 0;
static bool lr_stopped = false;
static bool sgdb_stopped = false;
static char sgdb_key[128] = "";

static ListingCacheEntry lr_cache[LISTING_CACHE_MAX];
static int lr_cache_count = 0;

static SgdbSearchEntry sgdb_cache[SGDB_SEARCH_CACHE_MAX];
static int sgdb_cache_count = 0;

static void pace(uint64_t* last_req, uint64_t gap_ms) {
	pthread_mutex_lock(&sources_lock);
	if (*last_req != 0) {
		uint64_t now = getMicroseconds();
		uint64_t elapsed_ms = (now - *last_req) / 1000;
		if (elapsed_ms < gap_ms)
			usleep((useconds_t)((gap_ms - elapsed_ms) * 1000));
	}
	*last_req = getMicroseconds();
	pthread_mutex_unlock(&sources_lock);
}

static void clearCachesLocked(void) {
	for (int i = 0; i < lr_cache_count; i++)
		Libretro_freeListing(&lr_cache[i].list);
	lr_cache_count = 0;
	sgdb_cache_count = 0;
}

void ScraperSources_init(void) {
	pthread_mutex_lock(&sources_lock);
	clearCachesLocked();
	lr_last_req = 0;
	sgdb_last_req = 0;
	lr_stopped = false;
	sgdb_stopped = false;
	sgdb_key[0] = '\0';
	pthread_mutex_unlock(&sources_lock);
}

void ScraperSources_free(void) {
	pthread_mutex_lock(&sources_lock);
	clearCachesLocked();
	pthread_mutex_unlock(&sources_lock);
}

void ScraperSources_setSgdbKey(const char* key) {
	pthread_mutex_lock(&sources_lock);
	if (key)
		snprintf(sgdb_key, sizeof(sgdb_key), "%s", key);
	else
		sgdb_key[0] = '\0';
	sgdb_stopped = false;
	sgdb_cache_count = 0;
	pthread_mutex_unlock(&sources_lock);
}

bool ScraperSources_hasSgdbKey(void) {
	pthread_mutex_lock(&sources_lock);
	bool has = sgdb_key[0] != '\0';
	pthread_mutex_unlock(&sources_lock);
	return has;
}

bool ScraperSources_sgdbStopped(void) {
	pthread_mutex_lock(&sources_lock);
	bool s = sgdb_stopped;
	pthread_mutex_unlock(&sources_lock);
	return s;
}

bool ScraperSources_libretroStopped(void) {
	pthread_mutex_lock(&sources_lock);
	bool s = lr_stopped;
	pthread_mutex_unlock(&sources_lock);
	return s;
}

// Check PNG / JPEG / WebP magic bytes so an HTML error page is never kept as art.
static bool isValidImageFile(const char* path) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;
	unsigned char h[12];
	size_t n = fread(h, 1, sizeof(h), f);
	fclose(f);
	if (n < 4)
		return false;
	if (h[0] == 0x89 && h[1] == 0x50 && h[2] == 0x4E && h[3] == 0x47) // PNG
		return true;
	if (h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) // JPEG
		return true;
	if (n >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WEBP", 4) == 0) // WebP
		return true;
	return false;
}

// ============================================
// libretro-thumbnails
// ============================================

static ListingCacheEntry* findListingLocked(const char* key) {
	for (int i = 0; i < lr_cache_count; i++)
		if (strcmp(lr_cache[i].key, key) == 0)
			return &lr_cache[i];
	return NULL;
}

static const LibretroListing* getOrFetchListing(const char* system, const char* folder) {
	char key[256];
	snprintf(key, sizeof(key), "%s/%s", system, folder);

	pthread_mutex_lock(&sources_lock);
	ListingCacheEntry* cached = findListingLocked(key);
	bool stopped = lr_stopped;
	pthread_mutex_unlock(&sources_lock);
	if (cached)
		return &cached->list;
	if (stopped)
		return NULL;

	char url[1024];
	Libretro_listingUrl(system, folder, url, sizeof(url));

	HTTP_Response* resp = NULL;
	for (int attempt = 0; attempt < 2; attempt++) {
		pace(&lr_last_req, LIBRETRO_RATE_MS);
		resp = HTTP_get(url);
		if (!resp)
			return NULL;
		if (resp->http_status == 429 || resp->http_status >= 500) {
			HTTP_freeResponse(resp);
			resp = NULL;
			if (attempt == 0) {
				usleep(BUSY_WAIT_US);
				continue;
			}
			pthread_mutex_lock(&sources_lock);
			lr_stopped = true;
			pthread_mutex_unlock(&sources_lock);
			LOG_warn("Scraper: libretro-thumbnails unavailable, pausing source for session\n");
			return NULL;
		}
		break;
	}

	LibretroListing parsed = {0};
	if (resp && resp->http_status == 200 && resp->data)
		Libretro_parseListing(resp->data, &parsed);
	if (resp)
		HTTP_freeResponse(resp);

	pthread_mutex_lock(&sources_lock);
	ListingCacheEntry* existing = findListingLocked(key);
	if (existing) {
		Libretro_freeListing(&parsed);
		pthread_mutex_unlock(&sources_lock);
		return &existing->list;
	}
	if (lr_cache_count == LISTING_CACHE_MAX) {
		Libretro_freeListing(&lr_cache[0].list);
		memmove(&lr_cache[0], &lr_cache[1], (LISTING_CACHE_MAX - 1) * sizeof(lr_cache[0]));
		lr_cache_count--;
	}
	ListingCacheEntry* slot = &lr_cache[lr_cache_count++];
	snprintf(slot->key, sizeof(slot->key), "%s", key);
	slot->list = parsed;
	pthread_mutex_unlock(&sources_lock);
	return &slot->list;
}

static bool probeImage(const char* system, const char* folder, const char* name, const char* dest_path) {
	if (ScraperSources_libretroStopped())
		return false;
	char url[1024];
	Libretro_imageUrl(system, folder, name, url, sizeof(url));
	pace(&lr_last_req, LIBRETRO_RATE_MS);
	if (!ScraperAPI_downloadFile(url, dest_path))
		return false;
	if (!isValidImageFile(dest_path)) {
		remove(dest_path);
		return false;
	}
	return true;
}

bool ScraperSources_libretroDownload(const char* tag, const char* rom_path,
									 const char* filename, bool folder_game,
									 const char* folder, const char* dest_path) {
	if (!tag || !folder || !dest_path || ScraperSources_libretroStopped())
		return false;

	const char* sys_list[LIBRETRO_MAX_SYSTEMS];
	int sys_count = Libretro_systems(tag, rom_path, sys_list);
	if (sys_count <= 0)
		return false;

	char cands[LIBRETRO_MAX_CANDIDATES][256];
	int cand_count = Libretro_candidates(filename, rom_path, folder_game, cands);
	if (cand_count <= 0)
		return false;

	// Pass 1: direct candidate probe (skipping names known missing if listing is already cached)
	for (int s = 0; s < sys_count; s++) {
		char key[256];
		snprintf(key, sizeof(key), "%s/%s", sys_list[s], folder);
		pthread_mutex_lock(&sources_lock);
		ListingCacheEntry* cached = findListingLocked(key);
		pthread_mutex_unlock(&sources_lock);

		for (int c = 0; c < cand_count; c++) {
			if (cached && cached->list.count > 0) {
				char cleaned[256];
				Libretro_cleanName(cands[c], cleaned, sizeof(cleaned));
				if (!Libretro_listingContains(&cached->list, cleaned))
					continue;
			}
			if (probeImage(sys_list[s], folder, cands[c], dest_path)) {
				LOG_info("Scraper: libretro hit (%s/%s) '%s'\n", sys_list[s], folder, cands[c]);
				return true;
			}
		}
	}

	// Pass 2: directory listing fallback (fetched once per system/folder per session)
	for (int s = 0; s < sys_count; s++) {
		if (ScraperSources_libretroStopped())
			return false;
		const LibretroListing* list = getOrFetchListing(sys_list[s], folder);
		if (!list || list->count == 0)
			continue;
		const char* match = Libretro_bestListed(cands[0], list);
		if (!match)
			continue;
		if (probeImage(sys_list[s], folder, match, dest_path)) {
			LOG_info("Scraper: libretro listing hit (%s/%s) '%s'\n", sys_list[s], folder, match);
			return true;
		}
	}
	return false;
}

// ============================================
// SteamGridDB
// ============================================

static HTTP_Response* sgdbGet(const char* url, const char* key_override, bool update_stop) {
	char key_copy[128];
	if (key_override) {
		snprintf(key_copy, sizeof(key_copy), "%s", key_override);
	} else {
		pthread_mutex_lock(&sources_lock);
		if (sgdb_stopped || !sgdb_key[0]) {
			pthread_mutex_unlock(&sources_lock);
			return NULL;
		}
		snprintf(key_copy, sizeof(key_copy), "%s", sgdb_key);
		pthread_mutex_unlock(&sources_lock);
	}

	char auth_hdr[192];
	snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", key_copy);
	const char* headers[] = {auth_hdr};

	for (int attempt = 0; attempt < 2; attempt++) {
		pace(&sgdb_last_req, SGDB_RATE_MS);
		HTTP_Response* resp = HTTP_getWithHeaders(url, headers, 1);
		if (!resp)
			return NULL;
		if (resp->http_status == 401 || resp->http_status == 403) {
			if (update_stop) {
				pthread_mutex_lock(&sources_lock);
				sgdb_stopped = true;
				pthread_mutex_unlock(&sources_lock);
				LOG_warn("Scraper: SteamGridDB refused API key (HTTP %d)\n", resp->http_status);
			}
			return resp;
		}
		if (resp->http_status == 429 || resp->http_status >= 500) {
			if (update_stop && attempt == 0) {
				HTTP_freeResponse(resp);
				usleep(BUSY_WAIT_US);
				continue;
			}
			if (update_stop) {
				pthread_mutex_lock(&sources_lock);
				sgdb_stopped = true;
				pthread_mutex_unlock(&sources_lock);
				LOG_warn("Scraper: SteamGridDB unavailable (HTTP %d), pausing source for session\n",
						 resp->http_status);
			}
			return resp;
		}
		return resp;
	}
	return NULL;
}

SgdbKeyResult ScraperSources_checkSgdbKey(const char* candidate) {
	if (!candidate || !candidate[0])
		return SGDB_KEY_BAD;
	if (!ScraperAPI_isOnline())
		return SGDB_KEY_OFFLINE;

	char url[512];
	Sgdb_searchUrl(SGDB_CHECK_TERM, url, sizeof(url));
	HTTP_Response* resp = sgdbGet(url, candidate, false);
	if (!resp)
		return SGDB_KEY_OFFLINE;
	int status = resp->http_status;
	HTTP_freeResponse(resp);

	if (status == 200)
		return SGDB_KEY_OK;
	if (status == 401 || status == 403)
		return SGDB_KEY_BAD;
	if (status < 0)
		return SGDB_KEY_OFFLINE;
	return SGDB_KEY_UNAVAILABLE;
}

int ScraperSources_sgdbFindGame(const char* name) {
	if (!name || !name[0] || !ScraperSources_hasSgdbKey() || ScraperSources_sgdbStopped())
		return -1;

	char term[256];
	ScraperTitle_searchTerm(name, term, sizeof(term));
	if (!term[0])
		return -1;

	pthread_mutex_lock(&sources_lock);
	for (int i = 0; i < sgdb_cache_count; i++) {
		if (strcmp(sgdb_cache[i].term, term) == 0) {
			int id = sgdb_cache[i].game_id;
			pthread_mutex_unlock(&sources_lock);
			return id;
		}
	}
	pthread_mutex_unlock(&sources_lock);

	char url[1024];
	Sgdb_searchUrl(name, url, sizeof(url));
	HTTP_Response* resp = sgdbGet(url, NULL, true);
	if (!resp)
		return -1;

	int matched_id = -1;
	bool cacheable = (resp->http_status == 200 && resp->data != NULL);
	if (cacheable) {
		SgdbGame games[50];
		int n = Sgdb_parseGames(resp->data, games, 50);
		matched_id = Sgdb_matchGame(games, n, name);
	}
	HTTP_freeResponse(resp);

	if (cacheable) {
		pthread_mutex_lock(&sources_lock);
		if (sgdb_cache_count == SGDB_SEARCH_CACHE_MAX) {
			memmove(&sgdb_cache[0], &sgdb_cache[1], (SGDB_SEARCH_CACHE_MAX - 1) * sizeof(sgdb_cache[0]));
			sgdb_cache_count--;
		}
		snprintf(sgdb_cache[sgdb_cache_count].term, sizeof(sgdb_cache[0].term), "%s", term);
		sgdb_cache[sgdb_cache_count].game_id = matched_id;
		sgdb_cache_count++;
		pthread_mutex_unlock(&sources_lock);
	}
	return matched_id;
}

bool ScraperSources_sgdbBestUrl(int game_id, SgdbSlot slot, char* out_url, size_t out_size) {
	if (out_url && out_size > 0)
		out_url[0] = '\0';
	if (game_id <= 0 || !out_url || out_size == 0 || !ScraperSources_hasSgdbKey() ||
		ScraperSources_sgdbStopped())
		return false;

	char url[512];
	Sgdb_slotUrl(game_id, slot, url, sizeof(url));
	if (!url[0])
		return false;

	HTTP_Response* resp = sgdbGet(url, NULL, true);
	if (!resp)
		return false;

	bool ok = false;
	if (resp->http_status == 200 && resp->data) {
		SgdbAsset assets[50];
		int n = Sgdb_parseAssets(resp->data, assets, 50);
		int best = Sgdb_bestAsset(assets, n, slot);
		if (best >= 0) {
			snprintf(out_url, out_size, "%s", assets[best].url);
			ok = true;
		}
	}
	HTTP_freeResponse(resp);
	return ok;
}
