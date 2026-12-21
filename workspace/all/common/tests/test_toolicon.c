#include "../../nextui/toolicon.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char tmp[256];

static void makePak(const char* name) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", tmp, name);
	assert(mkdir(path, 0755) == 0);
}

// A PNG's signature and IHDR (all the header probe reads)
static void writeIcon(const char* pak, unsigned w, unsigned h) {
	unsigned char b[33] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
	for (int i = 0; i < 4; i++) {
		b[16 + i] = (unsigned char)(w >> (24 - 8 * i));
		b[20 + i] = (unsigned char)(h >> (24 - 8 * i));
	}
	b[24] = 8, b[25] = 6;
	char path[512];
	snprintf(path, sizeof(path), "%s/%s/icon.png", tmp, pak);
	FILE* f = fopen(path, "wb");
	assert(f && fwrite(b, 1, sizeof(b), f) == sizeof(b));
	fclose(f);
}

static int has(const char* pak) {
	char path[512], want[600];
	snprintf(path, sizeof(path), "%s/%s", tmp, pak);
	snprintf(want, sizeof(want), "%s/icon.png", path);
	const char* got = ToolIcon_fileFor(path);
	assert(!got || strcmp(got, want) == 0);
	return got != NULL;
}

int main(void) {
	snprintf(tmp, sizeof(tmp), "/tmp/nx_test_toolicon.XXXXXX");
	assert(mkdtemp(tmp));
	makePak("Plain.pak");
	makePak("Own Icon.pak");
	makePak("Bad.pak");
	makePak("Huge.pak");
	makePak("Folder");
	writeIcon("Own Icon.pak", 128, 128);
	writeIcon("Huge.pak", 5000, 10);
	writeIcon("Folder", 128, 128);
	char path[512];
	snprintf(path, sizeof(path), "%s/Bad.pak/icon.png", tmp);
	FILE* f = fopen(path, "w");
	assert(f && fputs("not an image", f) >= 0);
	fclose(f);

	assert(has("Own Icon.pak"));
	assert(!has("Plain.pak"));
	assert(!has("Bad.pak"));
	assert(!has("Huge.pak"));
	assert(!has("Folder")); // paks only
	assert(!has("Missing.pak"));
	assert(ToolIcon_fileFor(NULL) == NULL);
	assert(ToolIcon_fileFor("") == NULL);

	assert(ToolIcon_isIcon("/a/Own Icon.pak/icon.png"));
	assert(!ToolIcon_isIcon("/a/Folder/icon.png"));
	assert(!ToolIcon_isIcon("menu_icon_files.png"));

	writeIcon("Plain.pak", 64, 64);
	assert(!has("Plain.pak")); // looked up once: the copy shows after a new generation
	ToolIcon_forget();
	assert(has("Plain.pak"));

	for (int i = 0; i < 200; i++) { // more paks than slots
		char name[32];
		snprintf(name, sizeof(name), "None %d.pak", i);
		assert(!has(name));
	}
	assert(has("Own Icon.pak"));

	char cmd[600];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp);
	assert(system(cmd) == 0);
	printf("test_toolicon: ok\n");
	return 0;
}
