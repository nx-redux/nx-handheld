// Host-compiled test of wget_fetch.c against a stand-in wget (a shell script on the
// fixture card, which stubs/sdroot point SHARED_BIN_PATH at): what a URL may be, and
// that a download always returns on a card that is or goes read-only.
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "stubs/api.h"
#define __API_H__ // wget_fetch.c finds the real api.h beside it first: keep it out
#define LOG_error(...) ((void)0)
#include "../wget_fetch.c"

#define DL_DIR "/tmp/nx_test_wget_fetch"
#define DL_FILE DL_DIR "/a b's.bin"
#define ARGS_FILE "/tmp/nx_test_wget_fetch.args"

// Writes its last two arguments to ARGS_FILE, then acts on the URL
static const char* fake_wget =
	"#!/bin/sh\n"
	"out=\n"
	"while [ $# -gt 2 ]; do [ \"$1\" = -O ] && out=$2; shift; done\n"
	"echo \"$1 $2\" >" ARGS_FILE "\n"
	"case \"$2\" in\n"
	"*/slow) sleep 6 ;;\n"
	"*/readonly) chmod 555 " DL_DIR "; exit 3 ;;\n"
	"esac\n"
	"echo '  HTTP/1.1 200 OK' >&2\n"
	"echo '  Content-Length: 5' >&2\n"
	"printf hello >\"$out\"\n";

static int present(const char* path) {
	return access(path, F_OK) == 0;
}

static void assert_args(const char* want) {
	char line[256] = "";
	FILE* f = fopen(ARGS_FILE, "r");
	assert(f && fgets(line, sizeof(line), f));
	fclose(f);
	line[strcspn(line, "\n")] = '\0';
	assert(strcmp(line, want) == 0);
	unlink(ARGS_FILE);
}

static void assert_no_markers(void) {
	assert(!present(DL_FILE ".done") && !present(DL_FILE ".headers") && !present(DL_FILE ".pid"));
}

static int download(const char* url) {
	return wget_download_file(url, DL_FILE, NULL, NULL, NULL, NULL);
}

static void test_urls(void) {
	uint8_t buf[64];
	uint8_t* body = NULL;
	assert(wget_fetch("http://x/a", buf, sizeof(buf)) == 5);
	assert_args("-- http://x/a");
	assert(wget_fetch_alloc("HTTPS://x/it's", 64, &body) == 5 && strcmp((char*)body, "hello") == 0);
	free(body);
	assert_args("-- HTTPS://x/it's");
	assert(wget_fetch_headers_noredirect("https://x/h", (char*)buf, sizeof(buf)) > 0);
	assert_args("-- https://x/h");
	assert(download("https://x/file") == 5);
	assert_args("-- https://x/file");
	assert_no_markers();

	// anything else never reaches wget
	static const char* bad[] = {"--output-file=/tmp/x", "-i/tmp/x", "file:///etc/passwd", "ftp://x/a", "x/a", ""};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		assert(wget_fetch(bad[i], buf, sizeof(buf)) == -1);
		assert(wget_fetch_alloc(bad[i], 64, &body) == -1 && !body);
		assert(wget_fetch_headers_noredirect(bad[i], (char*)buf, sizeof(buf)) == -1);
		assert(download(bad[i]) == -1);
		assert(!present(ARGS_FILE));
	}
}

static void test_readonly(void) {
	if (geteuid() == 0) {
		printf("SKIP test_wget_fetch read-only cases: root writes anywhere\n");
		return;
	}
	unlink(DL_FILE);
	// read-only from the start: wget is not even started
	assert(chmod(DL_DIR, 0555) == 0);
	assert(download("https://x/file") == -1);
	assert(!present(ARGS_FILE));
	assert(chmod(DL_DIR, 0755) == 0);
	// read-only while wget runs: it ends, but the done marker cannot be written
	assert(download("https://x/readonly") == -1);
	assert(!present(DL_FILE ".done"));
	assert(chmod(DL_DIR, 0755) == 0);
}

// Which limit applies; the 30 s of a missing PID file are not waited out here
static void test_gone_limit(void) {
	const char* pid_file = DL_FILE ".pid";
	assert(download_gone_limit(pid_file) == NO_PID_POLLS);
	FILE* f = fopen(pid_file, "w");
	assert(f && fclose(f) == 0);
	assert(download_gone_limit(pid_file) == 0); // empty
	f = fopen(pid_file, "w");
	assert(f && fprintf(f, "%ld\n", (long)getpid()) > 0 && fclose(f) == 0);
	assert(download_gone_limit(pid_file) == 0); // alive
	pid_t pid = fork();
	if (pid == 0)
		_exit(0);
	assert(pid > 0 && waitpid(pid, NULL, 0) == pid);
	f = fopen(pid_file, "w");
	assert(f && fprintf(f, "%ld\n", (long)pid) > 0 && fclose(f) == 0);
	assert(download_gone_limit(pid_file) == GONE_POLLS);
	unlink(pid_file);
}

// No data for longer than the limit of a dead download, but wget is alive
static void test_slow_start(void) {
	unlink(DL_FILE);
	assert(download("https://x/slow") == 5);
	assert_no_markers();
}

int main(void) {
	alarm(60); // a download that never returns fails the test
	assert(system("mkdir -p '" SHARED_BIN_PATH "' && rm -rf " DL_DIR " " ARGS_FILE " && mkdir " DL_DIR) == 0);
	FILE* f = fopen(SHARED_BIN_PATH "/wget", "w");
	assert(f && fputs(fake_wget, f) >= 0 && fclose(f) == 0);
	assert(chmod(SHARED_BIN_PATH "/wget", 0755) == 0);

	test_urls();
	test_gone_limit();
	test_readonly();
	test_slow_start();

	assert(system("rm -rf '" SHARED_BIN_PATH "/wget' " DL_DIR " " ARGS_FILE) == 0);
	printf("test_wget_fetch: OK\n");
	return 0;
}
