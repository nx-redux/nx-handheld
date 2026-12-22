// Host test for the string helpers in utils.c: replaceString, the shell
// single-quote helpers, trimString, removeExtension, putInt, getFile and hide. Built with
// AddressSanitizer by run_tests.sh; heap buffers are sized exactly so an
// over-read or over-write fails loudly.
#include "../utils.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// Returns a heap copy of s in a buffer of exactly `size` bytes.
static char* heap_buf(const char* s, size_t size) {
	char* b = malloc(size);
	assert(b && strlen(s) < size);
	strcpy(b, s);
	return b;
}

// Regression: the recursion passed the full buf_size after advancing the
// pointer, so a second match could write past the buffer.
static void test_replace_string(void) {
	char* b = heap_buf("ab'cd'e", 12);
	assert(replaceString(b, 12, "'", "'\\''") == -1);
	free(b);

	b = heap_buf("ab'cd'e", 14);
	assert(replaceString(b, 14, "'", "'\\''") == 2);
	assert(strcmp(b, "ab'\\''cd'\\''e") == 0);
	free(b);

	b = heap_buf("aXbXc", 6);
	assert(replaceString(b, 6, "X", "") == 2);
	assert(strcmp(b, "abc") == 0);
	assert(replaceString(b, 6, "Q", "zz") == 0);
	assert(replaceString(b, 6, "", "zz") == 0);
	free(b);
}

static void test_escape_single_quotes(void) {
	char* b = heap_buf("Link's Awakening", 32);
	assert(strcmp(escapeSingleQuotes(b, 32), "Link'\\''s Awakening") == 0);
	free(b);

	// Too small: emptied, never half-escaped (an unbalanced quote).
	b = heap_buf("a'b'c'd", 12);
	assert(strcmp(escapeSingleQuotes(b, 12), "") == 0);
	free(b);

	// Exact fit.
	b = heap_buf("''", 9);
	assert(strcmp(escapeSingleQuotes(b, 9), "'\\'''\\''") == 0);
	free(b);
}

// Runs `printf %s <quoted>` through sh and checks the round trip.
static void assert_roundtrip(const char* raw) {
	char* q = shellQuoteAlloc(raw);
	assert(q);
	char cmd[1024];
	snprintf(cmd, sizeof(cmd), "printf %%s %s", q);
	FILE* p = popen(cmd, "r");
	assert(p);
	char out[512] = {0};
	size_t n = fread(out, 1, sizeof(out) - 1, p);
	out[n] = '\0';
	pclose(p);
	assert(strcmp(out, raw) == 0);
	free(q);
}

static void test_shell_quote(void) {
	// Regression: http.c/scraper_api.c allocated 3 bytes per quote for a
	// 4-byte (net) expansion.
	char* q = shellQuoteAlloc("'''");
	assert(strcmp(q, "''\\'''\\'''\\'''") == 0);
	free(q);
	q = shellQuoteAlloc(NULL);
	assert(strcmp(q, "''") == 0);
	free(q);

	assert_roundtrip("Legend of Zelda, The - Link's Awakening");
	assert_roundtrip("'; rm -rf /tmp/nope; '");
	assert_roundtrip("$(echo no) `echo no` \"x\" \\ end'");
	assert_roundtrip("");

	char dst[8];
	assert(shellEscapeQuotes(dst, sizeof(dst), "a'b") == 6);
	assert(strcmp(dst, "a'\\''b") == 0);
	assert(shellEscapeQuotes(dst, sizeof(dst), "a''b") == -1);
	assert(dst[0] == '\0');
	assert(shellEscapeQuotes(dst, sizeof(dst), "1234567") == 7);
	assert(shellEscapeQuotes(dst, sizeof(dst), "12345678") == -1);
}

// Regression: an empty or all-separator string walked past its terminator.
static void test_trim_string(void) {
	char out[16];
	char* b = heap_buf("", 1);
	assert(trimString(out, sizeof(out), b, true) == 1 && out[0] == '\0');
	free(b);
	b = heap_buf("  ,{} ", 7);
	assert(trimString(out, sizeof(out), b, false) == 1 && out[0] == '\0');
	free(b);
	b = heap_buf("  \"abc\" ,", 10);
	trimString(out, sizeof(out), b, true);
	assert(strcmp(out, "abc") == 0);
	free(b);
	b = heap_buf("  hello world  ", 16);
	trimString(out, 6, b, false);
	assert(strcmp(out, "hello") == 0);
	free(b);
}

