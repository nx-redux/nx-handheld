// Host test for m3u_ext.{c,h} (attribute extraction, quote-aware title, >2048-byte line drain).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../m3u_ext.h"

#define PATH_ "/tmp/nx_fx_m3u_ext.m3u"

typedef struct {
	char uris[4][64];
	bool has_ext[4];
	int count;
	int stop_at;
} Rec;

static bool on_entry(const char* uri, const char* extinf, bool has_extinf, void* ctx) {
	(void)extinf;
	Rec* r = (Rec*)ctx;
	if (r->count < 4) {
		snprintf(r->uris[r->count], sizeof(r->uris[0]), "%s", uri);
		r->has_ext[r->count] = has_extinf;
		r->count++;
	}
	return r->stop_at == 0 || r->count < r->stop_at;
}

int main(void) {
	char out[16];
	const char* line = "#EXTINF:-1 tvg-logo=\"http://x/a.png\" group-title=\"News, World\",  Paris, France \r\n";

	assert(M3UExt_getAttr(line, "tvg-logo", out, sizeof(out)) == 1 && strcmp(out, "http://x/a.png") == 0);
	assert(M3UExt_getAttr(line, "tvg-logo", out, 8) == -1 && strcmp(out, "http://") == 0);
	assert(M3UExt_getAttr(line, "missing", out, sizeof(out)) == 0 && out[0] == '\0');

	char title[64];
	assert(M3UExt_getTitle(line, title, sizeof(title)) && strcmp(title, "Paris, France") == 0);
	assert(M3UExt_getTitle("#EXTINF:-1 group-title=\"News,Rome", title, sizeof(title)) && strcmp(title, "Rome") == 0);
	assert(M3UExt_getTitle("#EXTINF:-1,tvg-id=\"x\",Oslo", title, sizeof(title)) && strcmp(title, "Oslo") == 0);
	assert(!M3UExt_getTitle("#EXTINF:0", title, sizeof(title)) && title[0] == '\0');

	// Over-long #EXTINF (> 2048 bytes) is drained as a single line; early stop works.
	FILE* f = fopen(PATH_, "w");
	assert(f);
	fputs("#EXTM3U\n#EXTINF:-1 tvg-logo=\"", f);
	for (int i = 0; i < 3000; i++)
		fputc('a', f);
	fputs("\",Long\nhttp://host/1\n\n# comment\nhttp://host/2\n#EXTINF:0,Three\nhttp://host/3\n", f);
	fclose(f);

	Rec r;
	memset(&r, 0, sizeof(r));
	assert(M3UExt_parseFile(PATH_, on_entry, &r));
	assert(r.count == 3);
	assert(strcmp(r.uris[0], "http://host/1") == 0 && r.has_ext[0]);
	assert(strcmp(r.uris[1], "http://host/2") == 0 && !r.has_ext[1]);
	assert(strcmp(r.uris[2], "http://host/3") == 0 && r.has_ext[2]);

	memset(&r, 0, sizeof(r));
	r.stop_at = 2;
	assert(M3UExt_parseFile(PATH_, on_entry, &r));
	assert(r.count == 2);

	assert(!M3UExt_parseFile("/tmp/nx_missing_m3u_ext.m3u", on_entry, &r));
	remove(PATH_);
	printf("test_m3u_ext: OK\n");
	return 0;
}
