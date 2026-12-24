#include "scraper_names.h"

#include <stdio.h>
#include <string.h>

#include "utils.h" // trimSortingMeta
#include "../common/folder_tag.h"

void Scraper_extractTag(const char* dirname, char* tag_out, int tag_size) {
	// up to the name's last ')'; a tag too long for tag_out is dropped
	folderTag(dirname, tag_out, (size_t)tag_size, FOLDER_TAG_LAST_CLOSE);
}

void Scraper_extractDisplayName(const char* dirname, char* name_out, int name_size) {
	(void)folderConsoleDisplay(dirname, false, name_out, (size_t)name_size);
}

void Scraper_mapKeyForGame(const ScanGame* g, char* dir, size_t dir_size,
						   char* key, size_t key_size) {
	if (g->folder_game) {
		// g->path is <parent>/<folder>/<folder>.cue; the listed entry is the
		// folder, so key on the folder name and look in <parent>/map.txt.
		char folder[SCAN_PATH_MAX];
		snprintf(folder, sizeof(folder), "%s", g->path);
		char* slash = strrchr(folder, '/');
		if (slash)
			*slash = '\0'; // -> <parent>/<folder>
		slash = strrchr(folder, '/');
		snprintf(key, key_size, "%s", slash ? slash + 1 : folder);
		if (slash)
			*slash = '\0'; // -> <parent>
		snprintf(dir, dir_size, "%s", folder);
	} else {
		snprintf(key, key_size, "%s", g->filename);
		snprintf(dir, dir_size, "%s", g->path);
		char* slash = strrchr(dir, '/');
		if (slash)
			*slash = '\0'; // -> parent dir of the ROM file
	}
}
