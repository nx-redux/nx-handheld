// Host test for common/map_alias.c: MapAlias_forPath, MapAlias_readFile,
// MapAlias_lookupBuffer, and MapFile_setAlias/dropKey.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../map_alias.h"

static int fails = 0;
#define CHECK(cond, msg)               \
	do {                               \
		if (cond) {                    \
			printf("PASS: %s\n", msg); \
		} else {                       \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		}                              \
	} while (0)

static char root[64];

static void write_map(const char* text) {
	char path[128];
	snprintf(path, sizeof(path), "%s/map.txt", root);
	FILE* f = fopen(path, "w");
	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static bool alias_of(const char* file, char* alias, size_t size) {
	char path[256];
	snprintf(path, sizeof(path), "%s/%s", root, file);
	snprintf(alias, size, "unchanged");
	return MapAlias_forPath(path, alias, size);
}

int main(void) {
	char alias[256];

	strcpy(root, "/tmp/nx_test_map_alias.XXXXXX");
	if (!mkdtemp(root)) {
		perror("mkdtemp");
		return 1;
	}

	CHECK(!alias_of("1941.zip", alias, sizeof(alias)) && !strcmp(alias, "unchanged"), "no map.txt: no alias");

	write_map("1941.zip\t1941: Counter Attack\n\nmslug.zip\tMetal Slug\nnotab line\n");
	CHECK(alias_of("1941.zip", alias, sizeof(alias)) && !strcmp(alias, "1941: Counter Attack"), "tab-separated hit");
	CHECK(alias_of("mslug.zip", alias, sizeof(alias)) && !strcmp(alias, "Metal Slug"), "hit after an empty line");
	CHECK(!alias_of("1942.zip", alias, sizeof(alias)) && !strcmp(alias, "unchanged"), "miss leaves alias as is");
	CHECK(!alias_of("1941", alias, sizeof(alias)), "key must match the whole file name");
	CHECK(!alias_of("notab line", alias, sizeof(alias)), "a line without a tab never matches");

	write_map("a.zip\tAlpha\r\nb.zip\tBeta\r\n");
	CHECK(alias_of("a.zip", alias, sizeof(alias)) && !strcmp(alias, "Alpha"), "CRLF map: no trailing \\r");
	CHECK(alias_of("b.zip", alias, sizeof(alias)) && !strcmp(alias, "Beta"), "CRLF map: last line");

	write_map("c.zip\tGamma");
	CHECK(alias_of("c.zip", alias, sizeof(alias)) && !strcmp(alias, "Gamma"), "last line without a newline");

	write_map("d.zip\tFirst\nd.zip\tSecond\n");
	CHECK(alias_of("d.zip", alias, sizeof(alias)) && !strcmp(alias, "First"), "first match wins");

	write_map("col3.zip\tClean Name\textra col\nws.zip\tTrimmed   \ne.zip\t\nf.zip\t   \n");
	CHECK(alias_of("col3.zip", alias, sizeof(alias)) && !strcmp(alias, "Clean Name"), "3rd tab column stripped");
	CHECK(alias_of("ws.zip", alias, sizeof(alias)) && !strcmp(alias, "Trimmed"), "trailing whitespace stripped");
	CHECK(!alias_of("e.zip", alias, sizeof(alias)) && !strcmp(alias, "unchanged"), "empty alias skipped");
	CHECK(!alias_of("f.zip", alias, sizeof(alias)) && !strcmp(alias, "unchanged"), "whitespace-only alias skipped");

	// a path with no slash: no folder to look in, never an alias
	strcpy(alias, "unchanged");
	CHECK(!MapAlias_forPath("1941.zip", alias, sizeof(alias)) && !strcmp(alias, "unchanged"),
		  "path without a slash: no alias");

	// MapFile_setAlias / MapFile_dropKey round-trip
	char map_path[128];
	snprintf(map_path, sizeof(map_path), "%s/map.txt", root);
	CHECK(MapFile_setAlias(map_path, "new.zip", "New Title"), "setAlias appends");
	CHECK(alias_of("new.zip", alias, sizeof(alias)) && !strcmp(alias, "New Title"), "setAlias readable");
	CHECK(MapFile_setAlias(map_path, "new.zip", "Updated Title"), "setAlias updates");
	CHECK(alias_of("new.zip", alias, sizeof(alias)) && !strcmp(alias, "Updated Title"), "updated alias readable");
	MapFile_dropKey(map_path, "new.zip");
	CHECK(!alias_of("new.zip", alias, sizeof(alias)), "dropKey removes");

	char cmd[128];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
	(void)system(cmd);

	printf(fails ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", fails);
	return fails ? 1 : 0;
}
