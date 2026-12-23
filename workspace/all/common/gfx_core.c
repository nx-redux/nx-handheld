#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "flip_schedule.h"
#include "rgba.h"
#include "config.h"
#include "utils.h"

#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void LOG_note(int level, const char* fmt, ...) {
	char buf[1024] = {0};
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	switch (level) {
#ifdef DEBUG
	case LOG_DEBUG:
		printf("[DEBUG] %s", buf);
		fflush(stdout);
		break;
#endif
	case LOG_INFO:
		printf("[INFO] %s", buf);
		fflush(stdout);
		break;
	case LOG_WARN:
		fprintf(stderr, "[WARN] %s", buf);
		fflush(stderr);
		break;
	case LOG_ERROR:
		fprintf(stderr, "[ERROR] %s", buf);
		fflush(stderr);
		break;
	default:
		break;
	}
}

uint32_t RGB_WHITE = 0;
uint32_t RGB_BLACK = 0;
uint32_t RGB_LIGHT_GRAY = 0;
uint32_t RGB_GRAY = 0;
uint32_t RGB_DARK_GRAY = 0;

static struct GFX_Context {
	SDL_Surface* screen;
	GFX_AssetSheet assets;
	GFX_AssetSheet assets_alt;
	bool assets_alt_tried;
	int mode;
	int vsync;
} gfx = {0};

uint32_t gfx_asset_rgbs[ASSET_COLORS] = {0};

static double current_fps = SCREEN_FPS;
static int fps_counter = 0;
PerfProfile perf = {0};

int currentshaderpass = 0;
int currentshadersrcw = 0;
int currentshadersrch = 0;
int currentshaderdstw = 0;
int currentshaderdsth = 0;
int currentshadertexw = 0;
int currentshadertexh = 0;

int should_rotate = 0;

// SDL/GL setup and first-frame construction are short, CPU-heavy bursts. Let UI
// apps use the device's available headroom, then restore the launcher's cap.

// Boost the cpufreq policy the platform actually caps (platform.h CPU_FREQ_BASE):
// on tg5050 that is the big cluster's cpu4, and cpu0's little cluster already sits
// at its ceiling, so a hardcoded cpu0 path was a silent no-op there. Platforms
// without a define fall back to cpu0.
#ifndef CPU_FREQ_BASE
#define CPU_FREQ_BASE "/sys/devices/system/cpu/cpu0/cpufreq"
#endif
#define STARTUP_CPU_MAX_PATH CPU_FREQ_BASE "/scaling_max_freq"
#define STARTUP_CPU_PEAK_PATH CPU_FREQ_BASE "/cpuinfo_max_freq"
#define STARTUP_CPU_BOOST_US 1000000

typedef struct {
	int restore_max;
	int peak_max;
	unsigned int generation;
	bool active;
} StartupBoost;

static pthread_mutex_t startup_boost_mutex = PTHREAD_MUTEX_INITIALIZER;
static StartupBoost startup_boost = {0};

static void GFX_finishStartupBoostLocked(void) {
	if (!startup_boost.active)
		return;
	if (getInt(STARTUP_CPU_MAX_PATH) == startup_boost.peak_max)
		putInt(STARTUP_CPU_MAX_PATH, startup_boost.restore_max);
	startup_boost.active = false;
	startup_boost.generation++;
}

static void GFX_finishStartupBoost(void) {
	pthread_mutex_lock(&startup_boost_mutex);
	GFX_finishStartupBoostLocked();
	pthread_mutex_unlock(&startup_boost_mutex);
}

// The app is taking over CPU policy itself (nextui's boot phase keeps the full
// range until launch.sh's init jobs finish — see nextui/cpu_policy.h): drop the
// boost bookkeeping WITHOUT touching scaling_max_freq, so the 1 s restore
// thread below cannot later undo whatever the app has set.
void GFX_endStartupBoost(void) {
	pthread_mutex_lock(&startup_boost_mutex);
	startup_boost.active = false;
	startup_boost.generation++;
	pthread_mutex_unlock(&startup_boost_mutex);
}

static void* GFX_restoreStartupCPUMax(void* arg) {
	unsigned int generation = (unsigned int)(uintptr_t)arg;
	usleep(STARTUP_CPU_BOOST_US);
	pthread_mutex_lock(&startup_boost_mutex);
	if (startup_boost.active && startup_boost.generation == generation) {
		if (getInt(STARTUP_CPU_MAX_PATH) == startup_boost.peak_max)
			putInt(STARTUP_CPU_MAX_PATH, startup_boost.restore_max);
		startup_boost.active = false;
	}
	pthread_mutex_unlock(&startup_boost_mutex);
	return NULL;
}

