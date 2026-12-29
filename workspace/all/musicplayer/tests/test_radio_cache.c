// Host test: the list caches of radio_catalog.c: an unreadable
// (cut) list is fetched again at the next open. wget stubbed; see run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../radio_catalog.h"

static const char* body;
static int fetches;

bool wget_job_start(WgetDownloadJob* job, const char* url, const char* filepath, int initial_progress) {
	(void)url;
	(void)initial_progress;
	memset(job, 0, sizeof(*job));
	fetches++;
	FILE* f = fopen(filepath, "w");
	assert(f);
	fputs(body, f);
	fclose(f);
	job->result = (int)strlen(body);
	job->done = true;
	return true;
}

void wget_job_join(WgetDownloadJob* job) {
	(void)job;
}

static void no_page(WgetDownloadJob* job, void* ctx) {
	(void)job;
	(void)ctx;
}

bool TZ_currentCountryCode(char* out, int out_sz) {
	(void)out;
	(void)out_sz;
	return false;
}

int main(void) {
	system("rm -rf /tmp/nx_test_radio_cache");
	RadioCatalog_init();

	// Cut: one fetch per open, and the next open fetches again.
	body = "[{\"name\":\"Malaysia\",\"iso_3166_1\":\"MY\",\"stationcount\":4";
	assert(RadioCatalog_loadCountries(false, no_page, NULL) == -1 && fetches == 1);
	assert(RadioCatalog_loadCountries(false, no_page, NULL) == -1 && fetches == 2);
	// Whole: loaded and kept.
	body = "[{\"name\":\"Malaysia\",\"iso_3166_1\":\"MY\",\"stationcount\":4}]";
	assert(RadioCatalog_loadCountries(false, no_page, NULL) == 1 && fetches == 3);
	assert(RadioCatalog_loadCountries(false, no_page, NULL) == 1 && fetches == 3);
	// A cut refresh keeps the loaded list.
	body = "[{";
	assert(RadioCatalog_loadCountries(true, no_page, NULL) == -1 && fetches == 4);
	assert(RadioCatalog_getCountryCount() == 1);

	// The same for one country's stations.
	fetches = 0;
	assert(RadioCatalog_loadCountryStations("MY", false, no_page, NULL) == -1 && fetches == 1);
	body = "[{\"name\":\"A\",\"url\":\"http://a/\"}]";
	assert(RadioCatalog_loadCountryStations("MY", false, no_page, NULL) == 1 && fetches == 2);
	assert(RadioCatalog_loadCountryStations("MY", false, no_page, NULL) == 1 && fetches == 2);

	printf("test_radio_cache: OK\n");
	return 0;
}
