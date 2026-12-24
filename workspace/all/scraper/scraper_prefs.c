// Artwork Manager download preferences: key=0|1 lines in
// creds_dir()/download.txt. Kept in its own TU so host tests can link it
// without the scraper's API/network stack.
#include "scraper_prefs.h"
#include "scraper_core.h" // creds_dir
#include "settings_kv.h"
#include "utils.h" // mkdir_p, writeFileAtomic

#include <stdio.h>
#include <string.h>

void ScraperPrefs_loadFrom(const char* path, ScraperPrefs* out) {
	out->box2d = out->wheel = out->mix = false;
	out->square = out->landscape = out->portrait = out->hero = true;
	out->browse_fetch = true;

	FILE* f = fopen(path, "r");
	if (!f)
		return;

	char line[128];
	while (fgets(line, sizeof(line), f)) {
		const char *key, *val_str;
		if (!settings_kv_split(line, &key, &val_str))
			continue;
		char* end = NULL;
		long val = strtol(val_str, &end, 10);
		if (end == val_str)
			continue;
		bool on = val == 1;
		if (strcmp(key, "box2d") == 0)
			out->box2d = on;
		else if (strcmp(key, "wheel") == 0)
			out->wheel = on;
		else if (strcmp(key, "mix") == 0)
			out->mix = on;
		else if (strcmp(key, "square") == 0)
			out->square = on;
		else if (strcmp(key, "landscape") == 0)
			out->landscape = on;
		else if (strcmp(key, "portrait") == 0)
			out->portrait = on;
		else if (strcmp(key, "hero") == 0)
			out->hero = on;
		else if (strcmp(key, "browse") == 0)
			out->browse_fetch = on;
	}
	fclose(f);
}

// Replaced whole (tmp + rename), never truncated in place: the scrape worker reads the file for each game while
// the Download options screen saves it, and a read of a half-written file turned every option off for that game.
bool ScraperPrefs_saveTo(const char* path, const ScraperPrefs* p) {
	char buf[192];
	int len = snprintf(buf, sizeof(buf),
					   "box2d=%d\nwheel=%d\nmix=%d\nsquare=%d\nlandscape=%d\nportrait=%d\nhero=%d\nbrowse=%d\n",
					   p->box2d, p->wheel, p->mix, p->square, p->landscape, p->portrait, p->hero, p->browse_fetch);
	return len > 0 && (size_t)len < sizeof(buf) && writeFileAtomic(path, buf, (size_t)len);
}

bool ScraperPrefs_isComplete(const ScraperPrefs* p, bool has_screenshot, bool has_boxart, bool has_mix) {
	return (has_screenshot || has_boxart) && (!p->mix || has_mix);
}

static void prefs_path(char* out, size_t out_size) {
	snprintf(out, out_size, "%s/download.txt", creds_dir());
}

void ScraperPrefs_load(ScraperPrefs* out) {
	char path[MAX_PATH];
	prefs_path(path, sizeof(path));
	ScraperPrefs_loadFrom(path, out);
}

bool ScraperPrefs_save(const ScraperPrefs* p) {
	mkdir_p(creds_dir());
	char path[MAX_PATH];
	prefs_path(path, sizeof(path));
	return ScraperPrefs_saveTo(path, p);
}