void GFX_startStartupBoost(int mode) {
	if (mode != MODE_MAIN || getenv("NEXTUI_DISABLE_STARTUP_BOOST") ||
		access(STARTUP_CPU_MAX_PATH, W_OK) != 0 || access(STARTUP_CPU_PEAK_PATH, R_OK) != 0)
		return;

	pthread_mutex_lock(&startup_boost_mutex);
	// An app may have boosted before its pre-video work (nextui: InitSettings is
	// ~0.45s on tg5050); GFX_init's own call then keeps that window instead of
	// dipping to the old cap and restarting the timer.
	if (startup_boost.active) {
		pthread_mutex_unlock(&startup_boost_mutex);
		return;
	}

	int restore_max = getInt(STARTUP_CPU_MAX_PATH);
	int peak_max = getInt(STARTUP_CPU_PEAK_PATH);
	if (restore_max <= 0 || peak_max <= restore_max) {
		pthread_mutex_unlock(&startup_boost_mutex);
		return;
	}

	startup_boost.restore_max = restore_max;
	startup_boost.peak_max = peak_max;
	startup_boost.generation++;
	startup_boost.active = true;
	putInt(STARTUP_CPU_MAX_PATH, peak_max);

	pthread_t thread;
	int err = pthread_create(&thread, NULL, GFX_restoreStartupCPUMax,
							 (void*)(uintptr_t)startup_boost.generation);
	if (err != 0)
		GFX_finishStartupBoostLocked();
	pthread_mutex_unlock(&startup_boost_mutex);
	if (err == 0)
		pthread_detach(thread);
}

static bool GFX_timezoneIsApplied(const char* timezone) {
	if (!timezone || !timezone[0])
		return false;

	char current_path[512];
	ssize_t current_len = readlink("/tmp/localtime", current_path, sizeof(current_path) - 1);
	if (current_len < 0)
		return false;
	current_path[current_len] = '\0';

	size_t timezone_len = strlen(timezone);
	return (size_t)current_len > timezone_len &&
		   current_path[current_len - timezone_len - 1] == '/' &&
		   strcmp(current_path + current_len - timezone_len, timezone) == 0;
}


// RES_PATH/<stem>@<scale>x.png. A scale with no baked sheet (a uiscale_dev= value being tuned) is drawn from the
// nearest larger baked one (UIScale_pickSheet), resized once here: nearest-neighbour, which is only ever seen while
// tuning, since the shipped scales are all baked (scripts/gen-chrome-assets.py, gen-nav-icons.py). NULL when no sheet
// of `stem` exists.
SDL_Surface* GFX_loadScaledSheet(const char* stem, float scale) {
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/%s@%gx.png", RES_PATH, stem, scale);
	if (exists(path))
		return IMG_Load(path);
	static const float candidates[] = {3.0f, 2.5f, 2.25f, 2.0f, 1.6875f, 1.5f};
	float baked[sizeof(candidates) / sizeof(candidates[0])];
	int n = 0;
	for (int i = 0; i < (int)(sizeof(candidates) / sizeof(candidates[0])); i++) {
		snprintf(path, sizeof(path), "%s/%s@%gx.png", RES_PATH, stem, candidates[i]);
		if (exists(path))
			baked[n++] = candidates[i];
	}
	float from = UIScale_pickSheet(scale, baked, n);
	if (from <= 0.0f)
		return NULL;
	snprintf(path, sizeof(path), "%s/%s@%gx.png", RES_PATH, stem, from);
	SDL_Surface* src = IMG_Load(path);
	if (!src)
		return NULL;
	int w = (int)lroundf(src->w * scale / from), h = (int)lroundf(src->h * scale / from);
	SDL_Surface* out = SDL_CreateRGBSurfaceWithFormat(0, w > 0 ? w : 1, h > 0 ? h : 1, 32, SDL_PIXELFORMAT_ARGB8888);
	if (out) {
		SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
		SDL_BlitScaled(src, NULL, out, NULL);
		LOG_info("[UI] no %s@%gx.png, scaled from @%gx\n", stem, scale, from);
	}
	SDL_FreeSurface(src);
	return out;
}

