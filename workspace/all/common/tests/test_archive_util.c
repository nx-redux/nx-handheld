// Host test for archive_util.{c,h} (7z SLT parser, tool detection, 7z path resolution).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../archive_util.h"

typedef struct {
	char paths[4][64];
	long long sizes[4];
	bool dirs[4];
	int count;
	int stop_after;
} SltRec;

static bool rec_cb(const char* path, long long size, bool is_dir, void* ctx) {
	SltRec* r = (SltRec*)ctx;
	if (r->count < 4) {
		snprintf(r->paths[r->count], sizeof(r->paths[0]), "%s", path);
		r->sizes[r->count] = size;
		r->dirs[r->count] = is_dir;
		r->count++;
	}
	return r->stop_after == 0 || r->count < r->stop_after;
}

int main(void) {
	FILE* f = tmpfile();
	assert(f);
	fputs("Path = sub\nAttributes = D\nSize = 0\n\n"
		  "Path = sub/game.gb\r\nSize = 32768\r\nAttributes = A\r\n\r\n"
		  "Path = readme.txt\nSize = 120\n",
		  f);
	rewind(f);

	SltRec r;
	memset(&r, 0, sizeof(r));
	assert(Archive_parse7zSlt(f, rec_cb, &r));
	assert(r.count == 3);
	assert(strcmp(r.paths[0], "sub") == 0 && r.dirs[0] && r.sizes[0] == 0);
	assert(strcmp(r.paths[1], "sub/game.gb") == 0 && !r.dirs[1] && r.sizes[1] == 32768);
	assert(strcmp(r.paths[2], "readme.txt") == 0 && !r.dirs[2] && r.sizes[2] == 120);

	// Early stop
	rewind(f);
	memset(&r, 0, sizeof(r));
	r.stop_after = 2;
	assert(Archive_parse7zSlt(f, rec_cb, &r));
	assert(r.count == 2);
	fclose(f);

	assert(Archive_is7zTool("/mnt/SDCARD/.system/shared/bin/7zzs.aarch64"));
	assert(Archive_is7zTool("7zzs"));
	assert(!Archive_is7zTool("unzip"));
	assert(!Archive_is7zTool(NULL));

	char path[256];
	setenv("SYSTEM_PATH", "/custom/sys", 1);
	Archive_7zPath(path, sizeof(path));
	assert(strcmp(path, "/custom/sys/shared/bin/7zzs.aarch64") == 0);
	unsetenv("SYSTEM_PATH");
	setenv("SDCARD_PATH", "/custom/sd", 1);
	Archive_7zPath(path, sizeof(path));
	assert(strcmp(path, "/custom/sd/.system/shared/bin/7zzs.aarch64") == 0);

	// A lister that fails or is killed after some entries leaves a cut list, not a result
	char dir[] = "/tmp/nx_archive_XXXXXX";
	assert(mkdtemp(dir));
	char tool[64], list[64];
	snprintf(tool, sizeof(tool), "%s/7zzs", dir);
	snprintf(list, sizeof(list), "%s/list", dir);
	const char* ends[] = {"exit 0", "exit 2", "kill -9 $$"};
	for (int i = 0; i < 3; i++) {
		f = fopen(tool, "w");
		assert(f);
		fprintf(f, "#!/bin/sh\nprintf 'Path = a.cht\\nSize = 1\\n\\nPath = b.cht\\nSize = 1\\n\\n'\n%s\n", ends[i]);
		fclose(f);
		assert(chmod(tool, 0755) == 0);
		assert(Archive_writePathList(tool, "x.zip", list) == (i == 0));
	}
	unlink(tool);
	unlink(list);
	rmdir(dir);

	printf("test_archive_util: OK\n");
	return 0;
}
