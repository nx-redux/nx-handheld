#include "scraper_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "api.h" // LOG_warn
#include "utils.h"
#include "scraper_api.h"
#include "scraper_compositor.h"
#include "scraper_info.h"
#include "scraper_libretro.h"
#include "scraper_prefs.h"
#include "scraper_sgdb.h"
#include "scraper_sources.h"

// Up to this size, full colour: the 2D box art and the wheel, big enough for the Backdrop item slot and the List box
#define FULL_COLOUR_MAX_W COMPOSITOR_LIST_ART_MAX_W
#define FULL_COLOUR_MAX_H COMPOSITOR_LIST_ART_MAX_H

// Per-slot pixel caps for SteamGridDB artwork (matching mobile ArtCaps; never upscaled).
static void sgdbCapFor(SgdbSlot slot, int* max_w, int* max_h) {
	switch (slot) {
	case SGDB_SLOT_SQUARE:
		*max_w = 512;
		*max_h = 512;
		break;
	case SGDB_SLOT_LANDSCAPE:
		*max_w = 920;
		*max_h = 430;
		break;
	case SGDB_SLOT_PORTRAIT:
		*max_w = 400;
		*max_h = 600;
		break;
	case SGDB_SLOT_HERO:
		*max_w = 1920;
		*max_h = 620;
		break;
	default:
		*max_w = FULL_COLOUR_MAX_W;
		*max_h = FULL_COLOUR_MAX_H;
		break;
	}
}

// Scale `image_path` on its own and save it under .media/<variant>/: fitted to 640x480 as a 256-colour PNG, or with
// `full_colour` shrunk to fit 480x576 (never grown) as a 32-bit RGBA PNG. True when saved.
static bool saveVariant(const char* image_path, const char* out_png, const char* variant, bool full_colour) {
	if (!image_path)
		return false;

	char variant_path[MAX_PATH];
	Scraper_variantPath(out_png, variant, variant_path, sizeof(variant_path));

	SDL_Surface* single = full_colour ? Compositor_createUpTo(image_path, FULL_COLOUR_MAX_W, FULL_COLOUR_MAX_H)
									  : Compositor_createSingle(image_path);
	if (!single) {
		LOG_warn("Scraper: could not build %s variant for %s\n", variant, out_png);
		return false;
	}
	// Both savers create the parent directory.
	bool saved = full_colour ? Compositor_savePNGRGBA(single, variant_path) : Compositor_savePNG(single, variant_path);
	if (!saved)
		LOG_warn("Scraper: could not save %s\n", variant_path);
	SDL_FreeSurface(single);
	return saved;
}

// Fit `image_path` within max_w x max_h (never grown) and save under .media/<variant>/.
static bool saveFittedVariant(const char* image_path, const char* out_png, const char* variant,
							  int max_w, int max_h, bool full_colour) {
	if (!image_path)
		return false;

	char variant_path[MAX_PATH];
	Scraper_variantPath(out_png, variant, variant_path, sizeof(variant_path));

	SDL_Surface* img = Compositor_createUpTo(image_path, max_w, max_h);
	if (!img) {
		LOG_warn("Scraper: could not build %s variant for %s\n", variant, out_png);
		return false;
	}
	bool saved = full_colour ? Compositor_savePNGRGBA(img, variant_path) : Compositor_savePNG(img, variant_path);
	if (!saved)
		LOG_warn("Scraper: could not save %s\n", variant_path);
	SDL_FreeSurface(img);
	return saved;
}

// Name used for title-based searches (SteamGridDB): folder name for folder games, else stem of filename.
static void searchNameFor(const char* filename, const char* rom_path, bool folder_game,
						  char* out, size_t out_size) {
	out[0] = '\0';
	if (folder_game && rom_path && rom_path[0]) {
		char tmp[MAX_PATH];
		snprintf(tmp, sizeof(tmp), "%s", rom_path);
		char* slash = strrchr(tmp, '/');
		if (slash) {
			*slash = '\0';
			char* prev = strrchr(tmp, '/');
			snprintf(out, out_size, "%s", prev ? prev + 1 : tmp);
			if (out[0])
				return;
		}
	}
	if (filename) {
		snprintf(out, out_size, "%s", filename);
		char* dot = strrchr(out, '.');
		if (dot && dot != out)
			*dot = '\0';
	}
}