// Regression: a name ending in '.' read one byte past the copy.
static void test_remove_extension(void) {
	char* r = removeExtension("Game.");
	assert(strcmp(r, "Game.") == 0);
	free(r);
	r = removeExtension("Game.gba");
	assert(strcmp(r, "Game") == 0);
	free(r);
	r = removeExtension("a.b");
	assert(strcmp(r, "a.b") == 0); // one-char extension kept
	free(r);
	r = removeExtension("Mr. Driller");
	assert(strcmp(r, "Mr. Driller") == 0);
	free(r);
}

static void test_put_int(void) {
	char path[64];
	snprintf(path, sizeof(path), "/tmp/nx_test_putint_%d", (int)getpid());
	putInt(path, INT_MIN);
	assert(getInt(path) == INT_MIN);
	putInt(path, 2000000000);
	assert(getInt(path) == 2000000000);
	unlink(path);
}

// getFile ends the text at the bytes read: a file whose reported size is not
// its length (a FIFO here, sysfs on the device) must not leave stale bytes.
static void test_get_file(void) {
	char path[64];
	snprintf(path, sizeof(path), "/tmp/nx_test_getfile_%d", (int)getpid());
	unlink(path);
	assert(mkfifo(path, 0600) == 0);
	pid_t child = fork();
	assert(child >= 0);
	if (child == 0) {
		FILE* f = fopen(path, "w");
		fputs("42%", f);
		fclose(f);
		_exit(0);
	}
	char buf[16];
	memset(buf, 'X', sizeof(buf));
	getFile(path, buf, sizeof(buf));
	waitpid(child, NULL, 0);
	unlink(path);
	assert(strcmp(buf, "42%") == 0);

	putInt(path, 123456);
	getFile(path, buf, 4); // cut to the buffer
	assert(strcmp(buf, "123") == 0);
	unlink(path);
}

// writeFileAtomic + allocFile, including a path past the old MAX_PATH temp
// buffer (which used to cut the ".tmp" name).
static void test_write_file_atomic(void) {
	char dir[700];
	int n = snprintf(dir, sizeof(dir), "/tmp/nx_test_wfa_%d", (int)getpid());
	for (int part = 0; part < 6; part++) { // 6 x 100-character components
		dir[n++] = '/';
		for (int i = 0; i < 99; i++)
			dir[n++] = 'd';
	}
	dir[n] = '\0';
	char mk[720];
	snprintf(mk, sizeof(mk), "mkdir -p '%s'", dir);
	assert(system(mk) == 0);
	char path[800];
	snprintf(path, sizeof(path), "%s/file.cfg", dir);
	assert(strlen(path) > 512);
	assert(writeFileAtomic(path, "abc", 3));
	char* s = allocFile(path);
	assert(s && strcmp(s, "abc") == 0);
	free(s);
	char tmp[820];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	assert(access(tmp, F_OK) != 0); // renamed away
	assert(writeFileAtomic(path, "", 0));
	s = allocFile(path);
	assert(s && s[0] == '\0');
	free(s);
	unlink(path);
	char rm[760];
	snprintf(rm, sizeof(rm), "rm -rf /tmp/nx_test_wfa_%d", (int)getpid());
	assert(system(rm) == 0);
}

// ROM patch files (#358) stay out of the game lists, like dot files, .disabled files and map.txt; ROMs do not.
static void test_hide(void) {
	char* hidden[] = {".hidden.gba", "Game.gba.disabled", "map.txt", "Hack.ips", "Hack.IPS", "Hack.ups", "Hack.bps", "Hack.xdelta"};
	for (size_t i = 0; i < sizeof(hidden) / sizeof(hidden[0]); i++)
		assert(hide(hidden[i]));
	char* shown[] = {"Game.gba", "Game.sfc", "Game (Disc 1).cue", "Game.m3u", "ips.gba", "Game.zip"};
	for (size_t i = 0; i < sizeof(shown) / sizeof(shown[0]); i++)
		assert(!hide(shown[i]));
}

int main(void) {
	test_replace_string();
	test_escape_single_quotes();
	test_shell_quote();
	test_trim_string();
	test_remove_extension();
	test_put_int();
	test_get_file();
	test_write_file_atomic();
	test_hide();
	printf("test_utils_strings: OK\n");
	return 0;
}
