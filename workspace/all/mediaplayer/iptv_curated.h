#ifndef __IPTV_CURATED_H__
#define __IPTV_CURATED_H__

#include <stdbool.h>
#include "../common/net_cache.h"
#include "../common/tz_country.h"
#include "iptv.h"

typedef TZCountry CuratedTVCountry;

typedef struct {
	char name[IPTV_MAX_NAME];
	char url[IPTV_MAX_URL];
	char category[IPTV_MAX_GROUP];
	char logo[IPTV_MAX_LOGO];
	char decryption_key[IPTV_MAX_KEY];
	char country_code[8];
} CuratedTVChannel;

void IPTV_curated_init(void);
void IPTV_curated_cleanup(void);

// Fetch (cache) + parse the iptv-org country list; orders the device's own
// country first. wait shows the download (see NetCache_ensure). Returns country
// count, -1 on failure (no cache, no network) or NET_CACHE_CANCELLED; the list
// already loaded stays on both.
int IPTV_curated_loadCountries(bool force, NetCacheWait wait, void* ctx);
int IPTV_curated_get_country_count(void);
const CuratedTVCountry* IPTV_curated_get_countries(void);

// Fetch (cache) + parse one country's channels into the shared buffer.
// Returns channel count, -1 on failure or NET_CACHE_CANCELLED.
int IPTV_curated_loadCountryChannels(const char* country_code, bool force,
									 NetCacheWait wait, void* ctx);
// Channels for the currently-loaded country (0 if country_code isn't the loaded one).
const CuratedTVChannel* IPTV_curated_get_channels(const char* country_code, int* count);

// Pure: sort countries with home_code first (case-insensitive), rest A-Z by name.
void IPTV_curated_sortCountriesHomeFirst(CuratedTVCountry* arr, int n, const char* home_code);

#endif // __IPTV_CURATED_H__