ScrapeResult scrapeOne(const char* filename, const char* rom_path, const char* tag,
					   int system_id, bool folder_game, const char* out_png,
					   ScrapeProgressCb cb, void* userdata) {
	mkdir_p(TMP_DIR);

	ScraperPrefs prefs;
	ScraperPrefs_load(&prefs);

	if (cb)
		cb("searching", userdata);

	char ss_path[512] = "", box_path[512] = "", box2d_path[512] = "", wheel_path[512] = "";
	bool has_ss = false, has_box = false, has_box2d = false, has_wheel = false;
	bool saved_ss = false, saved_box = false, saved_box2d = false, saved_wheel = false;
	bool saved_sgdb_any = false;
	bool attempted_download = false;

	// ---- Source 1: ScreenScraper ----
	ScraperGameInfo info;
	memset(&info, 0, sizeof(info));
	bool ss_found = false;
	if (ScraperAPI_hasDevCredentials() && system_id >= 0) {
		ss_found = ScraperAPI_search(filename, rom_path, system_id, &info);
	}

	if (ss_found) {
		if (cb)
			cb("downloading", userdata);
		attempted_download = true;

		if (info.screenshot_url[0]) {
			snprintf(ss_path, sizeof(ss_path), "%s/screenshot.png", TMP_DIR);
			has_ss = ScraperAPI_downloadFile(info.screenshot_url, ss_path);
		}
		if (info.boxart_url[0]) {
			snprintf(box_path, sizeof(box_path), "%s/boxart.png", TMP_DIR);
			has_box = ScraperAPI_downloadFile(info.boxart_url, box_path);
		}
		if (prefs.box2d && info.boxart2d_url[0]) {
			snprintf(box2d_path, sizeof(box2d_path), "%s/boxart2d.png", TMP_DIR);
			has_box2d = ScraperAPI_downloadFile(info.boxart2d_url, box2d_path);
		}
		if (ScraperPrefs_wantWheel(&prefs) && info.wheel_url[0]) {
			snprintf(wheel_path, sizeof(wheel_path), "%s/wheel.png", TMP_DIR);
			has_wheel = ScraperAPI_downloadFile(info.wheel_url, wheel_path);
		}

		if (has_ss || has_box || has_box2d || has_wheel) {
			if (cb)
				cb("saving", userdata);
			if (has_ss)
				saved_ss = saveVariant(ss_path, out_png, "screenshot", false);
			if (has_box)
				saved_box = saveVariant(box_path, out_png, "boxart", false);
			if (has_box2d)
				saved_box2d = saveVariant(box2d_path, out_png, "boxart2d", true);
			if (has_wheel)
				saved_wheel = saveVariant(wheel_path, out_png, "wheel", true);
		}
	}

	// ---- Source 2: libretro-thumbnails (fills missing screenshot & 2D box art) ----
	bool need_lr_snap = !saved_ss;
	bool need_lr_box = (!saved_box && !saved_box2d) || (prefs.box2d && !saved_box2d);
	if ((need_lr_snap || need_lr_box) && !ScraperSources_libretroStopped()) {
		if (!attempted_download && cb)
			cb("searching", userdata);

		if (need_lr_snap) {
			snprintf(ss_path, sizeof(ss_path), "%s/screenshot.png", TMP_DIR);
			if (ScraperSources_libretroDownload(tag, rom_path, filename, folder_game,
												LIBRETRO_FOLDER_SNAP, ss_path)) {
				has_ss = true;
				attempted_download = true;
				if (cb)
					cb("saving", userdata);
				saved_ss = saveVariant(ss_path, out_png, "screenshot", false);
			}
		}
		if (need_lr_box) {
			snprintf(box2d_path, sizeof(box2d_path), "%s/boxart2d.png", TMP_DIR);
			if (ScraperSources_libretroDownload(tag, rom_path, filename, folder_game,
												LIBRETRO_FOLDER_BOX, box2d_path)) {
				has_box2d = true;
				attempted_download = true;
				if (cb)
					cb("saving", userdata);
				saved_box2d = saveVariant(box2d_path, out_png, "boxart2d", true);
			}
		}
	}

	// ---- Source 3: SteamGridDB (square, landscape, portrait, hero, + wheel fallback) ----
	int sgdb_id = -1;
	bool want_sgdb[SGDB_SLOT_COUNT] = {
		prefs.square,
		prefs.landscape,
		prefs.portrait,
		prefs.hero,
		ScraperPrefs_wantWheel(&prefs) && !saved_wheel,
	};
	bool any_sgdb_wanted = false;
	for (int s = 0; s < SGDB_SLOT_COUNT; s++)
		if (want_sgdb[s])
			any_sgdb_wanted = true;

	if (any_sgdb_wanted && ScraperSources_hasSgdbKey() && !ScraperSources_sgdbStopped()) {
		char search_name[256];
		searchNameFor(filename, rom_path, folder_game, search_name, sizeof(search_name));
		if (cb && !attempted_download)
			cb("searching", userdata);
		sgdb_id = ScraperSources_sgdbFindGame(search_name);

		if (sgdb_id > 0) {
			for (int s = 0; s < SGDB_SLOT_COUNT; s++) {
				if (!want_sgdb[s] || ScraperSources_sgdbStopped())
					continue;
				char img_url[1024];
				if (!ScraperSources_sgdbBestUrl(sgdb_id, (SgdbSlot)s, img_url, sizeof(img_url)))
					continue;

				if (cb)
					cb("downloading", userdata);
				attempted_download = true;

				const char* variant = Sgdb_slotVariant((SgdbSlot)s);
				char tmp_img[512];
				if ((SgdbSlot)s == SGDB_SLOT_LOGO)
					snprintf(wheel_path, sizeof(wheel_path), "%s/wheel.png", TMP_DIR);
				snprintf(tmp_img, sizeof(tmp_img), "%s/sgdb_%s.img", TMP_DIR, variant);
				const char* dl_dest = ((SgdbSlot)s == SGDB_SLOT_LOGO) ? wheel_path : tmp_img;

				if (!ScraperAPI_downloadFile(img_url, dl_dest))
					continue;

				if (cb)
					cb("saving", userdata);
				int max_w = 0, max_h = 0;
				sgdbCapFor((SgdbSlot)s, &max_w, &max_h);
				bool full_colour = ((SgdbSlot)s == SGDB_SLOT_LOGO);
				if (saveFittedVariant(dl_dest, out_png, variant, max_w, max_h, full_colour)) {
					if ((SgdbSlot)s == SGDB_SLOT_LOGO) {
						has_wheel = true;
						saved_wheel = true;
					} else {
						saved_sgdb_any = true;
					}
				}
				if ((SgdbSlot)s != SGDB_SLOT_LOGO)
					remove(tmp_img);
			}
		}
	}

	// ---- Save ScreenScraper game details (.media/info/<base>.json) ----
	if (info.has_info)
		ScraperInfo_save(out_png, &info, sgdb_id);

	// ---- Local Mix composite ----
	const char* mix_box = has_box ? box_path : (has_box2d ? box2d_path : NULL);
	if (prefs.mix && (has_ss || mix_box)) {
		if (cb)
			cb("compositing", userdata);
		if (!Compositor_saveMix(has_ss ? ss_path : NULL, mix_box,
								has_wheel ? wheel_path : NULL, out_png))
			LOG_warn("Scraper: could not save the mix for %s\n", out_png);
	}

	if (has_ss)
		remove(ss_path);
	if (has_box)
		remove(box_path);
	if (has_box2d)
		remove(box2d_path);
	if (has_wheel)
		remove(wheel_path);

	bool any_saved = saved_ss || saved_box || saved_box2d || saved_wheel || saved_sgdb_any;
	if (any_saved)
		return SCRAPE_RESULT_OK;
	return attempted_download ? SCRAPE_RESULT_ERROR : SCRAPE_RESULT_NOTFOUND;
}
