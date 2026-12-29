#ifndef __RADIO_CATALOG_H__
#define __RADIO_CATALOG_H__

#include <stdbool.h>
#include "../common/net_cache.h"
#include "radio.h" // CuratedCountry, CuratedStation

void RadioCatalog_init(void);
void RadioCatalog_cleanup(void);

// Fetch (cache) + parse the radio-browser country list; home country first.
// wait shows the download (see NetCache_ensure). Returns country count, -1 on
// failure (no cache, no network) or NET_CACHE_CANCELLED; the list already
// loaded stays on both.
int RadioCatalog_loadCountries(bool force, NetCacheWait wait, void* ctx);
int RadioCatalog_getCountryCount(void);
const CuratedCountry* RadioCatalog_getCountries(void);

// Fetch (cache) + parse one country's stations into the shared buffer.
// Returns station count, -1 on failure or NET_CACHE_CANCELLED.
int RadioCatalog_loadCountryStations(const char* code, bool force,
									 NetCacheWait wait, void* ctx);
const CuratedStation* RadioCatalog_getStations(const char* code, int* count);

#endif // __RADIO_CATALOG_H__
