#include "settings_bootlogo.h"
#include "defines.h"
#include "api.h"
#include "config.h"
#include "ui_buttonhintbar.h"
#include "ui_confirmdialog.h"
#include "ui_menubar.h"
#include "utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <stdbool.h>
#include <unistd.h>
#include <msettings.h>

// ============================================
// Globals
// ============================================

static SDL_Surface** images;
static char** image_paths;
static int selected = 0;
static int count = 0;

// ============================================
// Image loading
// ============================================

static int loadImages(void) {
	char* device = getenv("DEVICE");
	char basepath[MAX_PATH];
	if (device && (exactMatch("brick", device) || exactMatch("brickpro", device) || exactMatch("smartpros", device))) {
		snprintf(basepath, sizeof(basepath), "%s/Tools/Settings.pak/bootlogo/brick/", PAKS_PATH);
	} else {
		snprintf(basepath, sizeof(basepath), "%s/Tools/Settings.pak/bootlogo/smartpro/", PAKS_PATH);
	}

	DIR* dir;
	struct dirent* ent;
	if ((dir = opendir(basepath)) != NULL) {
		while ((ent = readdir(dir)) != NULL) {
			if (strstr(ent->d_name, ".bmp") != NULL) {
				char path[MAX_PATH];
				snprintf(path, sizeof(path), "%s%s", basepath, ent->d_name);
				SDL_Surface* bmp = IMG_Load(path);
				if (bmp) {
					// each grown array is kept as soon as its realloc succeeds (the old block is gone then), so
					// one failing after the other leaves both valid for unloadImages
					SDL_Surface** new_images = realloc(images, sizeof(SDL_Surface*) * (count + 1));
					if (new_images)
						images = new_images;
					char** new_paths = new_images ? realloc(image_paths, sizeof(char*) * (count + 1)) : NULL;
					if (new_paths)
						image_paths = new_paths;
					char* path_copy = new_paths ? strdup(path) : NULL;
					if (!path_copy) {
						SDL_FreeSurface(bmp);
						break;
					}
					images[count] = bmp;
					image_paths[count] = path_copy;
					count++;
				}
			}
		}
		closedir(dir);
	} else {
		LOG_error("could not open bootlogo directory");
		if (CFG_getHaptics()) {
			VIB_triplePulse(5, 150, 200);
		}
		return 0;
	}
	return count;
}

static void unloadImages(void) {
	for (int i = 0; i < count; i++) {
		SDL_FreeSurface(images[i]);
		free(image_paths[i]);
	}
	free(images);
	free(image_paths);
	images = NULL;
	image_paths = NULL;
	selected = 0;
	count = 0;
}

// ============================================
// Bootlogo selector main loop
// ============================================

void bootlogo_run(SDL_Surface* screen) {
	loadImages();

	bool quit = false;
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	while (!quit && !app_quit) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justRepeated(BTN_LEFT)) {
			selected -= 1;
			if (selected < 0)
				selected = count - 1;
			dirty = true;
		} else if (PAD_justRepeated(BTN_RIGHT)) {
			selected += 1;
			if (selected >= count)
				selected = 0;
			dirty = true;
		} else if (PAD_justPressed(BTN_A) && count > 0) {
			if (UI_confirmModal(screen, "Set boot logo?", "The device restarts to apply it.", &app_quit, false, true)) {
				char* boot_path = "/mnt/boot/";
				// Escape the image path before it goes into the single-quoted
				// cp argument below (worst case each quote expands to 4 chars).
				char logo_path[MAX_PATH * 4];
				snprintf(logo_path, sizeof(logo_path), "%s", image_paths[selected]);
				escapeSingleQuotes(logo_path, sizeof(logo_path));
				// The partition is unmounted whether or not the copy worked, so the
				// next try can mount it again.
				char cmd[MAX_PATH * 4 + 256];
				snprintf(cmd, sizeof(cmd),
						 "mkdir -p %s && mount -t vfat /dev/mmcblk0p1 %s && "
						 "{ cp '%s' %s/bootlogo.bmp && sync; rc=$?; umount %s; exit $rc; }",
						 boot_path, boot_path, logo_path, boot_path, boot_path);
				if (system(cmd) == 0)
					system("reboot");
				else
					UI_confirmModalHints(screen, "Could not set the boot logo", "The boot partition could not be written.", (char*[]){"A", "OK", NULL},
										 &app_quit, false, true);
			}
			dirty = true;
		} else if (PAD_justPressed(BTN_B)) {
			quit = true;
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			GFX_clear(screen);

			if (count > 0) {
				SDL_Surface* image = images[selected];
				SDL_Rect image_rect = {
					screen->w / 2 - image->w / 2,
					screen->h / 2 - image->h / 2,
					image->w,
					image->h};
				SDL_BlitSurface(image, NULL, screen, &image_rect);
			}

			UI_renderMenuBar(screen, "Settings | Bootlogo");
			UI_renderButtonHintBar(screen, (char*[]){"LEFT/RIGHT", "SCROLL", "B", "BACK", "A", "SET", NULL});

			GFX_flip(screen);
			dirty = false;
		} else
			GFX_sync();
	}

	unloadImages();
}
