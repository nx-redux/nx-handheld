// Screen captures and the background PNG-save worker behind them.

#include "ma_internal.h"
#include "ma_screenshot.h"
#include "ma_menu.h"
#include "ma_present.h"
#include "config.h"
#include "map_alias.h"
#include "notification.h"
#include "png_write.h"
#include "shot_link.h"
#include "utils.h"
#include <time.h>

typedef struct {
	char* pixels;		  // raw GL capture (ABGR8888), or NULL when surface is set
	SDL_Surface* surface; // ready-to-save surface the worker owns, or NULL
	char* path;
	int w;
	int h;
} SaveImageArgs;

// Wraps a raw GL-capture pixel buffer (ABGR8888, GFX_GL_screenCapture's format)
// in an SDL_Surface converted to `format`. Frees the intermediate raw surface;
// caller still owns (and must free) `pixels`.
static SDL_Surface* rawCaptureToSurface(unsigned char* pixels, int w, int h, Uint32 format) {
	SDL_Surface* rawSurface = SDL_CreateRGBSurfaceWithFormatFrom(
		pixels, w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888);
	SDL_Surface* converted = rawSurface ? SDL_ConvertSurfaceFormat(rawSurface, format, 0) : NULL;
	SDL_FreeSurface(rawSurface);
	return converted;
}
static int save_screenshot_thread(void* data) {
	PWR_pinHelperThread(); // minarch_cpu_affinity=big -> SLOW set (no-op otherwise)
	SaveImageArgs* args = (SaveImageArgs*)data;
	SDL_Surface* converted = args->surface ? args->surface
										   : rawCaptureToSurface(args->pixels, args->w, args->h, SDL_PIXELFORMAT_ARGB8888);

	if (converted && converted->format->format != SDL_PIXELFORMAT_ARGB8888) {
		SDL_Surface* argb = SDL_ConvertSurfaceFormat(converted, SDL_PIXELFORMAT_ARGB8888, 0);
		SDL_FreeSurface(converted);
		converted = argb;
	}
	if (!converted) {
		SDL_Log("Failed to convert screenshot surface: %s", SDL_GetError());
	} else if (!PngWrite_saveARGB_toRGB(args->path, converted->pixels, converted->w, converted->h, converted->pitch, Z_BEST_SPEED)) {
		// zlib's fastest level: ~0.15 s for a 1280x720 frame where SDL_image took ~0.8 s (Smart Pro S)
		SDL_Log("Failed to save PNG: %s", args->path);
	}
	SDL_FreeSurface(converted);
	free(args->path);
	free(args->pixels);
	free(args);
	return 0;
}
static SDL_Thread* screenshotsavethread; // joined by Menu_waitScreenshotSave
// Hands `pixels` or `surface` (ownership passes here) to the PNG-save worker
// after any previous save finishes. Without memory for the hand-off the image
// is dropped; without a thread it is saved inline.
static void Menu_startImageSave(unsigned char* pixels, SDL_Surface* surface, int w, int h, const char* png_path) {
	SaveImageArgs* args = malloc(sizeof(SaveImageArgs));
	char* path = SDL_strdup(png_path);
	if (!args || !path) {
		SDL_Log("Out of memory saving %s", png_path);
		free(args);
		free(path);
		free(pixels);
		SDL_FreeSurface(surface);
		return;
	}
	args->pixels = pixels;
	args->surface = surface;
	args->w = w;
	args->h = h;
	args->path = path;
	Menu_waitScreenshotSave();
	screenshotsavethread = SDL_CreateThread(save_screenshot_thread, "SaveScreenshotThread", args);
	if (!screenshotsavethread)
		save_screenshot_thread(args); // frees args
}
// GL-captures the current frame, without notifications, and returns it as a converted SDL_Surface
// (caller owns and must SDL_FreeSurface it), or NULL on capture failure.
SDL_Surface* Menu_captureScreenSurface(Uint32 pixel_format) {
	Present_stop();
	int cw, ch;
	unsigned char* pixels = GFX_GL_screenCaptureClean(&cw, &ch); // no toasts baked into the picture
	if (!pixels)
		return NULL;
	SDL_Surface* converted = rawCaptureToSurface(pixels, cw, ch, pixel_format);
	free(pixels);
	return converted;
}
// GL-captures the current frame, without notifications, and hands it to the background PNG-save
// worker at `png_path`; waits for any previous save to finish first.
static bool Menu_queueScreenshotSave(const char* png_path) {
	Present_stop();
	int cw, ch;
	unsigned char* pixels = GFX_GL_screenCaptureClean(&cw, &ch);
	if (!pixels) {
		SDL_Log("Failed to capture screenshot");
		return false;
	}
	Menu_startImageSave(pixels, NULL, cw, ch, png_path);
	return true;
}
// Hands a copy of `surface` to the background PNG-save worker at `png_path`.
// The in-game menu runs at a capped CPU clock, and a shader's scanlines or
// LCD grid leave no flat runs for the encoder, so saving the full-screen slot
// preview inline stalled Save for several seconds with a shader on.
void Menu_queueSurfaceSave(SDL_Surface* surface, const char* png_path) {
	SDL_Surface* copy = SDL_ConvertSurface(surface, surface->format, 0);
	if (!copy) {
		SDL_Log("Failed to copy screenshot surface: %s", SDL_GetError());
		return;
	}
	Menu_startImageSave(NULL, copy, copy->w, copy->h, png_path);
}
// Blocks until a queued PNG save has finished writing, so its file can be read.
void Menu_waitScreenshotSave(void) {
	SDL_WaitThread(screenshotsavethread, NULL);
	screenshotsavethread = NULL;
}
void Menu_screenshot(void) {
	char rom_name[MAX_PATH]; // getDisplayName/MapAlias_forPath can write up to MAX_PATH
	getDisplayName(game.alt_name, rom_name);
	MapAlias_forPath(game.path, rom_name, sizeof(rom_name));

	time_t now = time(NULL);
	struct tm* t = localtime(&now);
	char buffer[100];
	strftime(buffer, sizeof(buffer), "%Y-%m-%d-%H-%M-%S", t);

	// Images/Screenshots, beside the L2+R2 daemon's shots, so the Image Viewer lists them
	mkdir_p(SCREENSHOTS_PATH);

	char png_path[MAX_PATH];
	if (snprintf(png_path, sizeof(png_path), "%s/%s.%s.png", SCREENSHOTS_PATH, rom_name, buffer) >= (int)sizeof(png_path))
		return; // a cut name would lose the .png
	// remember the game, for the Image Viewer's "Use as Game Art" (shot_link.h)
	if (Menu_queueScreenshotSave(png_path))
		ShotLink_write(png_path, game.path);

	// Show notification if enabled
	if (CFG_getNotifyScreenshot()) {
		Notification_push(NOTIFICATION_SETTING, "Screenshot saved", NULL);
	}
}