// The asset sheet's source rects at `scale`, in that sheet's pixels (FIXED_SCALE, or the indicator's INDICATOR_SCALE).
static void GFX_initAssetRectsInto(SDL_Rect* rects, float scale) {
#define AR4(a, b, c, d) (int)((a) * scale + 0.5f), (int)((b) * scale + 0.5f), (int)((c) * scale + 0.5f), (int)((d) * scale + 0.5f)
	rects[ASSET_WHITE_PILL] = (SDL_Rect){AR4(1, 1, 30, 30)};
	rects[ASSET_BLACK_PILL] = (SDL_Rect){AR4(33, 1, 30, 30)};
	rects[ASSET_DARK_GRAY_PILL] = (SDL_Rect){AR4(65, 1, 30, 30)};
	rects[ASSET_OPTION] = (SDL_Rect){AR4(97, 1, 20, 20)};
	rects[ASSET_BUTTON] = (SDL_Rect){AR4(1, 33, 20, 20)};
	rects[ASSET_WHITE_RECT] = (SDL_Rect){AR4(1 + 14, 1, 2, 30)};
	rects[ASSET_BLACK_RECT] = (SDL_Rect){AR4(33 + 14, 1, 2, 30)};
	rects[ASSET_DARK_GRAY_RECT] = (SDL_Rect){AR4(65 + 14, 1, 2, 30)};
	rects[ASSET_OPTION_RECT] = (SDL_Rect){AR4(97 + 9, 1, 2, 20)};
	rects[ASSET_BUTTON_RECT] = (SDL_Rect){AR4(1 + 9, 33, 2, 20)};
	rects[ASSET_STATE_BG] = (SDL_Rect){AR4(23, 54, 8, 8)};
	rects[ASSET_PAGE] = (SDL_Rect){AR4(39, 54, 6, 6)};
	rects[ASSET_BAR] = (SDL_Rect){AR4(33, 58, 4, 4)};
	rects[ASSET_BAR_BG] = (SDL_Rect){AR4(33, 58, 4, 4)};
	rects[ASSET_BAR_BG_MENU] = (SDL_Rect){AR4(33, 58, 4, 4)};
	rects[ASSET_UNDERLINE] = (SDL_Rect){AR4(85, 51, 3, 3)};
	rects[ASSET_DOT] = (SDL_Rect){AR4(33, 54, 2, 2)};
	rects[ASSET_BRIGHTNESS] = (SDL_Rect){AR4(1, 85, 19, 19)};
	rects[ASSET_COLORTEMP] = (SDL_Rect){AR4(41, 85, 9, 19)};
	rects[ASSET_VOLUME_MUTE] = (SDL_Rect){AR4(21, 85, 10, 19)};
	rects[ASSET_VOLUME] = (SDL_Rect){AR4(21, 85, 19, 19)};
	rects[ASSET_BATTERY] = (SDL_Rect){AR4(47, 51, 17, 10)};
	rects[ASSET_BATTERY_LOW] = (SDL_Rect){AR4(66, 51, 17, 10)};
	rects[ASSET_BATTERY_FILL] = (SDL_Rect){AR4(81, 33, 12, 6)};
	rects[ASSET_BATTERY_FILL_LOW] = (SDL_Rect){AR4(1, 55, 12, 6)};
	rects[ASSET_BATTERY_BOLT] = (SDL_Rect){AR4(81, 41, 12, 6)};
	rects[ASSET_BATTERY_CHARGING] = (SDL_Rect){AR4(44, 66, 24, 10)};
	rects[ASSET_SCROLL_UP] = (SDL_Rect){AR4(97, 23, 24, 6)};
	rects[ASSET_SCROLL_DOWN] = (SDL_Rect){AR4(97, 31, 24, 6)};
	rects[ASSET_WIFI] = (SDL_Rect){AR4(1, 104, 12, 12)};
	rects[ASSET_WIFI_MED] = (SDL_Rect){AR4(14, 104, 12, 12)};
	rects[ASSET_WIFI_LOW] = (SDL_Rect){AR4(27, 104, 12, 12)};
	rects[ASSET_WIFI_OFF] = (SDL_Rect){AR4(40, 104, 12, 12)};
	rects[ASSET_CHECKCIRCLE] = (SDL_Rect){AR4(1, 117, 10, 10)};
	rects[ASSET_LOCK] = (SDL_Rect){AR4(12, 116, 8, 11)};
	rects[ASSET_HOLE] = (SDL_Rect){AR4(1, 63, 20, 20)};
	rects[ASSET_GAMEPAD] = (SDL_Rect){AR4(91, 51, 17, 10)};
	rects[ASSET_SCREENSHOT] = (SDL_Rect){AR4(105, 104, 12, 12)};
	rects[ASSET_RECORD] = (SDL_Rect){AR4(78, 117, 10, 10)};
	rects[ASSET_BLUETOOTH] = (SDL_Rect){AR4(53, 104, 12, 12)};
	rects[ASSET_BLUETOOTH_OFF] = (SDL_Rect){AR4(66, 104, 12, 12)};
	rects[ASSET_AUDIO] = (SDL_Rect){AR4(79, 104, 12, 12)};
	rects[ASSET_CONTROLLER] = (SDL_Rect){AR4(92, 104, 12, 12)};
#undef AR4
}
static void GFX_initAssetRects(void) {
	GFX_initAssetRectsInto(gfx.assets.rects, FIXED_SCALE);
	gfx.assets.scale = FIXED_SCALE;
}

