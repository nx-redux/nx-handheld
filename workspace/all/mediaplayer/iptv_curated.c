#define _GNU_SOURCE
#include "iptv_curated.h"
#include "iptv_text.h"
#include "net_cache.h"
#include "m3u.h"
#include "tz_country.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "vp_defines.h" // defines.h -> SHARED_USERDATA_PATH; APP_DATA_DIR
#include "parson/parson.h"

#define IPTV_ORG_BASE "https://iptv-org.github.io"
// Overridable for tests/test_iptv_curated.c
#ifndef CACHE_DIR
#define CACHE_DIR APP_DATA_DIR "/tv/cache"
#endif
#define COUNTRIES_URL IPTV_ORG_BASE "/api/countries.json"
#define COUNTRIES_CACHE CACHE_DIR "/countries.json"

#define MAX_CURATED_COUNTRIES 300

static CuratedTVCountry curated_countries[MAX_CURATED_COUNTRIES];
static int curated_country_count = 0;

// Sized per country by M3U_parseFile (some countries carry well over 1000
// channels: a fixed cap would cut the list silently).
static CuratedTVChannel* curated_channels = NULL;
static int curated_channel_count = 0;
static char loaded_country_code[8] = ""; // which country curated_channels holds

void IPTV_curated_init(void) {
	NetCache_ensureDir(APP_DATA_DIR);
	NetCache_ensureDir(APP_DATA_DIR "/tv");
	NetCache_ensureDir(CACHE_DIR);
	curated_country_count = 0;
	free(curated_channels);
	curated_channels = NULL;
	curated_channel_count = 0;
	loaded_country_code[0] = '\0';
}

void IPTV_curated_cleanup(void) {
	curated_country_count = 0;
	free(curated_channels);
	curated_channels = NULL;
	curated_channel_count = 0;
	loaded_country_code[0] = '\0';
}

// A download cut short is cached all the same when the server named no size.
// Dropped, the next open fetches it again.
static int drop_cache(const char* path) {
	unlink(path);
	return -1;
}

int IPTV_curated_loadCountries(bool force, NetCacheWait wait, void* ctx) {
	int rc = NetCache_ensure(COUNTRIES_URL, COUNTRIES_CACHE, force, wait, ctx);
	if (rc != 0)
		return rc;

	JSON_Value* root = json_parse_file(COUNTRIES_CACHE);
	if (!root)
		return drop_cache(COUNTRIES_CACHE);
	JSON_Array* arr = json_value_get_array(root);
	if (!arr) {
		json_value_free(root);
		return drop_cache(COUNTRIES_CACHE);
	}

	curated_country_count = 0;
	size_t n = json_array_get_count(arr);
	for (size_t i = 0; i < n && curated_country_count < MAX_CURATED_COUNTRIES; i++) {
		JSON_Object* o = json_array_get_object(arr, i);
		if (!o)
			continue;
		const char* name = json_object_get_string(o, "name");
		const char* code = json_object_get_string(o, "code");
		if (!name || !code)
			continue;
		CuratedTVCountry* c = &curated_countries[curated_country_count++];
		snprintf(c->name, sizeof(c->name), "%s", name);
		snprintf(c->code, sizeof(c->code), "%s", code);
	}
	json_value_free(root);

	char home[8];
	if (!TZ_currentCountryCode(home, sizeof(home)))
		home[0] = '\0';
	IPTV_curated_sortCountriesHomeFirst(curated_countries, curated_country_count, home);

	return curated_country_count;
}

int IPTV_curated_get_country_count(void) {
	return curated_country_count;
}

const CuratedTVCountry* IPTV_curated_get_countries(void) {
	return curated_countries;
}

int IPTV_curated_loadCountryChannels(const char* country_code, bool force,
									 NetCacheWait wait, void* ctx) {
	if (!country_code || !country_code[0])
		return -1;

	char lc[8];
	IPTV_lcCode(country_code, lc, sizeof(lc));

	char url[256];
	char cache[600];
	snprintf(url, sizeof(url), IPTV_ORG_BASE "/iptv/countries/%s.m3u", lc);
	snprintf(cache, sizeof(cache), "%s/%s.m3u", CACHE_DIR, lc);

	int rc = NetCache_ensure(url, cache, force, wait, ctx);
	if (rc != 0)
		return rc;

	// Parse into a local buffer and swap only on success: a failed parse
	// (cache file vanished, allocation failure on a big playlist) must leave
	// the previously loaded list -- which the browser is still showing --
	// intact rather than emptying it under the user.
	CuratedTVChannel* parsed = NULL;
	int n = M3U_parseFile(cache, &parsed, country_code);
	if (n < 0)
		return -1;
	free(curated_channels);
	curated_channels = parsed;
	curated_channel_count = n;
	snprintf(loaded_country_code, sizeof(loaded_country_code), "%s", country_code);
	return n;
}

const CuratedTVChannel* IPTV_curated_get_channels(const char* country_code, int* count) {
	if (country_code && strcmp(country_code, loaded_country_code) == 0) {
		*count = curated_channel_count;
		return curated_channels;
	}
	*count = 0;
	return curated_channels;
}
