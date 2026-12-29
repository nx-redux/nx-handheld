#define _GNU_SOURCE
#include "radio_catalog.h"
#include "radio_catalog_parse.h"
#include "net_cache.h"
#include "tz_country.h"
#include "file_util.h"
#include "defines.h" // SHARED_USERDATA_PATH
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RB_BASE "https://all.api.radio-browser.info"
// Overridable for tests/test_radio_cache.c
#ifndef CACHE_DIR
#define CACHE_DIR SHARED_USERDATA_PATH "/music-player/radio/cache"
#endif
#define COUNTRIES_URL RB_BASE "/json/countries"
#define COUNTRIES_CACHE CACHE_DIR "/countries.json"

#define MAX_CATALOG_COUNTRIES 300
#define MAX_CATALOG_STATIONS 256

static CuratedCountry catalog_countries[MAX_CATALOG_COUNTRIES];
static int catalog_country_count = 0;

static CuratedStation catalog_stations[MAX_CATALOG_STATIONS];
static int catalog_station_count = 0;
static char loaded_country_code[8] = "";

// Largest cached API response read back (the country list and a 100-station
// page are tens of KB)
#define CATALOG_MAX_FILE_BYTES (4 * 1024 * 1024)

void RadioCatalog_init(void) {
	NetCache_ensureDir(SHARED_USERDATA_PATH "/music-player");
	NetCache_ensureDir(SHARED_USERDATA_PATH "/music-player/radio");
	NetCache_ensureDir(CACHE_DIR);
	catalog_country_count = 0;
	catalog_station_count = 0;
	loaded_country_code[0] = '\0';
}

void RadioCatalog_cleanup(void) {
	catalog_country_count = 0;
	catalog_station_count = 0;
	loaded_country_code[0] = '\0';
}

// A download cut short is cached all the same when the server named no size.
// Dropped, the next open fetches it again.
static int drop_cache(const char* path) {
	unlink(path);
	return -1;
}

int RadioCatalog_loadCountries(bool force, NetCacheWait wait, void* ctx) {
	int rc = NetCache_ensure(COUNTRIES_URL, COUNTRIES_CACHE, force, wait, ctx);
	if (rc != 0)
		return rc;
	char* json = allocFileCapped(COUNTRIES_CACHE, CATALOG_MAX_FILE_BYTES, NULL);
	if (!json)
		return -1;
	char home[8];
	if (!TZ_currentCountryCode(home, sizeof(home)))
		home[0] = '\0';
	int n = RadioCatalog_parseCountries(json, catalog_countries, MAX_CATALOG_COUNTRIES, home);
	free(json);
	if (n < 0)
		return drop_cache(COUNTRIES_CACHE);
	catalog_country_count = n;
	return n;
}

int RadioCatalog_getCountryCount(void) {
	return catalog_country_count;
}
const CuratedCountry* RadioCatalog_getCountries(void) {
	return catalog_countries;
}

int RadioCatalog_loadCountryStations(const char* code, bool force,
									 NetCacheWait wait, void* ctx) {
	if (!code || !code[0])
		return -1;
	char safe[8];
	RadioCatalog_sanitizeCode(code, safe, sizeof(safe));
	if (!safe[0])
		return -1;

	char url[256];
	char cache[600];
	snprintf(url, sizeof(url),
			 RB_BASE "/json/stations/bycountrycodeexact/%s"
					 "?hidebroken=true&order=votes&reverse=true&limit=100",
			 safe);
	snprintf(cache, sizeof(cache), "%s/%s.json", CACHE_DIR, safe);

	int rc = NetCache_ensure(url, cache, force, wait, ctx);
	if (rc != 0)
		return rc;
	char* json = allocFileCapped(cache, CATALOG_MAX_FILE_BYTES, NULL);
	if (!json)
		return -1;
	int n = RadioCatalog_parseStations(json, catalog_stations, MAX_CATALOG_STATIONS, safe);
	free(json);
	if (n < 0)
		return drop_cache(cache);
	catalog_station_count = n;
	snprintf(loaded_country_code, sizeof(loaded_country_code), "%s", safe);
	return n;
}

const CuratedStation* RadioCatalog_getStations(const char* code, int* count) {
	if (code && strcmp(code, loaded_country_code) == 0) {
		*count = catalog_station_count;
		return catalog_stations;
	}
	*count = 0;
	return catalog_stations;
}