SDL_Surface* GFX_init(int mode) {
	// Platform-specific init
	// This might affect FIXED_SCALE, so do it first
	PLAT_initPlatform();
	GFX_startStartupBoost(mode);

	gfx.screen = PLAT_initVideo();
	gfx.vsync = VSYNC_STRICT;
	gfx.mode = mode;

	// The device's UI scale (ui_scale.h), resolved before CFG_init loads fonts: the font callback sizes every font
	// by FIXED_SCALE. Here, not in CFG_init, because config.c is also linked into tools without platform.c
	// (nextval, poweroff_next).
	char scale_path[MAX_PATH];
	snprintf(scale_path, sizeof(scale_path), "%s/minuisettings.txt", SHARED_USERDATA_PATH);
	ui_scale = UIScale_resolveDevice(UI_DEVICE_NAME, scale_path);
	LOG_info("[UI] scale %g (%s)\n", ui_scale, UI_DEVICE_NAME);
	CFG_init(GFX_loadSystemFont, GFX_updateColors);

	// Reapply only when the volatile symlink is missing or stale. Persisting an
	// unchanged timezone on every app launch needlessly commits config and syncs
	// the hardware clock on the transition path.
	PLAT_initTimezones();
	char* timezone = PLAT_getCurrentTimezone();
	if (timezone) {
		if (!GFX_timezoneIsApplied(timezone))
			PLAT_setCurrentTimezone(timezone);
		free(timezone);
	}

	PLAT_initLid();
	LEDS_initLeds();

	RGB_WHITE = SDL_MapRGB(gfx.screen->format, TRIAD_WHITE);
	RGB_BLACK = SDL_MapRGB(gfx.screen->format, TRIAD_BLACK);
	RGB_LIGHT_GRAY = SDL_MapRGB(gfx.screen->format, TRIAD_LIGHT_GRAY);
	RGB_GRAY = SDL_MapRGB(gfx.screen->format, TRIAD_GRAY);
	RGB_DARK_GRAY = SDL_MapRGB(gfx.screen->format, TRIAD_DARK_GRAY);

	gfx_asset_rgbs[ASSET_WHITE_PILL] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_BLACK_PILL] = RGB_BLACK;
	gfx_asset_rgbs[ASSET_DARK_GRAY_PILL] = RGB_DARK_GRAY;
	gfx_asset_rgbs[ASSET_OPTION] = RGB_DARK_GRAY;
	gfx_asset_rgbs[ASSET_BUTTON] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_WHITE_RECT] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_BLACK_RECT] = RGB_BLACK;
	gfx_asset_rgbs[ASSET_DARK_GRAY_RECT] = RGB_DARK_GRAY;
	gfx_asset_rgbs[ASSET_OPTION_RECT] = RGB_DARK_GRAY;
	gfx_asset_rgbs[ASSET_BUTTON_RECT] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_STATE_BG] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_PAGE] = RGB_BLACK;
	gfx_asset_rgbs[ASSET_BAR] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_BAR_BG] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_BAR_BG_MENU] = RGB_WHITE;
	gfx_asset_rgbs[ASSET_UNDERLINE] = RGB_GRAY;
	gfx_asset_rgbs[ASSET_DOT] = RGB_LIGHT_GRAY;
	gfx_asset_rgbs[ASSET_HOLE] = RGB_BLACK;

	GFX_initAssetRects();

	gfx.assets.surface = GFX_loadScaledSheet("assets", FIXED_SCALE);
	if (!gfx.assets.surface)
		LOG_info("missing assets@%gx.png\n", FIXED_SCALE);

	PLAT_clearAll();

	return gfx.screen;
}

