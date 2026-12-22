// Host test for the pure parts of wget_fetch.h: the download-progress formatters
// and the file size read from a wget -S header dump.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../wget_fetch.h"

static const char* speed(int bps) {
	static char buf[32];
	strcpy(buf, "junk");
	wget_format_speed(bps, buf, sizeof(buf));
	return buf;
}

static const char* eta(int sec) {
	static char buf[32];
	strcpy(buf, "junk");
	wget_format_eta(sec, buf, sizeof(buf));
	return buf;
}

static long file_size(const char* dump) {
	FILE* f = tmpfile();
	assert(f);
	fputs(dump, f);
	rewind(f);
	long size = wget_headers_file_size(f);
	fclose(f);
	return size;
}

#define REDIRECT "  HTTP/1.1 302 Found\n  Content-Length: 77\n  Location: https://example.com/f.zip\n"
#define FULL "  HTTP/1.1 200 OK\n  Content-Type: application/zip\n  Content-Length: 50000\n"

static void test_file_size(void) {
	assert(file_size("") == 0);
	assert(file_size(FULL) == 50000);
	assert(file_size("HTTP/2 200\r\ncontent-length: 50000\r\n\r\n") == 50000);
	assert(file_size(REDIRECT) == 0);
	assert(file_size(REDIRECT FULL) == 50000);
	// chunked: no size, and the redirect's must not stand in for it
	assert(file_size(REDIRECT "  HTTP/1.1 200 OK\n  Transfer-Encoding: chunked\n") == 0);

	// resumed after a cut: the total, whichever header comes first
	assert(file_size(FULL "  HTTP/1.1 206 Partial Content\n  Content-Length: 20000\n"
						  "  Content-Range: bytes 30000-49999/50000\n") == 50000);
	assert(file_size(FULL "  HTTP/1.1 206 Partial Content\n  Content-Range: bytes 30000-49999/50000\n"
						  "  Content-Length: 20000\n") == 50000);
	// total unknown or not sent: the 200's size stands, and without a 200 there is none
	assert(file_size(FULL "  HTTP/1.1 206 Partial Content\n  Content-Length: 20000\n"
						  "  Content-Range: bytes 30000-49999/*\n") == 50000);
	assert(file_size(FULL "  HTTP/1.1 206 Partial Content\n  Content-Length: 20000\n") == 50000);
	assert(file_size("  HTTP/1.1 206 Partial Content\n  Content-Length: 20000\n"
					 "  Content-Range: bytes 30000-49999/*\n") == 0);
	assert(file_size("  HTTP/1.1 206 Partial Content\n  Content-Length: 20000\n") == 0);
	// the retry ignored the range and sent the whole file
	assert(file_size(FULL FULL) == 50000);

	// a refused retry keeps the 200's size
	assert(file_size(FULL "  HTTP/1.1 403 Forbidden\n  Content-Length: 300\n") == 50000);
	assert(file_size(FULL "  HTTP/1.1 416 Range Not Satisfiable\n  Content-Range: bytes */50000\n"
						  "  Content-Length: 0\n") == 50000);
}

int main(void) {
	test_file_size();

	assert(strcmp(speed(0), "") == 0);
	assert(strcmp(speed(-5), "") == 0);
	assert(strcmp(speed(512), "512 B/s") == 0);
	assert(strcmp(speed(1023), "1023 B/s") == 0);
	assert(strcmp(speed(1024), "1 KB/s") == 0);
	assert(strcmp(speed(1536 * 10), "15 KB/s") == 0);
	assert(strcmp(speed(1024 * 1024), "1.0 MB/s") == 0);
	assert(strcmp(speed(1024 * 1024 * 3 / 2), "1.5 MB/s") == 0);

	assert(strcmp(eta(0), "") == 0);
	assert(strcmp(eta(-1), "") == 0);
	assert(strcmp(eta(42), "42s") == 0);
	assert(strcmp(eta(60), "1:00") == 0);
	assert(strcmp(eta(125), "2:05") == 0);
	assert(strcmp(eta(3600), "1:00:00") == 0);
	assert(strcmp(eta(3723), "1:02:03") == 0);

	printf("test_wget_format: OK\n");
	return 0;
}
