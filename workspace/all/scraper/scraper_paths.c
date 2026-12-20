// Art-path helpers and the Reset artwork delete (per .media, and across Roms), split into their own TU so host tests
// can link them without the ScreenScraper API/network stack that scraper_core.c pulls in.
#include "scraper_core.h"
#include "scraper_scan.h"

#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

void Scraper_variantPath(const char* out_png, const char* variant,
						 char* out, size_t out_size) {
	if (!variant || !variant[0]) {
		snprintf(out, out_size, "%s", out_png);
		return;
	}

	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s", out_png);
	char* slash = strrchr(dir, '/');
	if (!slash) {
		snprintf(out, out_size, "%s/%s", variant, out_png);
		return;
	}
	*slash = '\0';
	snprintf(out, out_size, "%s/%s/%s", dir, variant, slash + 1);
}

// Whether a file name is a picture the art lookups read (ROM_artExists): .png, or a .jpg/.jpeg/.webp of the same name.
static bool isArtFile(const char* name) {
	static const char* exts[] = {".png", ".jpg", ".jpeg", ".webp"};
	const char* dot = strrchr(name, '.');
	for (size_t i = 0; dot && dot != name && i < sizeof(exts) / sizeof(exts[0]); i++)
		if (strcasecmp(dot, exts[i]) == 0)
			return true;
	return false;
}

static bool isJsonFile(const char* name) {
	const char* dot = strrchr(name, '.');
	return dot && dot != name && strcasecmp(dot, ".json") == 0;
}

// Delete every picture (or .json when json_only) directly inside one folder. Returns the count deleted.
static int deleteIn(const char* dir_path, bool json_only) {
	int deleted = 0;
	DIR* dir = opendir(dir_path);
	if (!dir)
		return 0;
	struct dirent* entry;
	while ((entry = readdir(dir)) != NULL) {
		if (entry->d_name[0] == '.')
			continue;
		if (json_only ? !isJsonFile(entry->d_name) : !isArtFile(entry->d_name))
			continue;
		char art_path[MAX_PATH + 256];
		snprintf(art_path, sizeof(art_path), "%s/%s", dir_path, entry->d_name);
		if (remove(art_path) == 0)
			deleted++;
	}
	closedir(dir);
	return deleted;
}

int Scraper_deleteMediaArtwork(const char* media_path) {
	static const char* variants[] = {
		"screenshot",
		"boxart",
		"boxart2d",
		"wheel",
		"mix",
		"square",
		"landscape",
		"portrait",
		"hero",
	};
	int deleted = 0;
	for (size_t v = 0; v < sizeof(variants) / sizeof(variants[0]); v++) {
		char variant_path[MAX_PATH];
		snprintf(variant_path, sizeof(variant_path), "%s/%s", media_path, variants[v]);
		deleted += deleteIn(variant_path, false);
		rmdir(variant_path); // no-op unless it is now empty
	}
	char info_path[MAX_PATH];
	snprintf(info_path, sizeof(info_path), "%s/info", media_path);
	deleted += deleteIn(info_path, true);
	rmdir(info_path);
	return deleted;
}

static void deleteInMediaDir(const char* media, void* userdata) {
	*(int*)userdata += Scraper_deleteMediaArtwork(media);
}

int Scraper_deleteAllArtwork(const char* roms_root) {
	int deleted = 0;
	Scan_eachMediaDir(roms_root, deleteInMediaDir, &deleted);
	return deleted;
}