SDL_Surface* GFX_getScreen(void) {
	return gfx.screen;
}
void GFX_setScreen(SDL_Surface* s) {
	if (s)
		gfx.screen = s;
}
const GFX_AssetSheet* GFX_getAssetSheet(void) {
	return &gfx.assets;
}

const GFX_AssetSheet* GFX_getIndicatorAssetSheet(void) {
	if (!gfx.assets_alt_tried) {
		gfx.assets_alt_tried = true;
		GFX_initAssetRectsInto(gfx.assets_alt.rects, INDICATOR_SCALE);
		gfx.assets_alt.scale = INDICATOR_SCALE;
		gfx.assets_alt.surface = GFX_loadScaledSheet("assets", INDICATOR_SCALE);
		if (!gfx.assets_alt.surface)
			LOG_info("missing assets@%gx.png: the indicator falls back to the UI scale\n", INDICATOR_SCALE);
	}
	return gfx.assets_alt.surface ? &gfx.assets_alt : NULL;
}

#define FPS_BUFFER_SIZE 50
static double fps_buffer[FPS_BUFFER_SIZE] = {0};
static double frame_time_buffer[FPS_BUFFER_SIZE] = {0};
static int fps_buffer_index = 0;

int GFX_getMode(void) {
	return gfx.mode;
}

double GFX_getMeasuredFps(void) {
	if (current_fps <= 0.0 || !isfinite(current_fps))
		return 0.01;
	return current_fps;
}

void GFX_resetFpsCounter(void) {
	fps_counter = 0;
	fps_buffer_index = 0;
}

void GFX_quit(void) {
	GFX_finishStartupBoost();

	GFX_quitAssets();
	GFX_quitFonts();

	if (gfx.assets_alt.surface)
		SDL_FreeSurface(gfx.assets_alt.surface);
	memset(&gfx.assets_alt, 0, sizeof(gfx.assets_alt));
	gfx.assets_alt_tried = false;

	SDL_FreeSurface(gfx.assets.surface);
	gfx.assets.surface = NULL;

	CFG_quit();

	PLAT_quitVideo();
}

void GFX_setMode(int mode) {
	gfx.mode = mode;
}
void GFX_setVsync(int vsync) {
	PLAT_setVsync(vsync);
	gfx.vsync = vsync;
}


#define FRAME_BUDGET 17 // 60fps
static uint32_t frame_start = 0;

static uint64_t per_frame_start = 0;

void GFX_startFrame(void) {
	frame_start = SDL_GetTicks();
}


static void recordFrameTime(double target_ms, bool clamp_fps) {
	uint64_t frame_duration = SDL_GetPerformanceCounter() - per_frame_start;
	double elapsed_time_s = (double)frame_duration / SDL_GetPerformanceFrequency();
	double tempfps = 1.0 / elapsed_time_s;
	double frame_ms = elapsed_time_s * 1000.0;

	perf.jitter = fabs(frame_ms - target_ms);
	if (frame_ms > target_ms * 1.1)
		perf.frame_drops++;

	if (clamp_fps && (tempfps < SCREEN_FPS * 0.8 || tempfps > SCREEN_FPS * 1.2))
		tempfps = SCREEN_FPS;

	fps_buffer[fps_buffer_index] = tempfps;
	frame_time_buffer[fps_buffer_index] = frame_ms;
	fps_buffer_index = (fps_buffer_index + 1) % FPS_BUFFER_SIZE;
}

static void averageFrameTimes(void) {
	double average_fps = 0.0;
	double avg_ft = 0.0;
	double max_ft = 0.0;
	int fpsbuffersize = MIN(fps_counter, FPS_BUFFER_SIZE);
	for (int i = 0; i < fpsbuffersize; i++) {
		average_fps += fps_buffer[i];
		avg_ft += frame_time_buffer[i];
		if (frame_time_buffer[i] > max_ft)
			max_ft = frame_time_buffer[i];
	}
	current_fps = average_fps / fpsbuffersize;
	perf.avg_frame_ms = avg_ft / fpsbuffersize;
	perf.max_frame_ms = max_ft;
}

static unsigned flip_count = 0;
unsigned GFX_flipCount(void) {
	return flip_count;
}

void GFX_flip(SDL_Surface* screen) {
	flip_count++;
	PLAT_flip(screen, 0);

	GFX_GL_noteFrame();
}
void GFX_GL_Swap() {
	PLAT_GL_Swap();
	GFX_GL_noteFrame();
}

