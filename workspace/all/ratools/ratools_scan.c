#include "ratools_scan.h"
#include "../common/archive_util.h"
#include "../common/folder_tag.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

// "Game Boy (GB)" -> "GB"
bool rat_dir_tag(const char* dirname, char* tag, size_t n) {
	return folderTag(dirname, tag, n, FOLDER_TAG_TRUNCATE);
}

bool rat_skip_extension(const char* name) {
	const char* ext = strrchr(name, '.');
	if (!ext)
		return true;
	ext++;
	// raw/sub are only ever disc tracks (CD-DA / subchannel), never a game
	static const char* deny[] = {"txt", "dat", "png", "jpg", "jpeg", "bmp", "xml",
								 "db", "sav", "srm", "st", "cfg", "log", "bak",
								 "raw", "sub", NULL};
	for (int i = 0; deny[i]; i++)
		if (strcasecmp(ext, deny[i]) == 0)
			return true;
	return false;
}

// true if `name` is a raw disc track (bin/img/raw/sub) that belongs to a
// cue/gdi/ccd/toc index rather than being a game on its own.
bool rat_is_track_file(const char* name) {
	const char* ext = strrchr(name, '.');
	if (!ext)
		return false;
	ext++;
	static const char* tracks[] = {"bin", "img", "raw", "sub", NULL};
	for (int i = 0; tracks[i]; i++)
		if (strcasecmp(ext, tracks[i]) == 0)
			return true;
	return false;
}

bool rat_is_archive(const char* name) {
	const char* ext = strrchr(name, '.');
	return ext && (!strcasecmp(ext, ".zip") || !strcasecmp(ext, ".7z"));
}

bool rat_entry_is_rom(const char* name, size_t n) {
	size_t len = strlen(name);
	if (!len || name[len - 1] == '/' || len >= n)
		return false;
	const char* base = strrchr(name, '/');
	base = base ? base + 1 : name;
	return !rat_skip_extension(base) && !rat_is_archive(base);
}

typedef struct {
	char* entry;
	size_t n;
	long long* size;
	bool found;
} RatPickCtx;

static bool rat_pick_cb(const char* path, long long size, bool is_dir, void* ctx) {
	RatPickCtx* c = (RatPickCtx*)ctx;
	if (!is_dir && rat_entry_is_rom(path, c->n)) {
		snprintf(c->entry, c->n, "%s", path);
		*c->size = size >= 0 ? size : 0;
		c->found = true;
		return false;
	}
	return true;
}

bool rat_7z_pick_entry(FILE* listing, char* entry, size_t n, long long* size) {
	RatPickCtx ctx = {.entry = entry, .n = n, .size = size, .found = false};
	Archive_parse7zSlt(listing, rat_pick_cb, &ctx);
	return ctx.found;
}

void rat_launch_core(const char* launch_path, char* out, size_t n) {
	out[0] = '\0';
	FILE* f = fopen(launch_path, "r");
	if (!f)
		return;
	char line[512];
	char fallback[64] = {0};
	while (fgets(line, sizeof(line), f)) {
		const char* p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (strncmp(p, "EMU_EXE=", 8) == 0) {
			p += 8;
			if (*p == '"' || *p == '\'')
				p++;
			size_t len = strcspn(p, "\"' \t\r\n;");
			if (len && len < n && !memchr(p, '$', len)) {
				memcpy(out, p, len);
				out[len] = '\0';
				break;
			}
		}
		const char* so = strstr(line, "_libretro.so");
		if (so && !fallback[0]) {
			const char* b = so;
			while (b > line && b[-1] != '/' && b[-1] != '"' && b[-1] != '\'' && b[-1] != ' ')
				b--;
			size_t len = (size_t)(so - b);
			if (len && len < sizeof(fallback) && !memchr(b, '$', len)) {
				memcpy(fallback, b, len);
				fallback[len] = '\0';
			}
		}
	}
	fclose(f);
	if (!out[0] && fallback[0])
		snprintf(out, n, "%s", fallback);
}
