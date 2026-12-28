#include "settings_bootlogo.h"
#include "defines.h"
#include "api.h"
#include "config.h"
#include "image_probe.h"
#include "ui_buttonhintbar.h"
#include "ui_confirmdialog.h"
#include "ui_menubar.h"
#include "utils.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <stdbool.h>
#include <unistd.h>
#include <msettings.h>

// ============================================
// Globals
// ============================================

static char** image_paths;
static SDL_Surface* image; // the selected one: the full-screen logos take 2-3 MB each
static int selected = 0;
static int count = 0;

// ============================================
// Image loading
// ============================================

// A file whose size can't be read gives false.
static bool isLargerThanScreen(const char* path, SDL_Surface* screen) {
	int w = 0, h = 0;
	return ImageProbe_dimensions(path, &w, &h) && (w > screen->w || h > screen->h);
}

static void listImages(SDL_Surface* screen) {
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
			if (ent->d_name[0] == '.' || !suffixMatch(".bmp", ent->d_name))
				continue;
			{
				char path[MAX_PATH];
				snprintf(path, sizeof(path), "%s%s", basepath, ent->d_name);
				if (isLargerThanScreen(path, screen))
					continue;
				char** new_paths = realloc(image_paths, sizeof(char*) * (count + 1));
				if (!new_paths)
					break;
				image_paths = new_paths;
				image_paths[count] = strdup(path);
				if (!image_paths[count])
					break;
				count++;
			}
		}
		closedir(dir);
	} else {
		LOG_error("could not open bootlogo directory");
		if (CFG_getHaptics()) {
			VIB_triplePulse(5, 150, 200);
		}
	}
}

// Select index idx (wrapping) and load its image. A file that can't be read leaves the list, and the next one in dir
// (+1 or -1) takes its place.
static void selectImage(int idx, int dir) {
	if (image && count == 1)
		return;
	SDL_FreeSurface(image);
	image = NULL;
	while (count > 0) {
		selected = idx < 0 ? count - 1 : idx >= count ? 0
													  : idx;
		image = IMG_Load(image_paths[selected]);
		if (image)
			return;
		free(image_paths[selected]);
		count--;
		memmove(&image_paths[selected], &image_paths[selected + 1], sizeof(char*) * (count - selected));
		idx = dir < 0 ? selected - 1 : selected;
	}
	selected = 0;
}

static void unloadImages(void) {
	SDL_FreeSurface(image);
	image = NULL;
	for (int i = 0; i < count; i++)
		free(image_paths[i]);
	free(image_paths);
	image_paths = NULL;
	selected = 0;
	count = 0;
}

// ============================================
// Bootlogo selector main loop
// ============================================

void bootlogo_run(SDL_Surface* screen) {
	listImages(screen);
	selectImage(0, 1);

	bool quit = false;
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	while (!quit && !app_quit) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justRepeated(BTN_LEFT)) {
			selectImage(selected - 1, -1);
			dirty = true;
		} else if (PAD_justRepeated(BTN_RIGHT)) {
			selectImage(selected + 1, 1);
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
				if (system(cmd) == 0) {
					sync();
					PWR_powerOff(1);  // through the launch loop, which unmounts the card first
					system("reboot"); // only reached while power-off is disabled
				} else {
					UI_confirmModalHints(screen, "Could not set the boot logo", "The boot partition could not be written.", (char*[]){"A", "OK", NULL},
										 &app_quit, false, true);
				}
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

			if (image) {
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
	PAD_poll();
	PAD_reset();
}