// Frame-rate bookkeeping of one presented frame (perf stats, and current_fps,
// which the screen-sync audio resampler follows). Split from GFX_GL_Swap for
// minarch's present thread: there the main thread counts its frames here
// while the thread does the swap.
void GFX_GL_noteFrame(void) {
	perf.fps = current_fps;
	fps_counter++;

	recordFrameTime(1000.0 / SCREEN_FPS, true);
	// give it a little bit to stabilize and then use, meanwhile the buffer will
	// cover it
	if (fps_counter > 100)
		averageFrameTimes();

	per_frame_start = SDL_GetPerformanceCounter();
}
void GFX_sync(void) {
	uint32_t frame_duration = SDL_GetTicks() - frame_start;
	if (gfx.vsync != VSYNC_OFF) {
		// this limiting condition helps SuperFX chip games
		if (gfx.vsync == VSYNC_STRICT || frame_start == 0 || frame_duration < FRAME_BUDGET) { // only wait if we're under frame budget
			PLAT_vsync(FRAME_BUDGET - frame_duration);
		}
	} else {
		if (frame_duration < FRAME_BUDGET)
			SDL_Delay(FRAME_BUDGET - frame_duration);
	}
}

// One schedule for every fixed-rate/scheduled present in the process: Native
// (GFX_flip_fixed_rate) and Emulated slots share it, so switching between them
// (e.g. fast-forward under Emulated) keeps the timeline; a change of nominal
// fps re-anchors it.
static FlipSchedule flip_schedule;

void GFX_flip_scheduled(SDL_Surface* screen, double slot_s, double target_fps) {
	if (target_fps == 0.0)
		target_fps = SCREEN_FPS;

	int64_t perf_freq = SDL_GetPerformanceFrequency();
	int64_t now = SDL_GetPerformanceCounter();
	int64_t nominal = perf_freq / target_fps;
	int64_t slot = (int64_t)(slot_s * perf_freq);
	int64_t time_of_frame = FlipSchedule_next(&flip_schedule, now, slot, nominal);

	if (time_of_frame > now) {
		useconds_t time_to_sleep_us = (useconds_t)((time_of_frame - now) * 1e6 / perf_freq);

		// The OS scheduling algorithm cannot guarantee that
		// the sleep will last the exact amount of requested time.
		// We sleep as much as we can using the OS primitive.
		const useconds_t min_waiting_time = 2000;
		if (time_to_sleep_us > min_waiting_time) {
			usleep(time_to_sleep_us - min_waiting_time);
		}

		while (SDL_GetPerformanceCounter() < time_of_frame) {
			// nothing...
		}
	}
	PLAT_GL_Swap();

	// a GPU core's present covers slot_s of game time (two frames for a 30 fps
	// game): measure drops and jitter against that, not against 1/fps
	double target_ms = slot_s > 0 ? slot_s * 1000.0 : 1000.0 / target_fps;
	recordFrameTime(target_ms, false);
	// give it a little bit to stabilize and then use, meanwhile the buffer will
	// cover it
	if (fps_counter++ > 100) {
		averageFrameTimes();
		perf.fps = current_fps;
	} else {
		current_fps = target_fps;
		perf.fps = target_fps;
		perf.avg_frame_ms = 1000.0 / target_fps;
		perf.max_frame_ms = perf.avg_frame_ms;
	}
	per_frame_start = SDL_GetPerformanceCounter();
}

void GFX_flip_fixed_rate(SDL_Surface* screen, double target_fps) {
	if (target_fps == 0.0)
		target_fps = SCREEN_FPS;
	GFX_flip_scheduled(screen, 1.0 / target_fps, target_fps);
}

void GFX_delay(void) {
	uint32_t frame_duration = SDL_GetTicks() - frame_start;
	if (frame_duration < ((1 / SCREEN_FPS) * 1000))
		SDL_Delay(((1 / SCREEN_FPS) * 1000) - frame_duration);
}

SDL_Color /*GFX_*/ uintToColour(uint32_t rgba) {
	return (SDL_Color){.r = RGBA_r(rgba), .g = RGBA_g(rgba), .b = RGBA_b(rgba), .a = RGBA_a(rgba)};
}

SDL_Surface* GFX_createScreenFormatSurface(int width, int height) {
	if (!gfx.screen)
		return NULL;
	return SDL_CreateRGBSurfaceWithFormat(
		SDL_SWSURFACE, width, height,
		gfx.screen->format->BitsPerPixel,
		gfx.screen->format->format);
}
