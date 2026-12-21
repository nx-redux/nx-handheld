#include "scraper_core.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "api.h" // LOG_warn
#include "art_fetch_mask.h"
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

void Scraper_removeStaleTmpDirs(void) {
	DIR* root = opendir(SCRAPER_TMP_ROOT);
	if (!root)
		return;
	struct dirent* ent;
	while ((ent = readdir(root))) {
		// a pid folder: digits only, at most 10 of them
		size_t len = strspn(ent->d_name, "0123456789");
		if (len == 0 || len > 10 || ent->d_name[len])
			continue;
		long pid = strtol(ent->d_name, NULL, 10);
		if (pid <= 0 || pid == (long)getpid() || kill((pid_t)pid, 0) == 0 || errno != ESRCH)
			continue;
		char dir[32];
		snprintf(dir, sizeof(dir), SCRAPER_TMP_ROOT "/%s", ent->d_name);
		// never follow a link out of the temp root
		struct stat st;
		if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
			continue;
		// only files are written into it
		DIR* d = opendir(dir);
		if (d) {
			struct dirent* f;
			while ((f = readdir(d))) {
				char file[MAX_PATH];
				snprintf(file, sizeof(file), "%s/%s", dir, f->d_name);
				unlink(file); // fails harmlessly on "." and ".."
			}
			closedir(d);
		}
		rmdir(dir);
	}
	closedir(root);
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

static bool variantOnDisk(const char* out_png, const char* variant) {
	char p[MAX_PATH];
	Scraper_variantPath(out_png, variant, p, sizeof(p));
	return ROM_artExists(p, sizeof(p));
}

static bool infoOnDisk(const char* out_png) {
	char p[MAX_PATH];
	Scraper_infoPath(out_png, p, sizeof(p));
	return p[0] && exists(p);
}

static bool fetchSgdbSlotToDisk(int sgdb_id, SgdbSlot slot, const char* out_png, char* saved_tmp_path,
								size_t tmp_size) {
	if (sgdb_id <= 0 || !ScraperSources_hasSgdbKey() || ScraperSources_sgdbStopped())
		return false;
	char img_url[1024];
	if (!ScraperSources_sgdbBestUrl(sgdb_id, slot, img_url, sizeof(img_url)))
		return false;
	const char* variant = Sgdb_slotVariant(slot);
	char tmp_img[512];
	snprintf(tmp_img, sizeof(tmp_img), "%s/w_sgdb_%s.img", TMP_DIR, variant);
	if (!ScraperAPI_downloadFile(img_url, tmp_img))
		return false;
	int max_w = 0, max_h = 0;
	sgdbCapFor(slot, &max_w, &max_h);
	bool ok = saveFittedVariant(tmp_img, out_png, variant, max_w, max_h, slot == SGDB_SLOT_LOGO);
	if (ok && saved_tmp_path && tmp_size > 0)
		snprintf(saved_tmp_path, tmp_size, "%s", tmp_img);
	else
		remove(tmp_img);
	return ok;
}

bool scrapeSlots(const char* filename, const char* rom_path, const char* tag,
				 int system_id, bool folder_game, const char* out_png, unsigned int slot_mask) {
	if (!filename || !rom_path || !out_png || slot_mask == 0)
		return false;

	mkdir_p(TMP_DIR);

	bool have_sq = variantOnDisk(out_png, "square");
	bool have_land = variantOnDisk(out_png, "landscape");
	bool have_port = variantOnDisk(out_png, "portrait");
	bool have_hero = variantOnDisk(out_png, "hero");
	bool have_box3d = variantOnDisk(out_png, "boxart");
	bool have_box2d = variantOnDisk(out_png, "boxart2d");
	bool have_ss = variantOnDisk(out_png, "screenshot");
	bool have_wheel = variantOnDisk(out_png, "wheel");
	bool have_mix = variantOnDisk(out_png, "mix");
	bool have_info = infoOnDisk(out_png);

	bool has_sgdb = ScraperSources_hasSgdbKey() && !ScraperSources_sgdbStopped();
	bool want_sq = (slot_mask & ARTMASK_SQUARE) && !have_sq && (has_sgdb || (!have_box2d && !have_ss));
	bool want_port = (slot_mask & ARTMASK_PORTRAIT) && !have_port && (has_sgdb || (!have_box2d && !have_ss));
	bool want_land = (slot_mask & ARTMASK_LANDSCAPE) && !have_land && (has_sgdb || (!have_hero && !have_ss));
	bool want_bg = (slot_mask & ARTMASK_BACKGROUND) && !have_hero && (has_sgdb || (!have_land && !have_ss));
	bool want_box3d = (slot_mask & ARTMASK_BOX3D) && !have_box3d && !have_box2d;
	bool want_box2d = (slot_mask & ARTMASK_BOX2D) && !have_box2d && !have_box3d;
	bool want_wheel = (slot_mask & ARTMASK_WHEEL) && !have_wheel;
	bool want_mix = (slot_mask & ARTMASK_MIX) && !have_mix;
	bool want_info = (slot_mask & ARTMASK_INFO) && !have_info;

	if (!want_sq && !want_port && !want_land && !want_bg && !want_box3d && !want_box2d &&
		!want_wheel && !want_mix && !want_info)
		return false;

	bool any_saved = false;
	char search_name[256];
	searchNameFor(filename, rom_path, folder_game, search_name, sizeof(search_name));

	// ---- Step 1: SteamGridDB first for square / portrait / landscape / hero ----
	int sgdb_id = -1;
	bool sgdb_looked_up = false;
	bool need_sgdb = (want_sq || want_port || want_land || want_bg) &&
					 ScraperSources_hasSgdbKey() && !ScraperSources_sgdbStopped();
	if (need_sgdb) {
		sgdb_id = ScraperSources_sgdbFindGame(search_name);
		sgdb_looked_up = true;
		if (sgdb_id > 0) {
			if (want_sq && fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_SQUARE, out_png, NULL, 0)) {
				have_sq = true;
				want_sq = false;
				any_saved = true;
			}
			if (want_port && fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_PORTRAIT, out_png, NULL, 0)) {
				have_port = true;
				want_port = false;
				any_saved = true;
			}
			if (want_land) {
				if (fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_LANDSCAPE, out_png, NULL, 0)) {
					have_land = true;
					want_land = false;
					any_saved = true;
				} else if (!have_hero && fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_HERO, out_png, NULL, 0)) {
					have_hero = true;
					want_land = false;
					want_bg = false;
					any_saved = true;
				}
			}
			if (want_bg) {
				if (fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_HERO, out_png, NULL, 0)) {
					have_hero = true;
					want_bg = false;
					any_saved = true;
				} else if (!have_land && fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_LANDSCAPE, out_png, NULL, 0)) {
					have_land = true;
					want_bg = false;
					any_saved = true;
				}
			}
		}
	}

	// ---- Step 2: Determine remaining ScreenScraper / libretro needs ----
	bool need_box2d_fallback = (want_sq || want_port || want_box2d) && !have_box2d;
	bool need_ss_fallback = ((want_land && !have_hero) || (want_bg && !have_land) || want_mix) && !have_ss;
	bool need_ss_api = ScraperAPI_hasDevCredentials() && system_id >= 0 &&
					   (want_info || want_box3d || want_wheel || want_mix || need_ss_fallback ||
						(need_box2d_fallback && ScraperSources_libretroStopped()));

	char tmp_ss[512] = "", tmp_box[512] = "", tmp_box2d[512] = "", tmp_wheel[512] = "";

	// When info/3D/wheel/mix aren't needed, try libretro first for 2D box art to save ScreenScraper quota.
	if (need_box2d_fallback && !need_ss_api && !ScraperSources_libretroStopped()) {
		snprintf(tmp_box2d, sizeof(tmp_box2d), "%s/w_box2d.png", TMP_DIR);
		if (ScraperSources_libretroDownload(tag, rom_path, filename, folder_game,
											LIBRETRO_FOLDER_BOX, tmp_box2d)) {
			if (saveVariant(tmp_box2d, out_png, "boxart2d", true)) {
				have_box2d = true;
				want_sq = false;
				want_port = false;
				want_box2d = false;
				any_saved = true;
			}
			remove(tmp_box2d);
			tmp_box2d[0] = '\0';
		}
	}

	// If square/portrait still missed both SGDB and libretro 2D box, fall back to screenshot as last option.
	if ((want_sq || want_port) && !have_box2d && !have_ss)
		need_ss_fallback = true;
	if (!need_ss_api && need_ss_fallback && ScraperAPI_hasDevCredentials() && system_id >= 0) {
		// Try libretro screenshot first when we don't need ScreenScraper info
		if (!ScraperSources_libretroStopped()) {
			snprintf(tmp_ss, sizeof(tmp_ss), "%s/w_ss.png", TMP_DIR);
			if (ScraperSources_libretroDownload(tag, rom_path, filename, folder_game,
												LIBRETRO_FOLDER_SNAP, tmp_ss)) {
				if (saveVariant(tmp_ss, out_png, "screenshot", false)) {
					have_ss = true;
					want_sq = want_port = want_land = want_bg = false;
					need_ss_fallback = false;
					any_saved = true;
				}
				remove(tmp_ss);
				tmp_ss[0] = '\0';
			}
		}
		if (need_ss_fallback)
			need_ss_api = true;
	}

	// ---- Step 3: ScreenScraper (at most one API lookup) ----
	if (need_ss_api) {
		ScraperGameInfo info;
		memset(&info, 0, sizeof(info));
		if (ScraperAPI_search(filename, rom_path, system_id, &info)) {
			if (want_info && info.has_info && ScraperInfo_save(out_png, &info, sgdb_id)) {
				have_info = true;
				any_saved = true;
			}
			if ((want_box3d || want_mix) && !have_box3d && info.boxart_url[0]) {
				snprintf(tmp_box, sizeof(tmp_box), "%s/w_box.png", TMP_DIR);
				if (ScraperAPI_downloadFile(info.boxart_url, tmp_box) &&
					saveVariant(tmp_box, out_png, "boxart", false)) {
					have_box3d = true;
					want_box3d = false;
					any_saved = true;
				} else {
					remove(tmp_box);
					tmp_box[0] = '\0';
				}
			}
			if ((want_sq || want_port || want_box2d) && !have_box2d && info.boxart2d_url[0]) {
				snprintf(tmp_box2d, sizeof(tmp_box2d), "%s/w_box2d.png", TMP_DIR);
				if (ScraperAPI_downloadFile(info.boxart2d_url, tmp_box2d) &&
					saveVariant(tmp_box2d, out_png, "boxart2d", true)) {
					have_box2d = true;
					want_sq = want_port = want_box2d = false;
					any_saved = true;
				} else {
					remove(tmp_box2d);
					tmp_box2d[0] = '\0';
				}
			}
			if ((want_wheel || want_mix) && !have_wheel && info.wheel_url[0]) {
				snprintf(tmp_wheel, sizeof(tmp_wheel), "%s/w_wheel.png", TMP_DIR);
				if (ScraperAPI_downloadFile(info.wheel_url, tmp_wheel) &&
					saveVariant(tmp_wheel, out_png, "wheel", true)) {
					have_wheel = true;
					want_wheel = false;
					any_saved = true;
				} else {
					remove(tmp_wheel);
					tmp_wheel[0] = '\0';
				}
			}
			// Last option for square/portrait, or fallback for landscape/background/mix
			bool still_want_ss = ((want_land && !have_hero) || (want_bg && !have_land) || want_mix ||
								  ((want_sq || want_port) && !have_box2d)) &&
								 !have_ss;
			if (still_want_ss && info.screenshot_url[0]) {
				snprintf(tmp_ss, sizeof(tmp_ss), "%s/w_ss.png", TMP_DIR);
				if (ScraperAPI_downloadFile(info.screenshot_url, tmp_ss) &&
					saveVariant(tmp_ss, out_png, "screenshot", false)) {
					have_ss = true;
					want_sq = want_port = want_land = want_bg = false;
					any_saved = true;
				} else {
					remove(tmp_ss);
					tmp_ss[0] = '\0';
				}
			}
		}
	}

	// ---- Step 4: Libretro fallbacks if ScreenScraper missed box2d or screenshot ----
	if (!ScraperSources_libretroStopped()) {
		if ((want_sq || want_port || want_box3d || want_box2d || (want_mix && !have_box3d)) && !have_box2d) {
			snprintf(tmp_box2d, sizeof(tmp_box2d), "%s/w_box2d.png", TMP_DIR);
			if (ScraperSources_libretroDownload(tag, rom_path, filename, folder_game,
												LIBRETRO_FOLDER_BOX, tmp_box2d) &&
				saveVariant(tmp_box2d, out_png, "boxart2d", true)) {
				have_box2d = true;
				want_sq = want_port = want_box3d = want_box2d = false;
				any_saved = true;
			} else {
				remove(tmp_box2d);
				tmp_box2d[0] = '\0';
			}
		}
		if (((want_land && !have_hero) || (want_bg && !have_land) || want_mix ||
			 ((want_sq || want_port) && !have_box2d)) &&
			!have_ss) {
			snprintf(tmp_ss, sizeof(tmp_ss), "%s/w_ss.png", TMP_DIR);
			if (ScraperSources_libretroDownload(tag, rom_path, filename, folder_game,
												LIBRETRO_FOLDER_SNAP, tmp_ss) &&
				saveVariant(tmp_ss, out_png, "screenshot", false)) {
				have_ss = true;
				any_saved = true;
			} else {
				remove(tmp_ss);
				tmp_ss[0] = '\0';
			}
		}
	}

	// ---- Step 5: SteamGridDB logo fallback if wheel/mix still needs a wheel ----
	if ((want_wheel || want_mix) && !have_wheel && ScraperSources_hasSgdbKey() && !ScraperSources_sgdbStopped()) {
		if (!sgdb_looked_up) {
			sgdb_id = ScraperSources_sgdbFindGame(search_name);
			sgdb_looked_up = true;
		}
		if (sgdb_id > 0 && fetchSgdbSlotToDisk(sgdb_id, SGDB_SLOT_LOGO, out_png, tmp_wheel, sizeof(tmp_wheel))) {
			have_wheel = true;
			any_saved = true;
		}
	}

	// ---- Step 6: Local Mix composite if requested ----
	if (want_mix && !have_mix) {
		char ss_p[MAX_PATH] = "", box_p[MAX_PATH] = "", wh_p[MAX_PATH] = "";
		const char* s_arg = tmp_ss[0] ? tmp_ss : NULL;
		const char* b_arg = tmp_box[0] ? tmp_box : (tmp_box2d[0] ? tmp_box2d : NULL);
		const char* w_arg = tmp_wheel[0] ? tmp_wheel : NULL;
		if (!s_arg && have_ss) {
			Scraper_variantPath(out_png, "screenshot", ss_p, sizeof(ss_p));
			if (ROM_artExists(ss_p, sizeof(ss_p)))
				s_arg = ss_p;
		}
		if (!b_arg && have_box3d) {
			Scraper_variantPath(out_png, "boxart", box_p, sizeof(box_p));
			if (ROM_artExists(box_p, sizeof(box_p)))
				b_arg = box_p;
		}
		if (!b_arg && have_box2d) {
			Scraper_variantPath(out_png, "boxart2d", box_p, sizeof(box_p));
			if (ROM_artExists(box_p, sizeof(box_p)))
				b_arg = box_p;
		}
		if (!w_arg && have_wheel) {
			Scraper_variantPath(out_png, "wheel", wh_p, sizeof(wh_p));
			if (ROM_artExists(wh_p, sizeof(wh_p)))
				w_arg = wh_p;
		}
		if ((s_arg || b_arg) && Compositor_saveMix(s_arg, b_arg, w_arg, out_png))
			any_saved = true;
	}

	if (tmp_ss[0])
		remove(tmp_ss);
	if (tmp_box[0])
		remove(tmp_box);
	if (tmp_box2d[0])
		remove(tmp_box2d);
	if (tmp_wheel[0])
		remove(tmp_wheel);

	return any_saved;
}
