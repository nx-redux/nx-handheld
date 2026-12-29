// Host test: the country list cache of iptv_curated.c: an unreadable
// (cut) list is fetched again at the next open. wget stubbed; see run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../iptv_curated.h"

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

int M3U_parseFile(const char* path, CuratedTVChannel** out, const char* country_code) {
	(void)path;
	(void)out;
	(void)country_code;
	return -1;
}

int main(void) {
	system("rm -rf /tmp/nx_test_iptv_curated");
	IPTV_curated_init();

	// Cut: one fetch per open, and the next open fetches again.
	body = "[{\"name\":\"Malaysia\",\"code\":\"MY\"},{\"na";
	assert(IPTV_curated_loadCountries(false, no_page, NULL) == -1 && fetches == 1);
	assert(IPTV_curated_loadCountries(false, no_page, NULL) == -1 && fetches == 2);
	// Whole: loaded and kept.
	body = "[{\"name\":\"Malaysia\",\"code\":\"MY\"}]";
	assert(IPTV_curated_loadCountries(false, no_page, NULL) == 1 && fetches == 3);
	assert(IPTV_curated_loadCountries(false, no_page, NULL) == 1 && fetches == 3);
	// A cut refresh keeps the loaded list.
	body = "[{";
	assert(IPTV_curated_loadCountries(true, no_page, NULL) == -1 && fetches == 4);
	assert(IPTV_curated_get_country_count() == 1);

	printf("test_iptv_curated: OK\n");
	return 0;
}
