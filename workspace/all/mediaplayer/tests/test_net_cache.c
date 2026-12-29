// Host-compiled unit test for net_cache.c (wget stubbed).
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../common/net_cache.h"

// --- stub wget: "download" = write the URL string into filepath on a thread;
// a URL with "silent" gets no answer until the cancel, one with "fail" fails ---
static int g_wget_calls = 0;
static pthread_t g_worker;

static void* job_thread(void* arg) {
	WgetDownloadJob* job = arg;
	g_worker = pthread_self();
	while (strstr(job->url, "silent") && !job->cancel)
		usleep(1000);
	job->result = -1;
	if (!job->cancel && !strstr(job->url, "fail")) {
		FILE* f = fopen(job->filepath, "w");
		if (f) {
			fputs(job->url, f);
			fclose(f);
			job->result = (int)strlen(job->url);
		}
	}
	job->done = true;
	return NULL;
}

bool wget_job_start(WgetDownloadJob* job, const char* url, const char* filepath, int initial_progress) {
	g_wget_calls++;
	memset(job, 0, sizeof(*job));
	snprintf(job->url, sizeof(job->url), "%s", url);
	snprintf(job->filepath, sizeof(job->filepath), "%s", filepath);
	job->progress = initial_progress;
	return pthread_create(&job->thread, NULL, job_thread, job) == 0;
}

void wget_job_join(WgetDownloadJob* job) {
	pthread_join(job->thread, NULL);
}

// --- the page: runs on the caller's thread until the job is done ---
static pthread_t g_page;

static void wait_done(WgetDownloadJob* job, void* ctx) {
	g_page = pthread_self();
	(*(int*)ctx)++;
	while (!job->done)
		usleep(1000);
}

static void wait_cancel(WgetDownloadJob* job, void* ctx) {
	(void)ctx;
	job->cancel = true;
}

// B pressed in the frame the download ended
static void wait_done_then_cancel(WgetDownloadJob* job, void* ctx) {
	wait_done(job, ctx);
	job->cancel = true;
}

static void content(const char* p, char* out, size_t size) {
	FILE* f = fopen(p, "r");
	out[0] = '\0';
	if (f) {
		if (!fgets(out, (int)size, f))
			out[0] = '\0';
		fclose(f);
	}
}

static int exists(const char* p) {
	struct stat s;
	return stat(p, &s) == 0;
}

int main(void) {
	int pages = 0;
	char text[64];
	system("rm -rf /tmp/iptv-net-test");
	assert(NetCache_ensureDir("/tmp/iptv-net-test") == 0);
	assert(exists("/tmp/iptv-net-test"));
	assert(NetCache_ensureDir("/tmp/iptv-net-test") == 0); // idempotent

	const char* cache = "/tmp/iptv-net-test/c.json";

	// Miss -> downloads.
	g_wget_calls = 0;
	assert(NetCache_ensure("http://example/c.json", cache, false, wait_done, &pages) == 0);
	assert(g_wget_calls == 1);
	assert(exists(cache));
	assert(!exists("/tmp/iptv-net-test/c.json.tmp")); // temp renamed away
	assert(pages == 1 && !pthread_equal(g_page, g_worker));

	// Hit -> no download, no page.
	g_wget_calls = 0;
	assert(NetCache_ensure("http://example/c.json", cache, false, wait_done, &pages) == 0);
	assert(g_wget_calls == 0);
	assert(pages == 1);

	// force -> re-download even though cached.
	g_wget_calls = 0;
	assert(NetCache_ensure("http://example/c.json", cache, true, wait_done, &pages) == 0);
	assert(g_wget_calls == 1);

	// A cancel ends a download that gets no answer; a failure is told apart.
	// Both keep the cached file.
	assert(NetCache_ensure("http://silent/", cache, true, wait_cancel, NULL) == NET_CACHE_CANCELLED);
	assert(NetCache_ensure("http://late/", cache, true, wait_done_then_cancel, &pages) == NET_CACHE_CANCELLED);
	assert(NetCache_ensure("http://fail/", cache, true, wait_done, &pages) == -1);
	content(cache, text, sizeof(text));
	assert(strcmp(text, "http://example/c.json") == 0);
	assert(!exists("/tmp/iptv-net-test/c.json.tmp"));

	printf("test_net_cache: OK\n");
	return 0;
}
