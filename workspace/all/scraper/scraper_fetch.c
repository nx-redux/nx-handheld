#include "scraper_fetch.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "api.h"		  // SDL + GFX types; SDL_Init
#include "utils.h"		  // putFile
#include "scraper_core.h" // scrapeOne
#include "scraper_api.h"
#include "scraper_creds.h"
#include "scraper_libretro.h"
#include "scraper_sources.h"
#include "scraper_systems.h"

static const char* arg_after(int argc, char** argv, const char* key) {
	for (int i = 1; i < argc - 1; i++)
		if (strcmp(argv[i], key) == 0)
			return argv[i + 1];
	return NULL;
}

static void fetch_status_cb(const char* stage, void* userdata) {
	putFile((char*)userdata, (char*)stage); // userdata = status-file path
}

static bool isExcludedTag(const char* tag) {
	return strcasecmp(tag, "PORTS") == 0 || strcasecmp(tag, "CUSTOM") == 0 || strcasecmp(tag, "EXTRAS") == 0;
}

// Detect <dir>/<name>/<name>.cue|.m3u folder game from the ROM path.
static bool isFolderGamePath(const char* rom_path) {
	const char* slash = strrchr(rom_path, '/');
	if (!slash || slash == rom_path)
		return false;
	const char* base = slash + 1;
	const char* dot = strrchr(base, '.');
	if (!dot || (strcasecmp(dot, ".cue") != 0 && strcasecmp(dot, ".m3u") != 0))
		return false;
	size_t stem_len = (size_t)(dot - base);
	const char* parent_end = slash;
	const char* parent_start = parent_end - 1;
	while (parent_start > rom_path && *parent_start != '/')
		parent_start--;
	if (*parent_start == '/')
		parent_start++;
	return (size_t)(parent_end - parent_start) == stem_len &&
		   strncasecmp(parent_start, base, stem_len) == 0;
}

int run_headless_fetch(int argc, char* argv[]) {
	const char* rom = arg_after(argc, argv, "--fetch");
	const char* out = arg_after(argc, argv, "--out");
	const char* tag = arg_after(argc, argv, "--system");
	const char* status = arg_after(argc, argv, "--status");
	if (!rom || !out || !tag || !status) {
		fprintf(stderr,
				"usage: scraper.elf --fetch <rom> --out <png> --system <TAG> --status <file>\n");
		return 2;
	}

	// Headless init only — NO GFX_init/video. SDL_Init(0) is defensive; the
	// compositor uses software surfaces + SDL_image (lazy-init, like the GUI,
	// which never calls IMG_Init).
	SDL_Init(0);
	ScraperAPI_init();
	ScraperSources_init();

	ScraperCreds creds;
	ScraperCreds_load(&creds);
	ScraperAPI_setUserCredentials(creds.ss_user, creds.ss_pass);
	ScraperSources_setSgdbKey(creds.sgdb_key);

	int sid = ScraperSystems_getIdForRom(tag, rom);
	const char* lr_sys[LIBRETRO_MAX_SYSTEMS];
	bool has_lr = Libretro_systems(tag, rom, lr_sys) > 0;
	bool has_sgdb = ScraperSources_hasSgdbKey() && !isExcludedTag(tag);
	bool has_ss = ScraperAPI_hasDevCredentials() && sid >= 0;

	if (!has_ss && !has_lr && !has_sgdb) {
		putFile((char*)status, "error");
		ScraperSources_free();
		return 1;
	}

	putFile((char*)status, "searching");
	const char* fname = strrchr(rom, '/');
	fname = fname ? fname + 1 : rom;
	bool folder_game = isFolderGamePath(rom);

	ScrapeResult r = scrapeOne(fname, rom, tag, sid, folder_game, out, fetch_status_cb, (void*)status);
	ScraperSources_free();

	if (r == SCRAPE_RESULT_OK) {
		putFile((char*)status, "done");
		return 0;
	}
	if (r == SCRAPE_RESULT_NOTFOUND) {
		putFile((char*)status, "notfound");
		return 2;
	}
	putFile((char*)status, "error");
	return 1;
}
