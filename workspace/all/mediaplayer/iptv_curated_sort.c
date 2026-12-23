#include "iptv_curated.h"

void IPTV_curated_sortCountriesHomeFirst(CuratedTVCountry* arr, int n, const char* home_code) {
	TZ_sortCountriesHomeFirst(arr, n, home_code);
}
