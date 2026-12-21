/*
 * settings.c - NxRedux Settings application (C99 rewrite)
 *
 * Converted from settings.cpp to pure C.
 * Builds the full settings menu tree and runs the main loop.
 */

#include "msettings.h"
#include "emu_shortcuts.h"
#include "vib_levels.h"
#include "defines.h"
#include "api.h"
#include "config.h"
#include "layouts_words.h"
#include "rgba.h"
#include "utils.h"
#include "settings_menu.h"
#include "settings_wifi.h"
#include "settings_bt.h"
#include "settings_audio.h"
#include "settings_led.h"
#include "settings_developer.h"
#include "settings_updater.h"
#include "settings_input.h"
#include "settings_clock.h"
#include "settings_bootlogo.h"
#include "ui_menubar.h"
#include "ui_confirmdialog.h"
#include "ui_quitrequest.h"
#include "ui_splash.h"
#include "ui_pindialog.h"
#include "ui_buttonhintbar.h"
#include "ui_list.h"
#include "display_helper.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// ============================================
// Device detection
// ============================================

typedef enum {
	MODEL_UNKNOWN = 0,
	MODEL_BRICK,
	MODEL_BRICKPRO,
	MODEL_SMARTPRO,
	MODEL_SMARTPROS,
	MODEL_FLIP
} DeviceModel;

typedef struct {
	DevicePlatform platform;
	DeviceModel model;
} DeviceInfo;

static DeviceInfo device_detect(void) {
	DeviceInfo dev = {PLAT_UNKNOWN, MODEL_UNKNOWN};

	const char* device = getenv("DEVICE");
	if (!device)
		return dev;

	if (exactMatch("brick", device)) {
		dev.model = MODEL_BRICK;
		dev.platform = PLAT_TG5040;
	} else if (exactMatch("brickpro", device)) {
		dev.model = MODEL_BRICKPRO;
		dev.platform = PLAT_TG5040;
	} else if (exactMatch("smartpro", device)) {
		dev.model = MODEL_SMARTPRO;
		dev.platform = PLAT_TG5040;
	} else if (exactMatch("smartpros", device)) {
		dev.model = MODEL_SMARTPROS;
		dev.platform = PLAT_TG5050;
	} else if (exactMatch("my355", device)) {
		dev.model = MODEL_FLIP;
		dev.platform = PLAT_MY355;
	}
	return dev;
}

static int has_color_temp(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5040;
}

static int has_contrast_sat(const DeviceInfo* dev) {
	return dev->platform == PLAT_MY355 || dev->platform == PLAT_TG5040;
}

static int has_exposure(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5040;
}

static int has_active_cooling(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5050;
}

static int has_stock_osd_restore(const DeviceInfo* dev) {
	if (dev->platform != PLAT_TG5040 && dev->platform != PLAT_TG5050)
		return 0;
	const char* device = getenv("DEVICE");
	if (!device)
		return 0;
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/osd-stock/%s.zip", SYSTEM_PATH, device);
	return access(path, F_OK) == 0;
}

static int has_fn_switch(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5050 || dev->platform == PLAT_TG5040;
}

// Dedicated physical F1/F2 keys, usable as menu-level shortcuts (the Smart
// Pro/S map BTN_FN1/2 onto their stick clicks instead).
static int has_fn_keys(const DeviceInfo* dev) {
	return dev->model == MODEL_BRICK || dev->model == MODEL_BRICKPRO;
}

static int has_wifi(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5050 || dev->platform == PLAT_TG5040 || dev->platform == PLAT_MY355;
}

static int has_bluetooth(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5050 || dev->platform == PLAT_TG5040 || dev->platform == PLAT_MY355;
}

static int has_leds(const DeviceInfo* dev) {
	(void)dev;
	return MAX_LIGHTS > 0;
}

static int has_display_hw(const DeviceInfo* dev) {
	(void)dev;
	return 1;
}

static int has_power_mgmt(const DeviceInfo* dev) {
	(void)dev;
	return 1;
}

static void extract_busybox_version(const char* output, char* version_out, int max_len) {
	/* Search for "BusyBox vX.Y.Z" pattern */
	const char* p = strstr(output, "BusyBox v");
	if (!p) {
		version_out[0] = '\0';
		return;
	}
	p += 9; /* skip "BusyBox v" to point at "X.Y.Z" */
	int i = 0;
	while (p[i] && p[i] != ' ' && p[i] != '\n' && p[i] != '\r' && i < max_len - 1) {
		version_out[i] = p[i];
		i++;
	}
	version_out[i] = '\0';
}

// ============================================
// Color values and labels (110 entries)
// ============================================

#define COLOR_COUNT 110

const int color_values[COLOR_COUNT] = {
	0x000022, 0x000044, 0x000066, 0x000088, 0x0000AA, 0x0000CC, 0x1E2329, 0x3366FF, 0x4D7AFF, 0x6699FF, 0x80B3FF, 0x99CCFF, 0xB3D9FF,
	0x002222, 0x004444, 0x006666, 0x008888, 0x00AAAA, 0x00CCCC, 0x33FFFF, 0x4DFFFF, 0x66FFFF, 0x80FFFF, 0x99FFFF, 0xB3FFFF,
	0x002200, 0x004400, 0x006600, 0x008800, 0x00AA00, 0x00CC00, 0x33FF33, 0x4DFF4D, 0x66FF66, 0x80FF80, 0x99FF99, 0xB3FFB3,
	0x220022, 0x440044, 0x660066, 0x880088, 0x9B2257, 0xAA00AA, 0xCC00CC, 0xFF33FF, 0xFF4DFF, 0xFF66FF, 0xFF80FF, 0xFF99FF, 0xFFB3FF,
	0x110022, 0x220044, 0x330066, 0x440088, 0x5500AA, 0x6600CC, 0x8833FF, 0x994DFF, 0xAA66FF, 0xBB80FF, 0xCC99FF, 0xDDB3FF,
	0x220000, 0x440000, 0x660000, 0x880000, 0xAA0000, 0xCC0000, 0xFF3333, 0xFF4D4D, 0xFF6666, 0xFF8080, 0xFF9999, 0xFFB3B3,
	0x222200, 0x444400, 0x666600, 0x888800, 0xAAAA00, 0xCCCC00, 0xFFFF33, 0xFFFF4D, 0xFFFF66, 0xFFFF80, 0xFFFF99, 0xFFFFB3,
	0x221100, 0x442200, 0x663300, 0x884400, 0xAA5500, 0xCC6600, 0xFF8833, 0xFF994D, 0xFFAA66, 0xFFBB80, 0xFFCC99, 0xFFDDB3,
	0x000000, 0x141414, 0x282828, 0x3C3C3C, 0x505050, 0x646464, 0x8C8C8C, 0xA0A0A0, 0xB4B4B4, 0xC8C8C8, 0xDCDCDC, 0xFFFFFF};

const char* color_labels[COLOR_COUNT] = {
	"0x000022", "0x000044", "0x000066", "0x000088", "0x0000AA", "0x0000CC", "0x1E2329", "0x3366FF", "0x4D7AFF", "0x6699FF", "0x80B3FF", "0x99CCFF", "0xB3D9FF",
	"0x002222", "0x004444", "0x006666", "0x008888", "0x00AAAA", "0x00CCCC", "0x33FFFF", "0x4DFFFF", "0x66FFFF", "0x80FFFF", "0x99FFFF", "0xB3FFFF",
	"0x002200", "0x004400", "0x006600", "0x008800", "0x00AA00", "0x00CC00", "0x33FF33", "0x4DFF4D", "0x66FF66", "0x80FF80", "0x99FF99", "0xB3FFB3",
	"0x220022", "0x440044", "0x660066", "0x880088", "0x9B2257", "0xAA00AA", "0xCC00CC", "0xFF33FF", "0xFF4DFF", "0xFF66FF", "0xFF80FF", "0xFF99FF", "0xFFB3FF",
	"0x110022", "0x220044", "0x330066", "0x440088", "0x5500AA", "0x6600CC", "0x8833FF", "0x994DFF", "0xAA66FF", "0xBB80FF", "0xCC99FF", "0xDDB3FF",
	"0x220000", "0x440000", "0x660000", "0x880000", "0xAA0000", "0xCC0000", "0xFF3333", "0xFF4D4D", "0xFF6666", "0xFF8080", "0xFF9999", "0xFFB3B3",
	"0x222200", "0x444400", "0x666600", "0x888800", "0xAAAA00", "0xCCCC00", "0xFFFF33", "0xFFFF4D", "0xFFFF66", "0xFFFF80", "0xFFFF99", "0xFFFFB3",
	"0x221100", "0x442200", "0x663300", "0x884400", "0xAA5500", "0xCC6600", "0xFF8833", "0xFF994D", "0xFFAA66", "0xFFBB80", "0xFFCC99", "0xFFDDB3",
	"0x000000", "0x141414", "0x282828", "0x3C3C3C", "0x505050", "0x646464", "0x8C8C8C", "0xA0A0A0", "0xB4B4B4", "0xC8C8C8", "0xDCDCDC", "0xFFFFFF"};

/* Color opacity (percentage of the packed RGBA alpha byte) */
#define OPACITY_COUNT 10
static const char* opacity_labels[OPACITY_COUNT] = {"100%", "90%", "80%", "70%", "60%", "50%", "40%", "30%", "20%", "10%"};
static const int opacity_values[OPACITY_COUNT] = {100, 90, 80, 70, 60, 50, 40, 30, 20, 10};

// ============================================
// Static label/value arrays
// ============================================

static const char* on_off_labels[] = {"Off", "On"};

static int screen_timeout_values[] = {0, 5, 10, 15, 30, 45, 60, 90, 120, 240, 360, 600};
static const char* screen_timeout_labels[] = {"Never", "5s", "10s", "15s", "30s", "45s", "60s", "90s", "2m", "4m", "6m", "10m"};
#define SCREEN_TIMEOUT_COUNT 12

static int sleep_timeout_values[] = {5, 10, 15, 30, 45, 60, 90, 120, 240, 360, 600};
static const char* sleep_timeout_labels[] = {"5s", "10s", "15s", "30s", "45s", "60s", "90s", "2m", "4m", "6m", "10m"};
#define SLEEP_TIMEOUT_COUNT 11

/* Volume labels (Muted, 5%, 10%, ... 100%) — the Volume item itself lives on
   the Audio page (settings_audio.c); these are reused for the FN-switch page */
static const char* volume_labels[] = {
	"Muted", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%",
	"55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%"};

/* Notification duration */
static int notify_duration_values[] = {1, 2, 3, 4, 5};
static const char* notify_duration_labels[] = {"1s", "2s", "3s", "4s", "5s"};
#define NOTIFY_DURATION_COUNT 5

/* Progress notification duration */
static int progress_duration_values[] = {0, 1, 2, 3, 4, 5};
static const char* progress_duration_labels[] = {"Off", "1s", "2s", "3s", "4s", "5s"};
#define PROGRESS_DURATION_COUNT 6

/* Default view */
static int default_view_values[] = {SCREEN_GAMELIST, SCREEN_GAMESWITCHER};
static const char* default_view_labels[] = {"Content list", "Game Switcher"};
#define DEFAULT_VIEW_COUNT 2

/* Game switcher games */
static int switcher_games_values[] = {1, 0};
static const char* switcher_games_labels[] = {"Resumable only", "All recent games"};
#define SWITCHER_GAMES_COUNT 2

/* Save format */
static int save_format_values[] = {SAVE_FORMAT_SAV, SAVE_FORMAT_SRM, SAVE_FORMAT_SRM_UNCOMPRESSED, SAVE_FORMAT_GEN};
static const char* save_format_labels[] = {"MinUI", "Retroarch (compressed)", "Retroarch (uncompressed)", "Generic"};
#define SAVE_FORMAT_COUNT 4

/* State format */
static int state_format_values[] = {STATE_FORMAT_SAV, STATE_FORMAT_SRM_EXTRADOT, STATE_FORMAT_SRM_UNCOMPRESSED_EXTRADOT, STATE_FORMAT_SRM, STATE_FORMAT_SRM_UNCOMPRESSED};
static const char* state_format_labels[] = {"MinUI", "Retroarch-ish (compressed)", "Retroarch-ish (uncompressed)", "Retroarch (compressed)", "Retroarch (uncompressed)"};
#define STATE_FORMAT_COUNT 5

/* Fan speed */
static int fan_speed_values[] = {-3, -2, -1, 0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
static const char* fan_speed_labels[] = {"Performance", "Normal", "Quiet", "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
#define FAN_SPEED_COUNT 14

/* Brightness (0-10): direct index mapping */
static const char* brightness_labels[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
#define BRIGHTNESS_LABEL_COUNT 11

/* Color temperature (0-40): generated at init */
static char colortemp_label_buf[41][4];
static const char* colortemp_labels[41];
#define COLORTEMP_LABEL_COUNT 41

/* Contrast (-4 to 5): 10 labels */
static const char* contrast_labels[] = {"-4", "-3", "-2", "-1", "0", "1", "2", "3", "4", "5"};
static int contrast_values[] = {-4, -3, -2, -1, 0, 1, 2, 3, 4, 5};
#define CONTRAST_LABEL_COUNT 10

/* Saturation (-5 to 5): 11 labels */
static const char* saturation_labels[] = {"-5", "-4", "-3", "-2", "-1", "0", "1", "2", "3", "4", "5"};
static int saturation_values[] = {-5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5};
#define SATURATION_LABEL_COUNT 11

/* Exposure (-4 to 5): 10 labels */
static const char* exposure_labels[] = {"-4", "-3", "-2", "-1", "0", "1", "2", "3", "4", "5"};
static int exposure_values[] = {-4, -3, -2, -1, 0, 1, 2, 3, 4, 5};
#define EXPOSURE_LABEL_COUNT 10

/* On/off as int values 0,1 */
static int on_off_values[] = {0, 1};


/* The Layouts pages' styles, orientations and art: layouts_words.h, shared with the in-menu Layout panel */
static const char* hide_show_labels[] = {"Hide", "Show"};
/* Game Switcher layout */
static const char* switcher_layout_labels[] = {"Full screen", "List"};
static int switcher_layout_values[] = {SWITCHER_LAYOUT_FULL, SWITCHER_LAYOUT_LIST};
/* Appearance's Unselected art */
static const char* unselected_art_labels[] = {"Row focus", "Full colour", "Greyscale"};
static int unselected_art_values[] = {UNSELECTED_ART_ROW_FOCUS, UNSELECTED_ART_FULL_COLOUR, UNSELECTED_ART_GREYSCALE};

/* Layouts: the root page (TABS: one row per tab; EVERY PAGE: Top row, Button hints, Game Switcher, Default view) and
   a page per row. The rows a page shows depend on the settings (sync_layouts_rows): a hidden tab's page keeps only
   Visible (the Games page keeps everything: every game list follows it); a layout's own options follow a group label
   named after it (none for a layout without options); the hint rows show while Button hints is Show. */
static SettingsPage layouts_page;
static SettingsPage layouts_home_page;
static SettingsPage layouts_games_page;
static SettingsPage layouts_tab_pages[MENU_CAT_COUNT]; // Consoles, Collections, Tools
static SettingsPage layouts_toprow_page;
static SettingsPage layouts_hints_page;
static SettingsPage layouts_switcher_page;
/* The rows sync_layouts_rows shows and hides */
static SettingItem* games_style_label = NULL; // CAROUSEL / LIST / GRID over the game lists' layout options
static SettingItem* games_orient_item = NULL;
static SettingItem* games_car_art_item = NULL;
static SettingItem* games_backdrop_item = NULL;
static SettingItem* games_list_art_item = NULL;
static SettingItem* games_grid_art_item = NULL;
// CAROUSEL over the Consoles tab's Orientation: the only tab that stands on end
static SettingItem* consoles_carousel_label = NULL;
static SettingItem* consoles_orient_item = NULL;
static SettingItem* consoles_bg_item = NULL; // the Consoles tab's Background: its List and Carousel draw it
// Home's layout options: the label named after the layout (GRID / LIST / CAROUSEL), Grid's Art type, List's List art,
// the Carousel's Orientation, Art type and Backdrop
static SettingItem* home_style_label = NULL;
static SettingItem* home_art_item = NULL;
static SettingItem* home_list_art_item = NULL;
static SettingItem* home_orient_item = NULL;
static SettingItem* home_car_art_item = NULL;
static SettingItem* home_backdrop_item = NULL;

// "Vibration strength": values are libmsettings rumble_strength levels
// (vib_levels.h); 0 = Normal is the default and sits in the middle of the UI.
static const char* rumble_strength_labels[] = {"Light", "Normal", "Strong"};
static int rumble_strength_values[] = {VIB_LEVEL_LIGHT, VIB_LEVEL_NORMAL, VIB_LEVEL_STRONG};

static const char* button_layout_labels[] = {"Nintendo", "Xbox"};
static int button_layout_values[] = {BUTTON_LAYOUT_NINTENDO, BUTTON_LAYOUT_XBOX};
static const char* hint_labels_labels[] = {"Layout letters", "Printed caps"};
static int hint_labels_values[] = {0, 1};
// The "Hint labels" row only matters under the Xbox layout; hidden otherwise.
static SettingItem* hint_labels_item = NULL;

// ============================================
// FN Switch "when FN is on" arrays
// ============================================

/* Volume when FN is on: Unchanged, Muted, 5%, 10%, ... 100% (22 entries) */
#define FN_VOLUME_COUNT 22
static int fn_volume_values[FN_VOLUME_COUNT];
static const char* fn_volume_labels[FN_VOLUME_COUNT];

/* Brightness when FN is on: Unchanged, 0-10 (12 entries) */
#define FN_BRIGHTNESS_COUNT 12
static int fn_brightness_values[FN_BRIGHTNESS_COUNT];
static char fn_brightness_label_buf[FN_BRIGHTNESS_COUNT][12];
static const char* fn_brightness_labels[FN_BRIGHTNESS_COUNT];

/* Color temp when FN is on: Unchanged, 0-40 (42 entries) */
#define FN_COLORTEMP_COUNT 42
static int fn_colortemp_values[FN_COLORTEMP_COUNT];
static char fn_colortemp_label_buf[FN_COLORTEMP_COUNT][12];
static const char* fn_colortemp_labels[FN_COLORTEMP_COUNT];

/* Contrast when FN is on: Unchanged, -4 to 5 (11 entries) */
#define FN_CONTRAST_COUNT 11
static int fn_contrast_values[FN_CONTRAST_COUNT];
static char fn_contrast_label_buf[FN_CONTRAST_COUNT][12];
static const char* fn_contrast_labels[FN_CONTRAST_COUNT];

/* Saturation when FN is on: Unchanged, -5 to 5 (12 entries) */
#define FN_SATURATION_COUNT 12
static int fn_saturation_values[FN_SATURATION_COUNT];
static char fn_saturation_label_buf[FN_SATURATION_COUNT][12];
static const char* fn_saturation_labels[FN_SATURATION_COUNT];

/* Exposure when FN is on: Unchanged, -4 to 5 (11 entries) */
#define FN_EXPOSURE_COUNT 11
static int fn_exposure_values[FN_EXPOSURE_COUNT];
static char fn_exposure_label_buf[FN_EXPOSURE_COUNT][12];
static const char* fn_exposure_labels[FN_EXPOSURE_COUNT];

// ============================================
// Timezone arrays (dynamic)
// ============================================

static char timezones[MAX_TIMEZONES][MAX_TZ_LENGTH];
static int tz_count = 0;
static const char** tz_labels = NULL;
static int* tz_values = NULL;

// ============================================
// Generate dynamic labels at init
// ============================================

static void init_dynamic_labels(void) {
	int i;

	/* Color temperature labels 0-40 */
	for (i = 0; i < COLORTEMP_LABEL_COUNT; i++) {
		snprintf(colortemp_label_buf[i], sizeof(colortemp_label_buf[i]), "%d", i);
		colortemp_labels[i] = colortemp_label_buf[i];
	}

	/* FN volume: Unchanged, Muted, 5%, 10%, ... 100% */
	fn_volume_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_volume_labels[0] = "Unchanged";
	for (i = 0; i < 21; i++) {
		fn_volume_values[i + 1] = i;
		fn_volume_labels[i + 1] = volume_labels[i]; /* reuse: Muted, 5%, 10%, ... 100% */
	}

	/* FN brightness: Unchanged, 0-10 */
	fn_brightness_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_brightness_labels[0] = "Unchanged";
	for (i = 0; i <= 10; i++) {
		fn_brightness_values[i + 1] = i;
		snprintf(fn_brightness_label_buf[i + 1], sizeof(fn_brightness_label_buf[i + 1]), "%d", i);
		fn_brightness_labels[i + 1] = fn_brightness_label_buf[i + 1];
	}

	/* FN colortemp: Unchanged, 0-40 */
	fn_colortemp_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_colortemp_labels[0] = "Unchanged";
	for (i = 0; i <= 40; i++) {
		fn_colortemp_values[i + 1] = i;
		snprintf(fn_colortemp_label_buf[i + 1], sizeof(fn_colortemp_label_buf[i + 1]), "%d", i);
		fn_colortemp_labels[i + 1] = fn_colortemp_label_buf[i + 1];
	}

	/* FN contrast: Unchanged, -4 to 5 */
	fn_contrast_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_contrast_labels[0] = "Unchanged";
	for (i = -4; i <= 5; i++) {
		int idx = i + 5; /* -4->1, -3->2, ..., 5->10 */
		fn_contrast_values[idx] = i;
		snprintf(fn_contrast_label_buf[idx], sizeof(fn_contrast_label_buf[idx]), "%d", i);
		fn_contrast_labels[idx] = fn_contrast_label_buf[idx];
	}

	/* FN saturation: Unchanged, -5 to 5 */
	fn_saturation_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_saturation_labels[0] = "Unchanged";
	for (i = -5; i <= 5; i++) {
		int idx = i + 6; /* -5->1, -4->2, ..., 5->11 */
		fn_saturation_values[idx] = i;
		snprintf(fn_saturation_label_buf[idx], sizeof(fn_saturation_label_buf[idx]), "%d", i);
		fn_saturation_labels[idx] = fn_saturation_label_buf[idx];
	}

	/* FN exposure: Unchanged, -4 to 5 */
	fn_exposure_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_exposure_labels[0] = "Unchanged";
	for (i = -4; i <= 5; i++) {
		int idx = i + 5; /* -4->1, -3->2, ..., 5->10 */
		fn_exposure_values[idx] = i;
		snprintf(fn_exposure_label_buf[idx], sizeof(fn_exposure_label_buf[idx]), "%d", i);
		fn_exposure_labels[idx] = fn_exposure_label_buf[idx];
	}

	/* Timezone labels */
	TIME_getTimezones(timezones, &tz_count);
	if (tz_count > 0) {
		tz_labels = (const char**)calloc(tz_count, sizeof(const char*));
		tz_values = (int*)calloc(tz_count, sizeof(int));
		for (i = 0; i < tz_count; i++) {
			tz_labels[i] = timezones[i];
			tz_values[i] = i;
		}
	}
}

static void free_dynamic_labels(void) {
	if (tz_labels) {
		free(tz_labels);
		tz_labels = NULL;
	}
	if (tz_values) {
		free(tz_values);
		tz_values = NULL;
	}
}

// ============================================
// Color index lookup helper
// ============================================

// ============================================
// Appearance callbacks
// ============================================

/* Color 1 - Main Color (presets are 0xRRGGBB; opacity is kept separately) */
static int get_color1(void) {
	return (int)RGBA_toRGB(CFG_getColor(1));
}
static void set_color1(int val) {
	CFG_setColor(1, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(1))));
}
static void reset_color1(void) {
	CFG_setColor(1, CFG_DEFAULT_COLOR1);
}

/* Color 2 - Primary Accent (presets are 0xRRGGBB; opacity is kept separately) */
static int get_color2(void) {
	return (int)RGBA_toRGB(CFG_getColor(2));
}
static void set_color2(int val) {
	CFG_setColor(2, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(2))));
}
static void reset_color2(void) {
	CFG_setColor(2, CFG_DEFAULT_COLOR2);
}

/* Color 3 - Secondary Accent (presets are 0xRRGGBB; opacity is kept separately) */
static int get_color3(void) {
	return (int)RGBA_toRGB(CFG_getColor(3));
}
static void set_color3(int val) {
	CFG_setColor(3, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(3))));
}
static void reset_color3(void) {
	CFG_setColor(3, CFG_DEFAULT_COLOR3);
}

/* Color 6 - Hint Info (presets are 0xRRGGBB; opacity is kept separately) */
static int get_color6(void) {
	return (int)RGBA_toRGB(CFG_getColor(6));
}
static void set_color6(int val) {
	CFG_setColor(6, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(6))));
}
static void reset_color6(void) {
	CFG_setColor(6, CFG_DEFAULT_COLOR6);
}

/* Color 4 - List Text (presets are 0xRRGGBB; opacity is kept separately) */
static int get_color4(void) {
	return (int)RGBA_toRGB(CFG_getColor(4));
}
static void set_color4(int val) {
	CFG_setColor(4, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(4))));
}
static void reset_color4(void) {
	CFG_setColor(4, CFG_DEFAULT_COLOR4);
}

/* Color 5 - List Text Selected (presets are 0xRRGGBB; opacity is kept separately) */
static int get_color5(void) {
	return (int)RGBA_toRGB(CFG_getColor(5));
}
static void set_color5(int val) {
	CFG_setColor(5, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(5))));
}
static void reset_color5(void) {
	CFG_setColor(5, CFG_DEFAULT_COLOR5);
}

/* Color opacity accessors — the RGB preset and the alpha are edited by
   separate list items, so these touch only the packed alpha byte. */
static int color_opacity_get(int id) {
	int pct = RGBA_alphaToPercent(RGBA_a(CFG_getColor(id)));
	pct = ((pct + 5) / 10) * 10; // snap to the 10% steps offered in the list
	if (pct < 10)
		pct = 10;
	if (pct > 100)
		pct = 100;
	return pct;
}
static void color_opacity_set(int id, int pct) {
	CFG_setColor(id, RGBA_withAlpha(CFG_getColor(id), RGBA_percentToAlpha(pct)));
}

static int get_color1_opacity(void) {
	return color_opacity_get(1);
}
static void set_color1_opacity(int v) {
	color_opacity_set(1, v);
}
static void reset_color1_opacity(void) {
	color_opacity_set(1, 100);
}
static int get_color2_opacity(void) {
	return color_opacity_get(2);
}
static void set_color2_opacity(int v) {
	color_opacity_set(2, v);
}
static void reset_color2_opacity(void) {
	color_opacity_set(2, 100);
}
static int get_color3_opacity(void) {
	return color_opacity_get(3);
}
static void set_color3_opacity(int v) {
	color_opacity_set(3, v);
}
static void reset_color3_opacity(void) {
	color_opacity_set(3, 100);
}

/* Show battery percent */
static int get_show_battery_percent(void) {
	return CFG_getShowBatteryPercent() ? 1 : 0;
}
static void set_show_battery_percent(int v) {
	CFG_setShowBatteryPercent(v != 0);
}
static void reset_show_battery_percent(void) {
	CFG_setShowBatteryPercent(CFG_DEFAULT_SHOWBATTERYPERCENT);
}

/* Show search hint */
static int get_show_search_hint(void) {
	return CFG_getShowSearchHint() ? 1 : 0;
}
static void set_show_search_hint(int v) {
	CFG_setShowSearchHint(v != 0);
}
static void reset_show_search_hint(void) {
	CFG_setShowSearchHint(CFG_DEFAULT_SHOWSEARCHHINT);
}

/* Show recent hint */
static int get_show_recent_hint(void) {
	return CFG_getShowRecentHint() ? 1 : 0;
}
static void set_show_recent_hint(int v) {
	CFG_setShowRecentHint(v != 0);
}
static void reset_show_recent_hint(void) {
	CFG_setShowRecentHint(CFG_DEFAULT_SHOWRECENTHINT);
}

/* Show netplay hint */
static int get_show_netplay_hint(void) {
	return CFG_getShowNetplayHint() ? 1 : 0;
}
static void set_show_netplay_hint(int v) {
	CFG_setShowNetplayHint(v != 0);
}
static void reset_show_netplay_hint(void) {
	CFG_setShowNetplayHint(CFG_DEFAULT_SHOWNETPLAYHINT);
}

/* Show menu animations */
static int get_menu_animations(void) {
	return CFG_getMenuAnimations() ? 1 : 0;
}
static void set_menu_animations(int v) {
	CFG_setMenuAnimations(v != 0);
}
static void reset_menu_animations(void) {
	CFG_setMenuAnimations(CFG_DEFAULT_SHOWMENUANIMATIONS);
}

/* Show menu transitions */
static int get_menu_transitions(void) {
	return CFG_getMenuTransitions() ? 1 : 0;
}
static void set_menu_transitions(int v) {
	CFG_setMenuTransitions(v != 0);
}
static void reset_menu_transitions(void) {
	CFG_setMenuTransitions(CFG_DEFAULT_SHOWMENUTRANSITIONS);
}

/* A tab's page with the tab hidden keeps only its first row, Visible */
static void show_tab_rows(SettingsPage* page, bool shown) {
	for (int i = 1; i < page->item_count; i++)
		page->items[i].visible = shown ? 1 : 0;
}

static bool layouts_tab_shown(int cat) {
	return cat == MENU_CAT_CONSOLES		 ? CFG_getShowEmulators()
		   : cat == MENU_CAT_COLLECTIONS ? CFG_getShowCollections()
										 : CFG_getShowTools();
}

/* Show each Layouts page's rows for the settings as they are now: a hidden tab's page only Visible; Home's layout label
   named after its layout (GRID, LIST or CAROUSEL; none for Minimal) over Art type for Grid, List art for List, or
   Orientation, Art type and Backdrop for Carousel; the Consoles tab's Orientation and its CAROUSEL label only while it
   is a Carousel; the game lists' layout label named after their layout (CAROUSEL, LIST or GRID; none for Minimal,
   which has no options) over its rows (Orientation, Art type and Backdrop for Carousel, List art for List, Art type for
   Grid); the hint rows while Button hints is Show. Each row sits under the row that shows it and a page's selection is
   a visible index, so a row that appears or disappears under the row being cycled leaves the highlight on that row. */
static void sync_layouts_rows(void) {
	if (!layouts_home_page.items)
		return; // the pages are being built
	show_tab_rows(&layouts_home_page, CFG_getShowHome());
	int home_style = CFG_getHomeStyle();
	int home_grid = CFG_getShowHome() && home_style == HOME_STYLE_GRID ? 1 : 0;
	int home_list = CFG_getShowHome() && home_style == HOME_STYLE_LIST ? 1 : 0;
	int home_carousel = CFG_getShowHome() && home_style == HOME_STYLE_CAROUSEL ? 1 : 0;
	if (home_style_label) {
		home_style_label->visible = home_grid || home_list || home_carousel;
		home_style_label->name = home_list ? "List" : home_carousel ? "Carousel"
																	: "Grid";
	}
	if (home_art_item)
		home_art_item->visible = home_grid;
	if (home_list_art_item)
		home_list_art_item->visible = home_list;
	SettingItem* home_carousel_rows[] = {home_orient_item, home_car_art_item, home_backdrop_item};
	for (int i = 0; i < 3; i++)
		if (home_carousel_rows[i])
			home_carousel_rows[i]->visible = home_carousel;

	int style = CFG_getGameListStyle();
	bool list = style == MENU_STYLE_LIST, carousel = style == MENU_STYLE_CAROUSEL, grid = style == MENU_STYLE_GRID;
	if (games_style_label) {
		games_style_label->visible = carousel || list || grid ? 1 : 0;
		games_style_label->name = list ? "List" : grid ? "Grid"
													   : "Carousel";
	}
	SettingItem* games_carousel_rows[] = {games_orient_item, games_car_art_item, games_backdrop_item};
	for (int i = 0; i < 3; i++)
		if (games_carousel_rows[i])
			games_carousel_rows[i]->visible = carousel ? 1 : 0;
	if (games_list_art_item)
		games_list_art_item->visible = list ? 1 : 0;
	if (games_grid_art_item)
		games_grid_art_item->visible = grid ? 1 : 0;

	for (int c = 0; c < MENU_CAT_COUNT; c++)
		show_tab_rows(&layouts_tab_pages[c], layouts_tab_shown(c));
	bool consoles_carousel =
		layouts_tab_shown(MENU_CAT_CONSOLES) && MenuStyle_mainMenuHasOrient(CFG_getMenuStyle(MENU_CAT_CONSOLES));
	if (consoles_carousel_label)
		consoles_carousel_label->visible = consoles_carousel ? 1 : 0;
	if (consoles_orient_item)
		consoles_orient_item->visible = consoles_carousel ? 1 : 0;
	if (consoles_bg_item) {
		// the controller, background or nothing: only the List and the Carousel draw it (Grid and Minimal don't)
		int st = CFG_getMenuStyle(MENU_CAT_CONSOLES);
		consoles_bg_item->visible =
			layouts_tab_shown(MENU_CAT_CONSOLES) && (st == MENU_STYLE_LIST || st == MENU_STYLE_CAROUSEL) ? 1 : 0;
	}

	for (int i = 1; i < layouts_hints_page.item_count; i++)
		layouts_hints_page.items[i].visible = CFG_getButtonHints() ? 1 : 0;

	/* No scroll fix-up for rows that went: the Settings rows scroll by pixels and clamp the scroll to the page's
	   height every frame (SR_keepInView), so a page never ends past its last row. */
}

/* The label of a stored value (the first label when it isn't one of the values) */
static const char* label_for(const char** labels, const int* values, int count, int v) {
	for (int i = 0; i < count; i++)
		if (values[i] == v)
			return labels[i];
	return labels[0];
}

/* The Layouts rows' summaries: a tab's layout, or Hidden */
static const char* summary_home(void) {
	return CFG_getShowHome() ? label_for(home_style_labels, home_style_values, HOME_STYLE_COUNT, CFG_getHomeStyle())
							 : "Hidden";
}
static const char* summary_games(void) {
	return CFG_getShowGames() ? label_for(game_list_style_labels, game_list_style_values, MENUSTYLE_GAMELIST_COUNT,
										  CFG_getGameListStyle())
							  : "Hidden";
}
static const char* summary_tab(int cat) {
	return layouts_tab_shown(cat) ? label_for(menu_style_labels, menu_style_values, MENUSTYLE_MAIN_COUNT,
											  CFG_getMenuStyle(cat))
								  : "Hidden";
}
static const char* summary_consoles(void) {
	return summary_tab(MENU_CAT_CONSOLES);
}
static const char* summary_collections(void) {
	return summary_tab(MENU_CAT_COLLECTIONS);
}
static const char* summary_tools(void) {
	return summary_tab(MENU_CAT_TOOLS);
}
/* Top row: Show when its rows all show, Hide when none does, else Custom */
static const char* summary_top_row(void) {
	bool tabs = CFG_getTabsShow(), name = CFG_getTabName();
	if (tabs != name)
		return "Custom";
	return tabs ? "Show" : "Hide";
}
static const char* summary_button_hints(void) {
	return CFG_getButtonHints() ? "Show" : "Hide";
}
static const char* summary_switcher(void) {
	return label_for(switcher_layout_labels, switcher_layout_values, SWITCHER_LAYOUT_COUNT, CFG_getSwitcherLayout());
}

/* Main menu tab styles, getter/setter/reset triples per category */
#define MENU_STYLE_CALLBACKS(_name, _cat)                        \
	static int get_menu_style_##_name(void) {                    \
		return CFG_getMenuStyle(_cat);                           \
	}                                                            \
	static void set_menu_style_##_name(int v) {                  \
		CFG_setMenuStyle(_cat, v);                               \
		sync_layouts_rows();                                     \
	}                                                            \
	static void reset_menu_style_##_name(void) {                 \
		CFG_setMenuStyle(_cat, CFG_DEFAULT_MENUSTYLE_FOR(_cat)); \
		sync_layouts_rows();                                     \
	}
MENU_STYLE_CALLBACKS(consoles, MENU_CAT_CONSOLES)
MENU_STYLE_CALLBACKS(collections, MENU_CAT_COLLECTIONS)
MENU_STYLE_CALLBACKS(tools, MENU_CAT_TOOLS)

/* The Consoles tab's Orientation: Collections and Tools never stand on end */
static int get_menu_orient_consoles(void) {
	return CFG_getMenuOrient(MENU_CAT_CONSOLES);
}
static void set_menu_orient_consoles(int v) {
	CFG_setMenuOrient(MENU_CAT_CONSOLES, v);
}
static void reset_menu_orient_consoles(void) {
	CFG_setMenuOrient(MENU_CAT_CONSOLES, CFG_DEFAULT_MENUORIENT);
}

/* Game list style and orientation */
static int get_game_list_style(void) {
	return CFG_getGameListStyle();
}
static void set_game_list_style(int v) {
	CFG_setGameListStyle(v);
	sync_layouts_rows();
}
static void reset_game_list_style(void) {
	CFG_setGameListStyle(CFG_DEFAULT_GAMELISTSTYLE);
	sync_layouts_rows();
}
/* Orientation (Horizontal, Vertical left, Vertical right): stored as the orientation and the vertical alignment */
static int get_game_list_orient3(void) {
	return MenuStyle_orient3(CFG_getGameListOrient(), CFG_getGameListVAlign());
}
static void set_game_list_orient3(int v) {
	CFG_setGameListOrient3(v);
}
static void reset_game_list_orient3(void) {
	CFG_setGameListOrient(CFG_DEFAULT_GAMELISTORIENT);
	CFG_setGameListVAlign(CFG_DEFAULT_GAMELISTVALIGN);
}
static int get_list_art(void) {
	return CFG_getGameListArt();
}
static void set_list_art(int v) {
	CFG_setGameListArt(v);
}
static void reset_list_art(void) {
	CFG_setGameListArt(CFG_DEFAULT_GAMELISTART);
}
static int get_game_list_grid_art(void) {
	return CFG_getGameListGridArt();
}
static void set_game_list_grid_art(int v) {
	CFG_setGameListGridArt(v);
}
static void reset_game_list_grid_art(void) {
	CFG_setGameListGridArt(CFG_DEFAULT_GAMELISTGRIDART);
}
static int get_car_art(void) {
	return CFG_getCarouselArt();
}
static void set_car_art(int v) {
	CFG_setCarouselArt(v);
}
static void reset_car_art(void) {
	CFG_setCarouselArt(CFG_DEFAULT_CAROUSELART);
}

/* Show/hide getter, setter and reset triples over a bool setting; _sync re-syncs the Layouts rows after a change */
#define BOOL_CALLBACKS(_name, _get, _set, _default, _sync) \
	static int get_##_name(void) {                         \
		return _get() ? 1 : 0;                             \
	}                                                      \
	static void set_##_name(int v) {                       \
		_set(v != 0);                                      \
		if (_sync)                                         \
			sync_layouts_rows();                           \
	}                                                      \
	static void reset_##_name(void) {                      \
		_set(_default);                                    \
		if (_sync)                                         \
			sync_layouts_rows();                           \
	}
BOOL_CALLBACKS(show_tools, CFG_getShowTools, CFG_setShowTools, CFG_DEFAULT_SHOWTOOLS, 1)
BOOL_CALLBACKS(show_home, CFG_getShowHome, CFG_setShowHome, CFG_DEFAULT_SHOWHOME, 1)
BOOL_CALLBACKS(show_games, CFG_getShowGames, CFG_setShowGames, CFG_DEFAULT_SHOWGAMES, 0)
BOOL_CALLBACKS(show_collections, CFG_getShowCollections, CFG_setShowCollections, CFG_DEFAULT_SHOWCOLLECTIONS, 1)
BOOL_CALLBACKS(show_emulators, CFG_getShowEmulators, CFG_setShowEmulators, CFG_DEFAULT_SHOWEMULATORS, 1)
BOOL_CALLBACKS(tabs_show, CFG_getTabsShow, CFG_setTabsShow, CFG_DEFAULT_TABSSHOW, 0)
BOOL_CALLBACKS(tab_name, CFG_getTabName, CFG_setTabName, CFG_DEFAULT_TABNAME, 0)
BOOL_CALLBACKS(button_hints, CFG_getButtonHints, CFG_setButtonHints, CFG_DEFAULT_BUTTONHINTS, 1)
BOOL_CALLBACKS(title_name, CFG_getTitleName, CFG_setTitleName, CFG_DEFAULT_TITLENAME, 0)
BOOL_CALLBACKS(title_count, CFG_getTitleCount, CFG_setTitleCount, CFG_DEFAULT_TITLECOUNT, 0)
BOOL_CALLBACKS(title_console, CFG_getTitleConsole, CFG_setTitleConsole, CFG_DEFAULT_TITLECONSOLE, 0)
BOOL_CALLBACKS(game_list_backdrop, CFG_getGameListBackdrop, CFG_setGameListBackdrop, CFG_DEFAULT_GAMELISTBACKDROP, 0)
BOOL_CALLBACKS(home_backdrop, CFG_getHomeCarouselBackdrop, CFG_setHomeCarouselBackdrop,
			   CFG_DEFAULT_HOMECAROUSELBACKDROP, 0)
BOOL_CALLBACKS(home_title_console, CFG_getHomeTitleConsole, CFG_setHomeTitleConsole, CFG_DEFAULT_HOMETITLECONSOLE, 0)

/* Per-page PAGE TITLE toggles (Name, Count) */
static int get_home_title_name(void) {
	return CFG_getTitlePageName(TITLE_PAGE_HOME) ? 1 : 0;
}
static void set_home_title_name(int v) {
	CFG_setTitlePageName(TITLE_PAGE_HOME, v != 0);
}
static void reset_home_title_name(void) {
	CFG_setTitlePageName(TITLE_PAGE_HOME, CFG_DEFAULT_TITLENAME);
}
#define TITLE_PAGE_CALLBACKS(_id, _page)                                     \
	static int get_##_id##_name(void) {                                      \
		return CFG_getTitlePageName(_page) ? 1 : 0;                          \
	}                                                                        \
	static void set_##_id##_name(int v) {                                    \
		CFG_setTitlePageName(_page, v != 0);                                 \
	}                                                                        \
	static void reset_##_id##_name(void) {                                   \
		CFG_setTitlePageName(_page, CFG_DEFAULT_TITLENAME);                  \
	}                                                                        \
	static int get_##_id##_count(void) {                                     \
		return CFG_getTitlePageCount(_page) ? 1 : 0;                         \
	}                                                                        \
	static void set_##_id##_count(int v) {                                   \
		CFG_setTitlePageCount(_page, v != 0);                                \
	}                                                                        \
	static void reset_##_id##_count(void) {                                  \
		CFG_setTitlePageCount(_page, CFG_DEFAULT_TITLEPAGECOUNT_FOR(_page)); \
	}
TITLE_PAGE_CALLBACKS(consoles_title, TITLE_PAGE_CONSOLES)
TITLE_PAGE_CALLBACKS(collections_title, TITLE_PAGE_COLLECTIONS)
TITLE_PAGE_CALLBACKS(tools_title, TITLE_PAGE_TOOLS)
BOOL_CALLBACKS(home_stats, CFG_getHomeStats, CFG_setHomeStats, CFG_DEFAULT_HOMESTATS, 0)
BOOL_CALLBACKS(grid_ring, CFG_getGridRing, CFG_setGridRing, CFG_DEFAULT_GRIDRING, 0)
BOOL_CALLBACKS(a_resumes, CFG_getAResumes, CFG_setAResumes, CFG_DEFAULT_ARESUMES, 0)

/* A page's INFO toggles (Achievements, Play time) */
#define INFO_CALLBACKS(_name, _page)                  \
	static int get_##_name##_ach(void) {              \
		return CFG_getInfoAch(_page) ? 1 : 0;         \
	}                                                 \
	static void set_##_name##_ach(int v) {            \
		CFG_setInfoAch(_page, v != 0);                \
	}                                                 \
	static void reset_##_name##_ach(void) {           \
		CFG_setInfoAch(_page, CFG_DEFAULT_INFOACH);   \
	}                                                 \
	static int get_##_name##_time(void) {             \
		return CFG_getInfoTime(_page) ? 1 : 0;        \
	}                                                 \
	static void set_##_name##_time(int v) {           \
		CFG_setInfoTime(_page, v != 0);               \
	}                                                 \
	static void reset_##_name##_time(void) {          \
		CFG_setInfoTime(_page, CFG_DEFAULT_INFOTIME); \
	}
INFO_CALLBACKS(home_info, INFO_PAGE_HOME)
INFO_CALLBACKS(games_info, INFO_PAGE_GAMES)
INFO_CALLBACKS(switcher_info, INFO_PAGE_SWITCHER)

#define INFO_DETAILS_CALLBACKS(_name, _page)                \
	static int get_##_name##_details(void) {                \
		return CFG_getInfoDetails(_page) ? 1 : 0;           \
	}                                                       \
	static void set_##_name##_details(int v) {              \
		CFG_setInfoDetails(_page, v != 0);                  \
	}                                                       \
	static void reset_##_name##_details(void) {             \
		CFG_setInfoDetails(_page, CFG_DEFAULT_INFODETAILS); \
	}
INFO_DETAILS_CALLBACKS(home_info, INFO_PAGE_HOME)
INFO_DETAILS_CALLBACKS(games_info, INFO_PAGE_GAMES)

/* Home layout */
static int get_home_style(void) {
	return CFG_getHomeStyle();
}
static void set_home_style(int v) {
	CFG_setHomeStyle(v);
	sync_layouts_rows();
}
static void reset_home_style(void) {
	CFG_setHomeStyle(CFG_DEFAULT_HOMESTYLE);
	sync_layouts_rows();
}
static int get_home_art(void) {
	return CFG_getHomeGridArt();
}
static void set_home_art(int v) {
	CFG_setHomeGridArt(v);
}
static void reset_home_art(void) {
	CFG_setHomeGridArt(CFG_DEFAULT_HOMEGRIDART);
}
static int get_home_list_art(void) {
	return CFG_getHomeListArt();
}
static void set_home_list_art(int v) {
	CFG_setHomeListArt(v);
}
static void reset_home_list_art(void) {
	CFG_setHomeListArt(CFG_DEFAULT_HOMELISTART);
}
static int get_home_car_art(void) {
	return CFG_getHomeCarouselArt();
}
static void set_home_car_art(int v) {
	CFG_setHomeCarouselArt(v);
}
static void reset_home_car_art(void) {
	CFG_setHomeCarouselArt(CFG_DEFAULT_HOMECAROUSELART);
}
/* Home Carousel's Orientation (Horizontal, Vertical left, Vertical right): stored as the orientation and the vertical
   alignment */
static int get_home_orient3(void) {
	return CFG_getHomeOrient3();
}
static void set_home_orient3(int v) {
	CFG_setHomeOrient3(v);
}
static void reset_home_orient3(void) {
	CFG_setHomeOrient3(MENU_ORIENT3_VLEFT); // the side back to Left: Horizontal alone keeps the stored side
	CFG_setHomeOrient3(MENU_ORIENT3_HORIZONTAL);
}

/* Home's shelves, one Show / Hide row each */
#define HOME_SHELF_CALLBACKS(_name, _shelf)              \
	static int get_##_name(void) {                       \
		return CFG_getHomeShelf(_shelf) ? 1 : 0;         \
	}                                                    \
	static void set_##_name(int v) {                     \
		CFG_setHomeShelf(_shelf, v != 0);                \
	}                                                    \
	static void reset_##_name(void) {                    \
		CFG_setHomeShelf(_shelf, CFG_DEFAULT_HOMESHELF); \
	}
HOME_SHELF_CALLBACKS(shelf_most_played, HOME_SHELF_MOST_PLAYED)
HOME_SHELF_CALLBACKS(shelf_not_started, HOME_SHELF_NOT_STARTED)
HOME_SHELF_CALLBACKS(shelf_pick_up, HOME_SHELF_PICK_UP)

/* Appearance's Unselected art */
static int get_unselected_art(void) {
	return CFG_getUnselectedArt();
}
static void set_unselected_art(int v) {
	CFG_setUnselectedArt(v);
}
static void reset_unselected_art(void) {
	CFG_setUnselectedArt(CFG_DEFAULT_UNSELECTEDART);
}

/* Consoles background: what draws behind the Consoles tab */
static const char* console_art_labels[] = {"Controller", "Background", "None"};
static int console_art_values[] = {CONSOLE_ART_CONTROLLER, CONSOLE_ART_BACKGROUND, CONSOLE_ART_NONE};
static int get_console_art(void) {
	return CFG_getConsoleArt();
}
static void set_console_art(int v) {
	CFG_setConsoleArt(v);
}
static void reset_console_art(void) {
	CFG_setConsoleArt(CFG_DEFAULT_CONSOLEART);
}

/* Game Switcher layout */
static int get_switcher_layout(void) {
	return CFG_getSwitcherLayout();
}
static void set_switcher_layout(int v) {
	CFG_setSwitcherLayout(v);
}
static void reset_switcher_layout(void) {
	CFG_setSwitcherLayout(CFG_DEFAULT_SWITCHERLAYOUT);
}


// ============================================
// Display callbacks
// ============================================

static int get_brightness(void) {
	return GetBrightness();
}
static void set_brightness(int v) {
	SetBrightness(v);
}
static void reset_brightness(void) {
	SetBrightness(SETTINGS_DEFAULT_BRIGHTNESS);
}

static int get_colortemp(void) {
	return GetColortemp();
}
static void set_colortemp(int v) {
	SetColortemp(v);
}
static void reset_colortemp(void) {
	SetColortemp(SETTINGS_DEFAULT_COLORTEMP);
}

static int get_contrast(void) {
	return GetContrast();
}
static void set_contrast(int val) {
	SetContrast(val);
}
static void reset_contrast(void) {
	SetContrast(SETTINGS_DEFAULT_CONTRAST);
}

static int get_saturation(void) {
	return GetSaturation();
}
static void set_saturation(int val) {
	SetSaturation(val);
}
static void reset_saturation(void) {
	SetSaturation(SETTINGS_DEFAULT_SATURATION);
}

static int get_exposure(void) {
	return GetExposure();
}
static void set_exposure(int val) {
	SetExposure(val);
}
static void reset_exposure(void) {
	SetExposure(SETTINGS_DEFAULT_EXPOSURE);
}

// ============================================
// System callbacks
// ============================================


static int get_screen_timeout(void) {
	return (int)CFG_getScreenTimeoutSecs();
}
static void set_screen_timeout(int val) {
	CFG_setScreenTimeoutSecs((uint32_t)val);
}
static void reset_screen_timeout(void) {
	CFG_setScreenTimeoutSecs(CFG_DEFAULT_SCREENTIMEOUTSECS);
}

static int get_suspend_timeout(void) {
	return (int)CFG_getSuspendTimeoutSecs();
}
static void set_suspend_timeout(int val) {
	CFG_setSuspendTimeoutSecs((uint32_t)val);
}
static void reset_suspend_timeout(void) {
	CFG_setSuspendTimeoutSecs(CFG_DEFAULT_SUSPENDTIMEOUTSECS);
}

static int get_haptics(void) {
	return CFG_getHaptics() ? 1 : 0;
}
static void set_haptics(int v) {
	CFG_setHaptics(v != 0);
}
static void reset_haptics(void) {
	CFG_setHaptics(CFG_DEFAULT_HAPTICS);
}

static void sync_hint_labels_visibility(void) {
	if (hint_labels_item)
		hint_labels_item->visible = (CFG_getButtonLayout() == BUTTON_LAYOUT_XBOX) ? 1 : 0;
}
static int get_button_layout(void) {
	return CFG_getButtonLayout();
}
static void set_button_layout(int v) {
	CFG_setButtonLayout(v);
	sync_hint_labels_visibility();
	PAD_reloadHintLabels();
}
static void reset_button_layout(void) {
	CFG_setButtonLayout(CFG_DEFAULT_BUTTON_LAYOUT);
	sync_hint_labels_visibility();
	PAD_reloadHintLabels();
}
static int get_hint_labels(void) {
	return CFG_getHintLabels() ? 1 : 0;
}
static void set_hint_labels(int v) {
	CFG_setHintLabels(v != 0);
	PAD_reloadHintLabels();
}
static void reset_hint_labels(void) {
	CFG_setHintLabels(CFG_DEFAULT_HINT_LABELS);
	PAD_reloadHintLabels();
}

static int get_rumble_strength(void) {
	return GetRumbleStrength();
}
static void set_rumble_strength(int level) {
	SetRumbleStrength(level);
	VIB_previewStrength(); // let the user feel the level they just picked
}
static void reset_rumble_strength(void) {
	SetRumbleStrength(VIB_LEVEL_NORMAL);
	VIB_previewStrength();
}

static int get_default_view(void) {
	return CFG_getDefaultView();
}
static void set_default_view(int val) {
	CFG_setDefaultView(val);
}
static void reset_default_view(void) {
	CFG_setDefaultView(CFG_DEFAULT_VIEW);
}

static int get_switcher_resumable_only(void) {
	return CFG_getGameSwitcherResumableOnly() ? 1 : 0;
}
static void set_switcher_resumable_only(int v) {
	CFG_setGameSwitcherResumableOnly(v != 0);
}
static void reset_switcher_resumable_only(void) {
	CFG_setGameSwitcherResumableOnly(CFG_DEFAULT_GAMESWITCHERRESUMABLEONLY);
}

static int get_clock24h(void) {
	return CFG_getClock24H() ? 1 : 0;
}
static void set_clock24h(int v) {
	CFG_setClock24H(v != 0);
}
static void reset_clock24h(void) {
	CFG_setClock24H(CFG_DEFAULT_CLOCK24H);
}

static int get_show_clock(void) {
	return CFG_getShowClock() ? 1 : 0;
}
static void set_show_clock(int v) {
	CFG_setShowClock(v != 0);
}
static void reset_show_clock(void) {
	CFG_setShowClock(CFG_DEFAULT_SHOWCLOCK);
}

static int get_ntp(void) {
	return TIME_getNetworkTimeSync() ? 1 : 0;
}
static void set_ntp(int v) {
	TIME_setNetworkTimeSync(v != 0);
}
static void reset_ntp(void) {
	TIME_setNetworkTimeSync(false);
}

static int get_timezone(void) {
	char* current = TIME_getCurrentTimezone();
	if (!current)
		return 0;
	int result = 0;
	for (int i = 0; i < tz_count; i++) {
		if (strcmp(timezones[i], current) == 0) {
			result = i;
			break;
		}
	}
	free(current);
	return result;
}
static void set_timezone(int idx) {
	if (idx >= 0 && idx < tz_count)
		TIME_setCurrentTimezone(timezones[idx]);
}
static void reset_timezone(void) {
	TIME_setCurrentTimezone("Asia/Shanghai");
}

static int get_save_format(void) {
	return CFG_getSaveFormat();
}
static void set_save_format(int val) {
	CFG_setSaveFormat(val);
}
static void reset_save_format(void) {
	CFG_setSaveFormat(CFG_DEFAULT_SAVEFORMAT);
}

static int get_state_format(void) {
	return CFG_getStateFormat();
}
static void set_state_format(int val) {
	CFG_setStateFormat(val);
}
static void reset_state_format(void) {
	CFG_setStateFormat(CFG_DEFAULT_STATEFORMAT);
}

static int get_use_extracted_filename(void) {
	return CFG_getUseExtractedFileName() ? 1 : 0;
}
static void set_use_extracted_filename(int v) {
	CFG_setUseExtractedFileName(v != 0);
}
static void reset_use_extracted_filename(void) {
	CFG_setUseExtractedFileName(CFG_DEFAULT_EXTRACTEDFILENAME);
}

static int get_power_off_protection(void) {
	return CFG_getPowerOffProtection() ? 1 : 0;
}
static void set_power_off_protection(int v) {
	CFG_setPowerOffProtection(v != 0);
}
static void reset_power_off_protection(void) {
	CFG_setPowerOffProtection(CFG_DEFAULT_POWEROFFPROTECTION);
}

static int get_fan_speed(void) {
	return GetFanSpeed();
}
static void set_fan_speed(int val) {
	SetFanSpeed(val);
}
static void reset_fan_speed(void) {
	SetFanSpeed(SETTINGS_DEFAULT_FAN_SPEED);
}

// ============================================
// FN Switch callbacks
// ============================================

static int get_fn_volume(void) {
	return GetFnVolume();
}
static void set_fn_volume(int val) {
	SetFnVolume(val);
}
static void reset_fn_volume(void) {
	SetFnVolume(0);
}

static int get_fn_leds(void) {
	return CFG_getFnLEDs() ? 1 : 0;
}
static void set_fn_leds(int v) {
	CFG_setFnLEDs(v != 0);
}
static void reset_fn_leds(void) {
	CFG_setFnLEDs(CFG_DEFAULT_FNLEDS);
}

static int get_fn_brightness(void) {
	return GetFnBrightness();
}
static void set_fn_brightness(int val) {
	SetFnBrightness(val);
}
static void reset_fn_brightness(void) {
	SetFnBrightness(SETTINGS_DEFAULT_FN_NO_CHANGE);
}

static int get_fn_colortemp(void) {
	return GetFnColortemp();
}
static void set_fn_colortemp(int val) {
	SetFnColortemp(val);
}
static void reset_fn_colortemp(void) {
	SetFnColortemp(SETTINGS_DEFAULT_FN_NO_CHANGE);
}

static int get_fn_contrast(void) {
	return GetFnContrast();
}
static void set_fn_contrast(int val) {
	SetFnContrast(val);
}
static void reset_fn_contrast(void) {
	SetFnContrast(SETTINGS_DEFAULT_FN_NO_CHANGE);
}

static int get_fn_saturation(void) {
	return GetFnSaturation();
}
static void set_fn_saturation(int val) {
	SetFnSaturation(val);
}
static void reset_fn_saturation(void) {
	SetFnSaturation(SETTINGS_DEFAULT_FN_NO_CHANGE);
}

static int get_fn_exposure(void) {
	return GetFnExposure();
}
static void set_fn_exposure(int val) {
	SetFnExposure(val);
}
static void reset_fn_exposure(void) {
	SetFnExposure(SETTINGS_DEFAULT_FN_NO_CHANGE);
}

// ============================================
// Notification callbacks
// ============================================

static int get_notify_save(void) {
	return CFG_getNotifyManualSave() ? 1 : 0;
}
static void set_notify_save(int v) {
	CFG_setNotifyManualSave(v != 0);
}
static void reset_notify_save(void) {
	CFG_setNotifyManualSave(CFG_DEFAULT_NOTIFY_MANUAL_SAVE);
}

static int get_notify_load(void) {
	return CFG_getNotifyLoad() ? 1 : 0;
}
static void set_notify_load(int v) {
	CFG_setNotifyLoad(v != 0);
}
static void reset_notify_load(void) {
	CFG_setNotifyLoad(CFG_DEFAULT_NOTIFY_LOAD);
}

static int get_notify_screenshot(void) {
	return CFG_getNotifyScreenshot() ? 1 : 0;
}
static void set_notify_screenshot(int v) {
	CFG_setNotifyScreenshot(v != 0);
}
static void reset_notify_screenshot(void) {
	CFG_setNotifyScreenshot(CFG_DEFAULT_NOTIFY_SCREENSHOT);
}

static int get_notify_adjustments(void) {
	return CFG_getNotifyAdjustments() ? 1 : 0;
}
static void set_notify_adjustments(int v) {
	CFG_setNotifyAdjustments(v != 0);
}
static void reset_notify_adjustments(void) {
	CFG_setNotifyAdjustments(CFG_DEFAULT_NOTIFY_ADJUSTMENTS);
}

static int get_notify_duration(void) {
	return CFG_getNotifyDuration();
}
static void set_notify_duration(int val) {
	CFG_setNotifyDuration(val);
}
static void reset_notify_duration(void) {
	CFG_setNotifyDuration(CFG_DEFAULT_NOTIFY_DURATION);
}

// ============================================
// About page static display callbacks
// ============================================

static char about_nxredux_version[128] = "";
static char about_release_date[128] = "";
static char about_platform[128] = "";
static char about_os_version[128] = "";
static char about_busybox_version[128] = "";

static const char* get_about_version(void) {
	return about_nxredux_version;
}
static const char* get_about_release_date(void) {
	return about_release_date;
}
static const char* get_about_platform(void) {
	return about_platform;
}
static const char* get_about_os_version(void) {
	return about_os_version;
}
static const char* get_about_busybox(void) {
	return about_busybox_version;
}
// MiSans' license requires the software itself to say it uses MiSans
static void init_about_info(void) {
	/* NxRedux version: read from version.txt and format as "tag (name-hash)" */
	char version_path[MAX_PATH];
	snprintf(version_path, sizeof(version_path), "%s/version.txt", ROOT_SYSTEM_PATH);
	FILE* vf = fopen(version_path, "r");
	if (vf) {
		char line_buf[256];
		char release_name[256] = {0};
		char build_hash[256] = {0};
		char build_tag[256] = {0};
		char commit_date[256] = {0};
		int line_num = 0;
		while (fgets(line_buf, sizeof(line_buf), vf) && line_num < 4) {
			line_num++;
			int len = (int)strlen(line_buf);
			while (len > 0 && (line_buf[len - 1] == '\n' || line_buf[len - 1] == '\r'))
				line_buf[--len] = '\0';
			if (line_num == 1)
				strncpy(release_name, line_buf, sizeof(release_name) - 1);
			else if (line_num == 2)
				strncpy(build_hash, line_buf, sizeof(build_hash) - 1);
			else if (line_num == 3)
				strncpy(build_tag, line_buf, sizeof(build_tag) - 1);
			else if (line_num == 4)
				strncpy(commit_date, line_buf, sizeof(commit_date) - 1);
		}
		fclose(vf);
		/* Version: use tag if available, otherwise release name */
		if (build_tag[0] && strcmp(build_tag, "untagged") != 0)
			strncpy(about_nxredux_version, build_tag, sizeof(about_nxredux_version) - 1);
		else
			strncpy(about_nxredux_version, release_name, sizeof(about_nxredux_version) - 1);
		about_nxredux_version[sizeof(about_nxredux_version) - 1] = '\0';
		/* Release date: line 4 is the HEAD commit date (YYYYMMDD) written by the
		 * top-level Makefile. Older version.txt files lack it, so fall back to
		 * the date embedded in a dev release name ("NXRedux-20260221"). Tagged
		 * releases are named after the tag, which carries no date. */
		const char* date_src = NULL;
		if (strlen(commit_date) == 8 && strspn(commit_date, "0123456789") == 8) {
			date_src = commit_date;
		} else {
			char* dash = strchr(release_name, '-');
			if (dash && strlen(dash + 1) >= 8 && strspn(dash + 1, "0123456789") >= 8)
				date_src = dash + 1;
		}
		if (date_src) {
			snprintf(about_release_date, sizeof(about_release_date),
					 "%.4s-%.2s-%.2s (%s)", date_src, date_src + 4, date_src + 6, build_hash);
		} else {
			snprintf(about_release_date, sizeof(about_release_date), "%s (%s)", release_name, build_hash);
		}
	}

	/* Platform */
	char* model = PLAT_getModel();
	if (model) {
		strncpy(about_platform, model, sizeof(about_platform) - 1);
		about_platform[sizeof(about_platform) - 1] = '\0';
	}

	/* Stock OS version */
	PLAT_getOsVersionInfo(about_os_version, sizeof(about_os_version));

	/* BusyBox version */
	char bb_output[512];
	if (run_cmd_capture("cat --help 2>&1", bb_output, sizeof(bb_output)) >= 0) {
		extract_busybox_version(bb_output, about_busybox_version, sizeof(about_busybox_version));
	}
	if (!about_busybox_version[0]) {
		strncpy(about_busybox_version, "BusyBox version not found.", sizeof(about_busybox_version) - 1);
	}
}

// ============================================
// Menu item arrays (static allocation)
// ============================================

#define MAX_APPEARANCE_ITEMS 28
#define MAX_LAYOUTS_ITEMS 14	 // the root: 12 rows
#define MAX_LAYOUTS_SUB_ITEMS 22 // a Layouts page's rows (the Home page has the most: 20)
#define MAX_DISPLAY_ITEMS 8
#define MAX_SYSTEM_ITEMS 28
#define MAX_FN_ITEMS 20
#define MAX_FNKEY_ITEMS 3
#define MAX_NOTIFY_ITEMS 8
#define MAX_ABOUT_ITEMS 16
#define MAX_SIMPLE_MODE_ITEMS 2
#define MAX_SHORTCUT_ITEMS (SHORTCUT_COUNT + 1)
#define MAX_MAIN_ITEMS 18

static SettingItem appearance_items[MAX_APPEARANCE_ITEMS];
static SettingItem layouts_items[MAX_LAYOUTS_ITEMS];
static SettingItem layouts_home_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_games_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_tab_items[MENU_CAT_COUNT][MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_toprow_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_hints_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem layouts_switcher_items[MAX_LAYOUTS_SUB_ITEMS];
static SettingItem display_items[MAX_DISPLAY_ITEMS];
static SettingItem system_items[MAX_SYSTEM_ITEMS];
static SettingItem fn_items[MAX_FN_ITEMS];
static SettingItem fnkey_items[MAX_FNKEY_ITEMS];
static SettingItem shortcut_items[MAX_SHORTCUT_ITEMS];
static SettingItem notify_items[MAX_NOTIFY_ITEMS];
static SettingItem about_items[MAX_ABOUT_ITEMS];
static SettingItem simple_mode_items[MAX_SIMPLE_MODE_ITEMS];
static SettingItem main_items[MAX_MAIN_ITEMS];

static SettingsPage appearance_page;
static SettingsPage display_page;
static SettingsPage system_page;
static SettingsPage fn_switch_page; /* wraps fn_items into "FN Switch" titled page */
static SettingsPage fn_keys_page;
static SettingsPage shortcuts_page;
static SettingsPage notify_page;
static SettingsPage about_page;
static SettingsPage simple_mode_page;
static SettingsPage main_page;

/* WiFi/BT/LED pages (created upfront in build_menu_tree) */
static SettingsPage* wifi_page_ptr = NULL;
static SettingsPage* bt_page_ptr = NULL;
static SettingsPage* audio_page_ptr = NULL;
static SettingsPage* led_page_ptr = NULL;
static SettingsPage* dev_page_ptr = NULL;

static SDL_Surface* g_screen = NULL;

// Blocking PIN dialog on g_screen. Returns true and fills pin_out (5 bytes)
// on confirm, false on cancel.
static bool run_pin_dialog(const char* title, const char* error, char* pin_out) {
	if (!g_screen)
		return false;
	return UI_pinModal(g_screen, title, error, pin_out, &app_quit, false, true);
}

// Blocking confirmation modal on g_screen. A confirms, B cancels.
static bool run_confirm_dialog(const char* title, const char* subtitle) {
	if (!g_screen)
		return false;
	return UI_confirmModal(g_screen, title, subtitle, &app_quit, false, true);
}

// Every page's "Reset to defaults" asks first: one press would otherwise wipe the whole menu's choices.
static bool confirm_reset_page(void) {
	return run_confirm_dialog("Reset to defaults?", "Every option in this menu goes back to its default value.");
}

// Blocking full-screen help for Simple Mode. B closes.
static void show_simple_mode_help(void) {
	if (!g_screen)
		return;

	char* help_text =
		"Simple Mode hides Tools and the game\n"
		"menu's Delete, Rename, Pin and options,\n"
		"and replaces Options with Reset in-game.\n"
		"\n"
		"Settings stays on the home screen,\n"
		"protected by a PIN set when enabling\n"
		"Simple Mode.\n"
		"\n"
		"Forgot the PIN? On the SD card, delete:\n"
		".userdata/shared/enable-simple-mode";

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B))
			break;

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			GFX_clear(g_screen);
			UI_renderMenuBar(g_screen, "Settings | Simple Mode");
			GFX_blitMessage(font.small, help_text, g_screen,
							&(SDL_Rect){UI_listTextX(), 0, g_screen->w - 2 * UI_listTextX(), g_screen->h});
			UI_renderButtonHintBar(g_screen, (char*[]){"B", "CLOSE", NULL});
			GFX_flip(g_screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	PAD_poll();
	PAD_reset(); // don't leak the close press to the menu underneath
}

// ============================================
// Emulator shortcut callbacks
// ============================================

// minarch reads these at every game launch (common/emu_shortcuts.h).
static int shortcut_labels[SHORTCUT_COUNT];
static char shortcuts_path[MAX_PATH];
static int shortcuts_dirty = 0;

#define SHORTCUT_CAPTURE_MS 5000

static void shortcuts_load(void) {
	EmuShortcuts_getPath(shortcuts_path, sizeof(shortcuts_path), USERDATA_PATH, getenv("DEVICE"));
	EmuShortcuts_read(shortcuts_path, shortcut_labels);
}
static void shortcuts_save(void) {
	shortcuts_dirty = 0;
	if (!EmuShortcuts_write(shortcuts_path, shortcut_labels))
		LOG_error("Failed to write %s\n", shortcuts_path);
}
// Capture, clear and reset write right away. A change through the setter only marks the file dirty; it is written
// when the page closes or Settings exits.
static void shortcuts_flush(void) {
	if (shortcuts_dirty)
		shortcuts_save();
}
static void shortcuts_page_hide(SettingsPage* page) {
	(void)page;
	shortcuts_flush();
}
static int shortcut_get(int id) {
	return shortcut_labels[id];
}
// rows this device shows (the page build below skips the same ones)
static int shortcut_shown(int id) {
	if (id >= SHORTCUT_TOGGLE_TURBO_A && id <= SHORTCUT_TOGGLE_TURBO_R2)
		return PLAT_canTurbo();
	if (id == SHORTCUT_TOGGLE_DPAD_JOYSTICK)
		return PLAT_canDpadJoystick();
	return 1;
}
// the shown shortcut other than id on label, or -1: one button, one shortcut
static int shortcut_owner(int label, int id) {
	int shown[SHORTCUT_COUNT];
	for (int i = 0; i < SHORTCUT_COUNT; i++)
		shown[i] = shortcut_shown(i) ? shortcut_labels[i] : 0;
	return EmuShortcuts_labelOwner(shown, label, id);
}
static int shortcut_taken(int label, int id) {
	return EmuShortcuts_isReserved(label) || shortcut_owner(label, id) >= 0;
}
static void shortcut_set(int id, int label) {
	if (label < 0 || label >= SHORTCUT_LABEL_COUNT)
		label = 0;
	if (shortcut_taken(label, id)) {
		// step past taken ones in the direction the new label lies from the old
		// (a captured or reset label that is taken); NONE is never taken, so this stops
		int fwd = (label - shortcut_labels[id] + SHORTCUT_LABEL_COUNT) % SHORTCUT_LABEL_COUNT <= SHORTCUT_LABEL_COUNT / 2;
		while (shortcut_taken(label, id))
			label = (label + (fwd ? 1 : SHORTCUT_LABEL_COUNT - 1)) % SHORTCUT_LABEL_COUNT;
	}
	if (shortcut_labels[id] == label)
		return;
	shortcut_labels[id] = label;
	shortcuts_dirty = 1;
}

// Blocking "press a button" capture, like minarch's in-game binder: the first
// button pressed (UP..R4) is bound, as MENU+button when MENU is held. B on its
// own, or SHORTCUT_CAPTURE_MS without a press, cancels. A button another
// shortcut has is refused with its name, and the capture keeps waiting.
static void shortcut_capture(int id) {
	if (!g_screen)
		return;

	// holding MENU for a combo outlasts keymon's long press; keep the OSD down
	touch(OSD_SUPPRESS_PATH);
	PAD_reset(); // the A that opened the capture is still down
	uint32_t start = SDL_GetTicks();
	int label = -1;
	int reserved = 0; // MENU+SELECT was pressed: say why it didn't bind and keep waiting
	int refused = 0;  // label of a button another shortcut has, same idea
	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();

		int menu = PAD_isPressed(BTN_MENU);
		if (PAD_justPressed(BTN_B) && !menu)
			break;
		for (int btn_id = 0; btn_id < SHORTCUT_BUTTON_COUNT; btn_id++) {
			if (PAD_justPressed(1 << btn_id)) {
				label = EmuShortcuts_toLabel(btn_id, menu);
				break;
			}
		}
		if (EmuShortcuts_isReserved(label)) {
			label = -1;
			reserved = 1;
			refused = 0;
			start = SDL_GetTicks(); // a fresh countdown for the next try
		} else if (label > 0 && shortcut_owner(label, id) >= 0) {
			refused = label;
			reserved = 0;
			label = -1;
			start = SDL_GetTicks();
		}
		if (label >= 0)
			break;

		uint32_t elapsed = SDL_GetTicks() - start;
		if (elapsed >= SHORTCUT_CAPTURE_MS)
			break;

		char hint[128];
		if (refused)
			snprintf(hint, sizeof(hint), "%s is used by %s.\nPress another button.",
					 button_labels[refused], shortcut_names[shortcut_owner(refused, id)]);
		else
			snprintf(hint, sizeof(hint), "%s",
					 reserved ? "MENU+SELECT opens the Game Switcher.\nPress another button."
							  : "Press a button, or hold MENU\nand press a button.");
		char text[256];
		snprintf(text, sizeof(text),
				 "%s\n\n%s\n\n%u",
				 shortcut_names[id], hint,
				 (unsigned)((SHORTCUT_CAPTURE_MS - elapsed + 999) / 1000));
		GFX_clear(g_screen);
		UI_renderMenuBar(g_screen, "Settings | Emulator Shortcuts");
		GFX_blitMessage(font.small, text, g_screen,
						&(SDL_Rect){UI_listTextX(), 0, g_screen->w - 2 * UI_listTextX(), g_screen->h});
		UI_renderButtonHintBar(g_screen, (char*[]){"B", "CANCEL", NULL});
		GFX_flip(g_screen);
	}
	unlink(OSD_SUPPRESS_PATH);
	PAD_poll();
	PAD_reset(); // don't leak the bound press to the menu underneath

	if (label >= 0) {
		shortcut_set(id, label);
		shortcuts_flush();
	}
}

// one get/set/clear/capture set per shortcut (the menu callbacks take no argument)
#define SHORTCUT_CALLBACKS_(id, name)         \
	static int get_shortcut_##id(void) {      \
		return shortcut_get(SHORTCUT_##id);   \
	}                                         \
	static void set_shortcut_##id(int v) {    \
		shortcut_set(SHORTCUT_##id, v);       \
	}                                         \
	static void clear_shortcut_##id(void) {   \
		shortcut_set(SHORTCUT_##id, 0);       \
		shortcuts_flush();                    \
	}                                         \
	static void capture_shortcut_##id(void) { \
		shortcut_capture(SHORTCUT_##id);      \
	}
SHORTCUT_LIST(SHORTCUT_CALLBACKS_)
#undef SHORTCUT_CALLBACKS_

typedef struct ShortcutRow {
	int (*get)(void);
	void (*set)(int);
	void (*clear)(void);
	void (*capture)(void);
} ShortcutRow;
#define SHORTCUT_ROW_(id, name) [SHORTCUT_##id] = {get_shortcut_##id, set_shortcut_##id, clear_shortcut_##id, capture_shortcut_##id},
static const ShortcutRow shortcut_rows[SHORTCUT_COUNT] = {SHORTCUT_LIST(SHORTCUT_ROW_)};
#undef SHORTCUT_ROW_

// ============================================
// Simple Mode callbacks
// ============================================

static int get_simple_mode(void) {
	return exists((char*)SIMPLE_MODE_PATH) ? 1 : 0;
}
static void set_simple_mode(int v) {
	if (v) {
		if (exists((char*)SIMPLE_MODE_PATH))
			return; // already on

		char pin[PINDIALOG_PIN_LEN + 1];
		char confirm[PINDIALOG_PIN_LEN + 1];
		const char* error = NULL;
		while (1) {
			if (!run_pin_dialog("Set Settings PIN", error, pin))
				return; // cancelled: leave Simple Mode off
			if (!run_pin_dialog("Confirm Settings PIN", NULL, confirm))
				return;
			if (strcmp(pin, confirm) == 0)
				break;
			error = "PINs did not match. Try again.";
		}
		putFile((char*)SIMPLE_MODE_PATH, pin);
	} else {
		unlink(SIMPLE_MODE_PATH);
	}
}
static void reset_simple_mode(void) {
	unlink(SIMPLE_MODE_PATH);
}

// ============================================
// F1/F2 key tool shortcuts (Brick family)
// ============================================

#define MAX_FN_TOOLS 64

typedef struct {
	char path[256]; // SD-relative, matches what CFG_setFn1Tool stores
	char name[128]; // pak basename without ".pak"
} FnTool;

// Slot 0 is "Off" (empty path); the rest are the launchable tool paks.
static FnTool fn_tools[MAX_FN_TOOLS + 1];
static const char* fn_tool_labels[MAX_FN_TOOLS + 1];
static int fn_tool_count = 0;

static int fn_tool_cmp(const void* a, const void* b) {
	return strcasecmp(((const FnTool*)a)->name, ((const FnTool*)b)->name);
}

static void fn_tools_add(const char* dir, const char* pak_name) {
	if (fn_tool_count > MAX_FN_TOOLS)
		return;

	char full[MAX_PATH];
	snprintf(full, sizeof(full), "%s/%s", dir, pak_name);
	char launch[MAX_PATH];
	snprintf(launch, sizeof(launch), "%s/launch.sh", full);
	if (!exists(launch))
		return; // only launchable paks are assignable

	FnTool* tool = &fn_tools[fn_tool_count];
	snprintf(tool->name, sizeof(tool->name), "%s", pak_name);
	char* dot = strrchr(tool->name, '.');
	if (dot)
		*dot = '\0';

	// earlier layers shadow later ones (same rule as nextui's Tools menu)
	for (int i = 1; i < fn_tool_count; i++) {
		if (strcmp(fn_tools[i].name, tool->name) == 0)
			return;
	}

	snprintf(tool->path, sizeof(tool->path), "%s", full + strlen(SDCARD_PATH));
	fn_tool_count++;
}

// Collect the same merged set of tool paks nextui's Tools menu lists: the
// system paks first, then SD /Tools, then the /Tools/<platform> community-pak
// subfolder — a name in an earlier layer shadows the later ones (a shipped
// pak always wins).
static void fn_tools_scan(void) {
	fn_tools[0].path[0] = '\0';
	snprintf(fn_tools[0].name, sizeof(fn_tools[0].name), "%s", "Off");
	fn_tool_count = 1;

	char plat_path[MAX_PATH];
	snprintf(plat_path, sizeof(plat_path), "%s/" PLATFORM, TOOLS_PATH);
	char sys_path[MAX_PATH];
	snprintf(sys_path, sizeof(sys_path), "%s/Tools", PAKS_PATH);
	const char* dirs[] = {sys_path, TOOLS_PATH, plat_path};

	for (size_t d = 0; d < sizeof(dirs) / sizeof(dirs[0]); d++) {
		DIR* dh = opendir(dirs[d]);
		if (!dh)
			continue;
		struct dirent* dp;
		while ((dp = readdir(dh)) != NULL) {
			if (dp->d_name[0] == '.' || !suffixMatch(".pak", dp->d_name))
				continue;
			fn_tools_add(dirs[d], dp->d_name);
		}
		closedir(dh);
	}

	qsort(&fn_tools[1], fn_tool_count - 1, sizeof(FnTool), fn_tool_cmp);
	for (int i = 0; i < fn_tool_count; i++)
		fn_tool_labels[i] = fn_tools[i].name;
}

// Stored path not in the list anymore (tool uninstalled) reads as "Off".
static int fn_tool_index_of(const char* path) {
	if (path[0]) {
		for (int i = 1; i < fn_tool_count; i++) {
			if (strcmp(fn_tools[i].path, path) == 0)
				return i;
		}
	}
	return 0;
}

static int get_fn1_tool(void) {
	return fn_tool_index_of(CFG_getFn1Tool());
}
static void set_fn1_tool(int idx) {
	CFG_setFn1Tool(idx > 0 && idx < fn_tool_count ? fn_tools[idx].path : "");
}
static void reset_fn1_tool(void) {
	CFG_setFn1Tool("");
}

static int get_fn2_tool(void) {
	return fn_tool_index_of(CFG_getFn2Tool());
}
static void set_fn2_tool(int idx) {
	CFG_setFn2Tool(idx > 0 && idx < fn_tool_count ? fn_tools[idx].path : "");
}
static void reset_fn2_tool(void) {
	CFG_setFn2Tool("");
}

static void reset_fn_keys_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&fn_keys_page);
}

// ============================================
// Reset button callbacks (reference pages)
// ============================================

// Reset Layouts: every row of the root page and of each page under it. Defaults can show or hide rows (a tab's rows,
// a layout's options) above a page's selected row, so each page's highlight is kept on the same item (on the root,
// the "Reset to defaults" row) by re-mapping it to its new visible index. When the reset hides that row, the highlight
// goes to the nearest selectable row above it, never a group label (the page's first selectable row if none).
static SettingsPage* const layouts_all_pages[] = {
	&layouts_page, &layouts_home_page, &layouts_games_page, &layouts_tab_pages[MENU_CAT_CONSOLES],
	&layouts_tab_pages[MENU_CAT_COLLECTIONS], &layouts_tab_pages[MENU_CAT_TOOLS], &layouts_toprow_page,
	&layouts_hints_page, &layouts_switcher_page};
#define LAYOUTS_PAGE_COUNT ((int)(sizeof(layouts_all_pages) / sizeof(layouts_all_pages[0])))

static void reset_layouts_items(void) {
	SettingItem* sel[LAYOUTS_PAGE_COUNT];
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++)
		sel[p] = settings_page_visible_item(layouts_all_pages[p], layouts_all_pages[p]->selected);
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++)
		settings_page_reset_all(layouts_all_pages[p]); // style, tab and hint resets re-sync the rows they show
	sync_layouts_rows();
	for (int p = 0; p < LAYOUTS_PAGE_COUNT; p++) {
		SettingsPage* page = layouts_all_pages[p];
		if (sel[p]) {
			int vis = -1;
			for (int actual = (int)(sel[p] - page->items); actual >= 0 && vis < 0; actual--)
				if (page->items[actual].type != ITEM_SECTION)
					vis = settings_page_actual_to_visible(page, actual);
			page->selected = vis >= 0 ? vis : 0;
			settings_page_settle(page);
		}
		// rows came and went: the old window could now end past the last row (an empty slot under it). From the top,
		// the list's own scroll (UI_scrollKeepClear) brings the highlight into view, a row clear of the bottom fade,
		// never past the last row.
		page->scroll = 0;
	}
}
static void reset_appearance_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&appearance_page);
}
static void reset_layouts_page(void) {
	if (!confirm_reset_page())
		return;
	reset_layouts_items();
}
static void reset_display_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&display_page);
}
static void reset_system_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&system_page);
}
static void reset_fn_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&fn_switch_page);
}
static void reset_shortcuts_page(void) {
	if (!confirm_reset_page())
		return;
	for (int i = 0; i < SHORTCUT_COUNT; i++)
		shortcut_labels[i] = 0;
	shortcuts_save(); // one write, not one per row
	for (int i = 0; i < shortcuts_page.item_count; i++)
		settings_item_sync(&shortcuts_page.items[i]);
}
static void reset_notify_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&notify_page);
}

static SettingItem* refresh_emulist_item = NULL;
static void refresh_emulist(void) {
	unlink(EMULIST_CACHE_PATH);
	unlink(ROMINDEX_CACHE_PATH);
	if (refresh_emulist_item)
		refresh_emulist_item->desc = "Done! Emulator list will refresh on next launch.";
}

static SettingItem* restore_osd_item = NULL;

static void restore_stock_osd(void) {
	if (!run_confirm_dialog("Restore stock files?",
							"Returns the console's built-in OSD files and any NX boot patches to factory state."))
		return;

	const char* device = getenv("DEVICE");
	if (!device)
		return;
	char cmd[MAX_PATH];
	snprintf(cmd, sizeof(cmd),
			 "sh \"%s/paks/MinUI.pak/restore-stock-osd.sh\" %s", SYSTEM_PATH, device);
	int rc = system(cmd);
	if (restore_osd_item)
		restore_osd_item->desc = (rc == 0)
									 ? "Done! Stock files restored."
									 : "Restore failed.";
}

// ============================================
// Input Tester
// ============================================

static void launch_input_tester(void) {
	if (g_screen)
		input_tester_run(g_screen);
}

static void launch_clock_adjustment(void) {
	if (!g_screen)
		return;
	clock_adjustment_run(g_screen);
	// SELECT in the editor switches the 24-hour setting shown on Appearance
	for (int i = 0; i < appearance_page.item_count; i++)
		settings_item_sync(&appearance_page.items[i]);
}

static void launch_bootlogo(void) {
	if (g_screen)
		bootlogo_run(g_screen);
}

// ITEM_*_INIT macros are defined in settings_menu.h

// ============================================
// Build menu tree
// ============================================

static void init_page(SettingsPage* page, const char* title, SettingItem* items, int count, int is_list) {
	memset(page, 0, sizeof(SettingsPage));
	page->title = title;
	page->items = items;
	page->item_count = count;
	page->selected = 0;
	page->scroll = 0;
	page->is_list = is_list;
	page->on_show = NULL;
	page->on_hide = NULL;
	page->on_tick = NULL;
	page->dynamic_start = -1;
	page->max_items = count;
	page->needs_layout = 0;
}

static void build_menu_tree(const DeviceInfo* dev) {
	int idx;

	// ============================
	// Layouts pages (main page category)
	// ============================
	// One page per tab, then the pages for every page (Top row, Button hints, Game Switcher). A changes a row by
	// its control (a switch flips, others edit or pick: SR_padA). A page's rows show and hide with the settings
	// (sync_layouts_rows, run once the pages are built).
#define LAYOUTS_ROW(_items, _label, _desc, _labels, _count, _values, _get, _set, _reset) \
	_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(_label, _desc, _labels, _count, _values, _get, _set, _reset)
#define LAYOUTS_SHOW_ROW(_items, _label, _desc, _name) \
	LAYOUTS_ROW(_items, _label, _desc, hide_show_labels, 2, on_off_values, get_##_name, set_##_name, reset_##_name)
#define LAYOUTS_LABEL(_items, _label) (_items[idx++] = (SettingItem)ITEM_SECTION_INIT(_label))
	// the row just added keeps its description for the X help card only (none under it)
#define LAYOUTS_HELP_ONLY(_items) (_items[idx - 1].desc_in_help = 1)
	// the row just added: its short description, under it when the whole one doesn't fit
#define LAYOUTS_SHORT(_items, _text) (_items[idx - 1].desc_short = (_text))
	// the Carousel's Art type and Backdrop rows, the game lists' and Home's alike
#define CAR_ART_DESC                                                                                                    \
	"What each game shows in the Carousel. 2D box art, Wheel and Mix come from Artwork Manager > Settings; Square and " \
	"Landscape show the screenshot, Portrait the 2D box art."
#define CAR_ART_SHORT "What each game shows."
#define BACKDROP_DESC "The selected game's picture behind the Carousel."

	// Home: Visible, Layout; the layout's label (GRID with Art type, LIST with List art, CAROUSEL with Orientation, Art
	// type and Backdrop); SHELVES; PAGE TITLE; INFO
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_home_items, "Visible", "Show the Home tab. It still shows when no other tab does.",
					 show_home);
	LAYOUTS_ROW(
		layouts_home_items, "Layout",
		"List: Continue, your games and shelves in one list. Grid: Continue, this month's cards, your games and shelves. Carousel: your games and shelves in a row, tools below. Minimal: Continue, your games and shelves as big names.",
		home_style_labels, HOME_STYLE_COUNT, home_style_values, get_home_style, set_home_style, reset_home_style);
	LAYOUTS_HELP_ONLY(layouts_home_items);
	home_style_label = &layouts_home_items[idx];
	LAYOUTS_LABEL(layouts_home_items, "Grid"); // named after the layout (sync_layouts_rows)
	home_art_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Art type", "The games' pictures on Grid: Square, or Landscape, twice as wide.",
				home_art_labels, HOME_GRID_ART_COUNT, home_art_values, get_home_art, set_home_art, reset_home_art);
	home_list_art_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "List art",
				"The picture behind Home's List. Mix, 2D box art and Wheel come from Artwork Manager > Settings. None "
				"shows a plain list with no picture or background.",
				list_art_labels, GAME_LIST_ART_COUNT, list_art_values, get_home_list_art, set_home_list_art,
				reset_home_list_art);
	LAYOUTS_SHORT(layouts_home_items, "The picture behind Home's List.");
	home_orient_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Orientation",
				"Whether the row runs across, or stands on end at the left or the right.", orient3_labels,
				MENU_ORIENT3_COUNT, orient3_values, get_home_orient3, set_home_orient3, reset_home_orient3);
	LAYOUTS_SHORT(layouts_home_items, "Which way the row runs.");
	home_car_art_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Art type", CAR_ART_DESC, car_art_labels, CAROUSEL_ART_COUNT, car_art_values,
				get_home_car_art, set_home_car_art, reset_home_car_art);
	LAYOUTS_SHORT(layouts_home_items, CAR_ART_SHORT);
	home_backdrop_item = &layouts_home_items[idx];
	LAYOUTS_ROW(layouts_home_items, "Backdrop", BACKDROP_DESC, backdrop_labels, 2, backdrop_values, get_home_backdrop,
				set_home_backdrop, reset_home_backdrop);
	LAYOUTS_LABEL(layouts_home_items, "Shelves");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Most played", "The games you played longest, after the pinned games.",
					 shelf_most_played);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Not started", "Games you have never played, a new few each day.",
					 shelf_not_started);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Pick up again", "Games you played a lot but not in the last two weeks.",
					 shelf_pick_up);
	LAYOUTS_LABEL(layouts_home_items, "Page title");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Console",
					 "The selected game's console on Home, over its name on Carousel and before its reason on Grid.",
					 home_title_console);
	LAYOUTS_SHORT(layouts_home_items, "The selected game's console on Home.");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Name", "The selected item's name on Home.", home_title_name);
	LAYOUTS_LABEL(layouts_home_items, "Info");
	LAYOUTS_SHOW_ROW(layouts_home_items, "Details", "A game's genre, year and publisher on Home.", home_info_details);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Achievements", "A game's achievements on Home.", home_info_ach);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Play time", "A game's play time on Home.", home_info_time);
	LAYOUTS_SHOW_ROW(layouts_home_items, "Stats", "This month's play: the two cards on Grid and Carousel.",
					 home_stats);
	init_page(&layouts_home_page, "Layouts | Home", layouts_home_items, idx, 0);

	// Games: Visible, Layout; the layout's options under its name; PAGE TITLE; INFO. Hidden, only the tab goes: every
	// console's and collection's game list still follows the rows.
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_games_items, "Visible",
					 "Show the Games tab, every game in one list. Game lists keep the rows below.", show_games);
	LAYOUTS_SHORT(layouts_games_items, "Show the Games tab.");
	LAYOUTS_ROW(layouts_games_items, "Layout", "Also every console's and collection's game list.",
				game_list_style_labels, MENUSTYLE_GAMELIST_COUNT, game_list_style_values, get_game_list_style,
				set_game_list_style, reset_game_list_style);
	LAYOUTS_HELP_ONLY(layouts_games_items);
	layouts_games_items[idx - 1].segments = 1; // its four layouts side by side, as Home's
	games_style_label = &layouts_games_items[idx];
	LAYOUTS_LABEL(layouts_games_items, "Carousel"); // named after the layout (sync_layouts_rows)
	games_orient_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Orientation",
				"Whether the row runs across, or stands on end at the left or the right.", orient3_labels,
				MENU_ORIENT3_COUNT, orient3_values, get_game_list_orient3, set_game_list_orient3,
				reset_game_list_orient3);
	LAYOUTS_SHORT(layouts_games_items, "Which way the row runs.");
	games_car_art_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Art type", CAR_ART_DESC, car_art_labels, CAROUSEL_ART_COUNT, car_art_values,
				get_car_art, set_car_art, reset_car_art);
	LAYOUTS_SHORT(layouts_games_items, CAR_ART_SHORT);
	games_backdrop_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Backdrop", BACKDROP_DESC, backdrop_labels, 2, backdrop_values,
				get_game_list_backdrop, set_game_list_backdrop, reset_game_list_backdrop);
	games_list_art_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "List art",
				"The picture behind the List. Mix, 2D box art and Wheel come from Artwork Manager > Settings. None "
				"shows a plain list with no picture or background.",
				list_art_labels, GAME_LIST_ART_COUNT, list_art_values, get_list_art, set_list_art, reset_list_art);
	LAYOUTS_SHORT(layouts_games_items, "The picture behind the List.");
	games_grid_art_item = &layouts_games_items[idx];
	LAYOUTS_ROW(layouts_games_items, "Art type", "The games' pictures on Grid: Square, or Landscape, twice as wide.",
				home_art_labels, HOME_GRID_ART_COUNT, home_art_values, get_game_list_grid_art, set_game_list_grid_art,
				reset_game_list_grid_art);
	LAYOUTS_LABEL(layouts_games_items, "Page title");
	LAYOUTS_SHOW_ROW(layouts_games_items, "Console",
					 "The selected game's console on the Games tab, and a console's name over its game list.",
					 title_console);
	LAYOUTS_SHORT(layouts_games_items, "The game's console on Games and console lists.");
	LAYOUTS_SHOW_ROW(layouts_games_items, "Name", "The selected game's name on the Games tab and game lists.",
					 title_name);
	LAYOUTS_SHOW_ROW(layouts_games_items, "Count",
					 "The selection's place in its list, as in 3 / 15: the game lists and the Game Switcher.",
					 title_count);
	LAYOUTS_LABEL(layouts_games_items, "Info");
	LAYOUTS_SHOW_ROW(layouts_games_items, "Details", "A game's genre, year and publisher in the game lists.",
					 games_info_details);
	LAYOUTS_SHOW_ROW(layouts_games_items, "Achievements", "A game's achievements in the game lists.", games_info_ach);
	LAYOUTS_SHOW_ROW(layouts_games_items, "Play time", "A game's play time in the game lists.", games_info_time);
	init_page(&layouts_games_page, "Layouts | Games", layouts_games_items, idx, 0);

	// Consoles, Collections, Tools: Visible, Layout; the Consoles' CAROUSEL: Orientation, then its Background (no label)
	{
		static const struct {
			int cat;
			const char* title;
			const char* visible_desc;
			const char* layout_desc;
			int (*get_style)(void);
			void (*set_style)(int);
			void (*reset_style)(void);
		} tabs[] = {
			{MENU_CAT_CONSOLES, "Layouts | Consoles", "Show the Consoles tab.", "How the Consoles tab draws.",
			 get_menu_style_consoles, set_menu_style_consoles, reset_menu_style_consoles},
			{MENU_CAT_COLLECTIONS, "Layouts | Collections", "Show the Collections tab.",
			 "How the Collections tab draws.", get_menu_style_collections, set_menu_style_collections,
			 reset_menu_style_collections},
			{MENU_CAT_TOOLS, "Layouts | Tools", "Show the Tools tab.", "How the Tools tab draws.", get_menu_style_tools,
			 set_menu_style_tools, reset_menu_style_tools},
		};
		for (int t = 0; t < (int)(sizeof(tabs) / sizeof(tabs[0])); t++) {
			int c = tabs[t].cat;
			SettingItem* items = layouts_tab_items[c];
			idx = 0;
			if (c == MENU_CAT_CONSOLES)
				LAYOUTS_SHOW_ROW(items, "Visible", tabs[t].visible_desc, show_emulators);
			else if (c == MENU_CAT_COLLECTIONS)
				LAYOUTS_SHOW_ROW(items, "Visible", tabs[t].visible_desc, show_collections);
			else
				LAYOUTS_SHOW_ROW(items, "Visible", tabs[t].visible_desc, show_tools);
			LAYOUTS_ROW(items, "Layout", tabs[t].layout_desc, menu_style_labels, MENUSTYLE_MAIN_COUNT,
						menu_style_values, tabs[t].get_style, tabs[t].set_style, tabs[t].reset_style);
			LAYOUTS_HELP_ONLY(items);
			if (c == MENU_CAT_CONSOLES) {
				consoles_carousel_label = &items[idx];
				LAYOUTS_LABEL(items, "Carousel");
				consoles_orient_item = &items[idx];
				LAYOUTS_ROW(items, "Orientation", "Whether the Consoles carousel runs across or down.", orient_labels,
							MENU_ORIENT_COUNT, orient_values, get_menu_orient_consoles, set_menu_orient_consoles,
							reset_menu_orient_consoles);
				LAYOUTS_HELP_ONLY(items);
				consoles_bg_item = &items[idx];
				LAYOUTS_ROW(items, "Background",
							"What shows with the Consoles tab: each console's controller, your own background "
							"pictures (bg.png), or nothing.",
							console_art_labels, CONSOLE_ART_COUNT, console_art_values, get_console_art,
							set_console_art, reset_console_art);
				LAYOUTS_HELP_ONLY(items);
			}
			LAYOUTS_LABEL(items, "Page title");
			if (c == MENU_CAT_CONSOLES) {
				LAYOUTS_SHOW_ROW(items, "Name", "The selected console's name on the tab.", consoles_title_name);
				LAYOUTS_SHOW_ROW(items, "Count", "A console's game count on the tab.", consoles_title_count);
			} else if (c == MENU_CAT_COLLECTIONS) {
				LAYOUTS_SHOW_ROW(items, "Name", "The selected collection's name on the tab.", collections_title_name);
				LAYOUTS_SHOW_ROW(items, "Count", "A collection's game count on the tab.", collections_title_count);
			} else {
				LAYOUTS_SHOW_ROW(items, "Name", "The selected tool's name on the tab.", tools_title_name);
				LAYOUTS_SHOW_ROW(items, "Count", "The selection's place in the list, as in 3 / 15.", tools_title_count);
			}
			init_page(&layouts_tab_pages[c], tabs[t].title, items, idx, 0);
		}
	}

	// Top row: Tabs, Tab name
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_toprow_items, "Tabs",
					 "The tab names in the top row. Hidden, L1/R1 still switch tabs.", tabs_show);
	LAYOUTS_SHORT(layouts_toprow_items, "The tab names in the top row.");
	LAYOUTS_SHOW_ROW(layouts_toprow_items, "Tab name",
					 "The current tab's name while tabs are hidden or only one tab shows, and a collection's or "
					 "pushed list's name. Hidden leaves the top row with status icons alone.",
					 tab_name);
	LAYOUTS_SHORT(layouts_toprow_items, "The current tab's or list's name in the top row.");
	init_page(&layouts_toprow_page, "Layouts | Top row", layouts_toprow_items, idx, 0);

	// Button hints: Button hints, then its hints under it while it shows
	idx = 0;
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Button hints",
					 "The button hints at the bottom. Hidden, a List shows a game's info there.", button_hints);
	LAYOUTS_SHORT(layouts_hints_items, "The button hints at the bottom.");
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Recent hint", "The SELECT recent games hint on the main menu.",
					 show_recent_hint);
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Search hint", "The START search hint on the main menu.", show_search_hint);
	LAYOUTS_SHOW_ROW(layouts_hints_items, "Netplay hint", "The Y netplay hint in game lists and search.",
					 show_netplay_hint);
	for (int i = 1; i < idx; i++)
		layouts_hints_items[i].indent = 1;
	init_page(&layouts_hints_page, "Layouts | Button hints", layouts_hints_items, idx, 0);

	// Game Switcher: Layout, Games; INFO
	idx = 0;
	LAYOUTS_ROW(layouts_switcher_items, "Layout",
				"Full screen: one game's resume frame at a time. List: the recent games as a list, the selected "
				"one's resume frame behind it.",
				switcher_layout_labels, SWITCHER_LAYOUT_COUNT, switcher_layout_values, get_switcher_layout,
				set_switcher_layout, reset_switcher_layout);
	LAYOUTS_SHORT(layouts_switcher_items, "How the Game Switcher shows your games.");
	LAYOUTS_ROW(layouts_switcher_items, "Games", "Which recently played games appear in the Game Switcher.",
				switcher_games_labels, SWITCHER_GAMES_COUNT, switcher_games_values, get_switcher_resumable_only,
				set_switcher_resumable_only, reset_switcher_resumable_only);
	LAYOUTS_LABEL(layouts_switcher_items, "Info");
	LAYOUTS_SHOW_ROW(layouts_switcher_items, "Achievements", "A game's achievements in the Game Switcher.",
					 switcher_info_ach);
	LAYOUTS_SHOW_ROW(layouts_switcher_items, "Play time", "A game's play time in the Game Switcher.",
					 switcher_info_time);
	init_page(&layouts_switcher_page, "Layouts | Game Switcher", layouts_switcher_items, idx, 0);

	// The root: TABS, a row per tab with its layout (or Hidden); EVERY PAGE; Default view; Reset to defaults
	idx = 0;
#define LAYOUTS_PAGE_ROW(_label, _desc, _page, _summary)                                    \
	do {                                                                                    \
		layouts_items[idx] = (SettingItem)ITEM_SUBMENU_INIT(_label, _desc, _page);          \
		layouts_items[idx++].get_display = _summary; /* the page's summary, as its value */ \
	} while (0)
	LAYOUTS_LABEL(layouts_items, "Tabs");
	// the tabs: their names only
	LAYOUTS_PAGE_ROW("Home", "", &layouts_home_page, summary_home);
	LAYOUTS_PAGE_ROW("Games", "", &layouts_games_page, summary_games);
	LAYOUTS_PAGE_ROW("Consoles", "", &layouts_tab_pages[MENU_CAT_CONSOLES], summary_consoles);
	LAYOUTS_PAGE_ROW("Collections", "", &layouts_tab_pages[MENU_CAT_COLLECTIONS], summary_collections);
	LAYOUTS_PAGE_ROW("Tools", "", &layouts_tab_pages[MENU_CAT_TOOLS], summary_tools);
	LAYOUTS_LABEL(layouts_items, "Every page");
	LAYOUTS_PAGE_ROW("Top row", "The tab names and the current tab's name.", &layouts_toprow_page, summary_top_row);
	LAYOUTS_PAGE_ROW("Button hints", "The button hints at the bottom and which ones show.", &layouts_hints_page,
					 summary_button_hints);
	LAYOUTS_PAGE_ROW("Game Switcher", "How the Game Switcher draws and what it shows.", &layouts_switcher_page,
					 summary_switcher);
	LAYOUTS_ROW(layouts_items, "Default view", "The initial view to show on boot.", default_view_labels,
				DEFAULT_VIEW_COUNT, default_view_values, get_default_view, set_default_view, reset_default_view);
	layouts_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets every option in Layouts, on all its pages, to its default value.",
		reset_layouts_page);
	init_page(&layouts_page, "Settings | Layouts", layouts_items, idx, 0);
#undef LAYOUTS_PAGE_ROW
#undef LAYOUTS_LABEL
#undef LAYOUTS_HELP_ONLY
#undef LAYOUTS_SHORT
#undef CAR_ART_DESC
#undef CAR_ART_SHORT
#undef BACKDROP_DESC
#undef LAYOUTS_SHOW_ROW
#undef LAYOUTS_ROW
	sync_layouts_rows();

	// ============================
	// Appearance page
	// ============================
	idx = 0;
	// Font selection removed — the UI always uses the MiSans-based font.
	appearance_items[idx++] = (SettingItem)ITEM_COLOR_INIT(
		"Main color", "The color used to render main UI elements.",
		color_labels, COLOR_COUNT, (int*)color_values, get_color1, set_color1, reset_color1);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Main color opacity", "Lower values let the wallpaper show through main pills.",
		opacity_labels, OPACITY_COUNT, (int*)opacity_values, get_color1_opacity, set_color1_opacity, reset_color1_opacity);
	appearance_items[idx++] = (SettingItem)ITEM_COLOR_INIT(
		"Primary accent color", "The color used to highlight important things in the UI.",
		color_labels, COLOR_COUNT, (int*)color_values, get_color2, set_color2, reset_color2);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Primary accent opacity", "Lower values let the wallpaper show through the selection.",
		opacity_labels, OPACITY_COUNT, (int*)opacity_values, get_color2_opacity, set_color2_opacity, reset_color2_opacity);
	appearance_items[idx++] = (SettingItem)ITEM_COLOR_INIT(
		"Secondary accent color", "A secondary highlight color.",
		color_labels, COLOR_COUNT, (int*)color_values, get_color3, set_color3, reset_color3);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Secondary accent opacity", "Lower values let the wallpaper show through secondary elements.",
		opacity_labels, OPACITY_COUNT, (int*)opacity_values, get_color3_opacity, set_color3_opacity, reset_color3_opacity);
	appearance_items[idx++] = (SettingItem)ITEM_COLOR_INIT(
		"Hint info color", "Color for button hints and info",
		color_labels, COLOR_COUNT, (int*)color_values, get_color6, set_color6, reset_color6);
	appearance_items[idx++] = (SettingItem)ITEM_COLOR_INIT(
		"List text", "List text color",
		color_labels, COLOR_COUNT, (int*)color_values, get_color4, set_color4, reset_color4);
	appearance_items[idx++] = (SettingItem)ITEM_COLOR_INIT(
		"List text selected", "List selected text color",
		color_labels, COLOR_COUNT, (int*)color_values, get_color5, set_color5, reset_color5);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Show battery percentage", "Show battery level as percent in the status pill",
		on_off_labels, 2, on_off_values, get_show_battery_percent, set_show_battery_percent, reset_show_battery_percent);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Show clock", "Show clock in the status pill",
		on_off_labels, 2, on_off_values, get_show_clock, set_show_clock, reset_show_clock);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Show 24h time format", "Show clock in the 24hrs time format",
		on_off_labels, 2, on_off_values, get_clock24h, set_clock24h, reset_clock24h);
	appearance_items[idx] = (SettingItem)ITEM_CYCLE_INIT(
		"Grid selection ring",
		"A ring in the Main color around the selected item in every Grid layout. Home's and the game lists' Grids ring it whatever this says, unless Unselected art is Greyscale: in colour, nothing else marks the selection.",
		on_off_labels, 2, on_off_values, get_grid_ring, set_grid_ring, reset_grid_ring);
	appearance_items[idx].desc_short = "A ring in the Main color around the selected item.";
	idx++;
	appearance_items[idx] = (SettingItem)ITEM_CYCLE_INIT(
		"Unselected art",
		"How every Grid and Carousel draws the game pictures that are not selected. Row focus: the row you are on in colour, the others in grey. Full colour: every picture in colour. Greyscale: every picture but the selected one in grey. Tools, stats and text always stay in colour.",
		unselected_art_labels, UNSELECTED_ART_COUNT, unselected_art_values, get_unselected_art, set_unselected_art,
		reset_unselected_art);
	appearance_items[idx].desc_short = "How Grids and Carousels draw the pictures not selected.";
	idx++;
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Show menu animations", "Enable or disable menu animations",
		on_off_labels, 2, on_off_values, get_menu_animations, set_menu_animations, reset_menu_animations);
	appearance_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Show menu transitions", "Enable or disable animated transitions",
		on_off_labels, 2, on_off_values, get_menu_transitions, set_menu_transitions, reset_menu_transitions);
	appearance_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Bootlogo", "Change the device boot logo.",
		launch_bootlogo);
	appearance_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_appearance_page);
	init_page(&appearance_page, "Settings | Appearance", appearance_items, idx, 0);

	// ============================
	// Display page
	// ============================
	idx = 0;
	if (has_display_hw(dev)) {
		display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Brightness", "",
			brightness_labels, BRIGHTNESS_LABEL_COUNT, NULL, get_brightness, set_brightness, reset_brightness);

		if (has_color_temp(dev)) {
			display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
				"Color temperature", "",
				colortemp_labels, COLORTEMP_LABEL_COUNT, NULL, get_colortemp, set_colortemp, reset_colortemp);
		}
	}

	if (has_contrast_sat(dev)) {
		display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Contrast", "",
			contrast_labels, CONTRAST_LABEL_COUNT, contrast_values, get_contrast, set_contrast, reset_contrast);
		display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Saturation", "",
			saturation_labels, SATURATION_LABEL_COUNT, saturation_values, get_saturation, set_saturation, reset_saturation);
	}

	if (has_exposure(dev)) {
		display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Exposure", "",
			exposure_labels, EXPOSURE_LABEL_COUNT, exposure_values, get_exposure, set_exposure, reset_exposure);
	}

	display_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_display_page);
	init_page(&display_page, "Settings | Display", display_items, idx, 0);

	// ============================
	// System page
	// ============================
	idx = 0;
	// Power, Controls, Date and time, Games; then the maintenance rows
	bool power_rows = has_power_mgmt(dev) || has_active_cooling(dev);
	if (power_rows)
		system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Power");
	if (has_power_mgmt(dev)) {
		system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Screen timeout", "How long the screen stays on with nothing pressed.",
			screen_timeout_labels, SCREEN_TIMEOUT_COUNT, screen_timeout_values, get_screen_timeout, set_screen_timeout, reset_screen_timeout);
		system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Suspend timeout", "How long after the screen turns off the device sleeps.",
			sleep_timeout_labels, SLEEP_TIMEOUT_COUNT, sleep_timeout_values, get_suspend_timeout, set_suspend_timeout, reset_suspend_timeout);
	}
	if (has_power_mgmt(dev) && (dev->platform == PLAT_TG5040 || dev->platform == PLAT_TG5050)) {
		system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Safe poweroff", "Bypasses the stock shutdown procedure to avoid the \"limbo bug\".",
			on_off_labels, 2, on_off_values, get_power_off_protection, set_power_off_protection, reset_power_off_protection);
	}
	if (has_active_cooling(dev)) {
		system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Fan speed", "",
			fan_speed_labels, FAN_SPEED_COUNT, fan_speed_values, get_fan_speed, set_fan_speed, reset_fan_speed);
	}

	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Controls");
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Haptic feedback", "A short vibration on some menu actions.",
		on_off_labels, 2, on_off_values, get_haptics, set_haptics, reset_haptics);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Vibration strength", "How hard the motor rumbles in games and for haptic feedback.",
		rumble_strength_labels, 3, rumble_strength_values, get_rumble_strength, set_rumble_strength, reset_rumble_strength);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Button layout", "Xbox puts A at the bottom and B on the right. The quick menu (OSD) follows after a restart.",
		button_layout_labels, 2, button_layout_values, get_button_layout, set_button_layout, reset_button_layout);
	system_items[idx - 1].desc_short = "Where A and B sit on the pad.";
	hint_labels_item = &system_items[idx];
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Hint labels", "What the A/B/X/Y hints show when Xbox layout is on. Applies as soon as you leave Settings.",
		hint_labels_labels, 2, hint_labels_values, get_hint_labels, set_hint_labels, reset_hint_labels);
	system_items[idx - 1].desc_short = "What the button hints show with the Xbox layout.";
	sync_hint_labels_visibility();

	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Date and time");
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Set automatically", "Takes the time from the internet over Wi-Fi.",
		on_off_labels, 2, on_off_values, get_ntp, set_ntp, reset_ntp);
	system_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Set manually", "Opens the clock editor.",
		launch_clock_adjustment);
	if (tz_count > 0) {
		system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Time zone", "",
			tz_labels, tz_count, tz_values, get_timezone, set_timezone, reset_timezone);
	}

	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Games");
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"A resumes", "A resumes a game with a save state. Off: A starts it fresh.",
		on_off_labels, 2, on_off_values, get_a_resumes, set_a_resumes, reset_a_resumes);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Save format", "MinUI's own, or RetroArch's to share saves with it.",
		save_format_labels, SAVE_FORMAT_COUNT, save_format_values, get_save_format, set_save_format, reset_save_format);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Save state format", "MinUI's own, or RetroArch's to share save states with it.",
		state_format_labels, STATE_FORMAT_COUNT, state_format_values, get_state_format, set_state_format, reset_state_format);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Use extracted file name", "A zipped game's saves and cheats take the name of the file inside the zip.",
		on_off_labels, 2, on_off_values, get_use_extracted_filename, set_use_extracted_filename, reset_use_extracted_filename);

	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Maintenance");
	if (has_stock_osd_restore(dev)) {
		system_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
			"Restore stock files", "Restores the console's factory OSD files and reverts NX boot patches, if any. The NX OSD is unaffected.",
			restore_stock_osd);
		restore_osd_item = &system_items[idx - 1];
		restore_osd_item->desc_short = "Put the console's factory files back.";
	}
	system_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Rescan games", "Clears the saved list of consoles and games; the next launch rescans the SD card.",
		refresh_emulist);
	refresh_emulist_item = &system_items[idx - 1];
	system_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_system_page);
	init_page(&system_page, "Settings | System", system_items, idx, 0);

	// ============================
	// FN Switch page
	// ============================
	idx = 0;
	fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Volume", "",
		fn_volume_labels, FN_VOLUME_COUNT, fn_volume_values, get_fn_volume, set_fn_volume, reset_fn_volume);
	fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Turn off LEDs", "",
		on_off_labels, 2, on_off_values, get_fn_leds, set_fn_leds, reset_fn_leds);
	fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Brightness", "",
		fn_brightness_labels, FN_BRIGHTNESS_COUNT, fn_brightness_values, get_fn_brightness, set_fn_brightness, reset_fn_brightness);

	if (has_fn_switch(dev)) {
		if (has_color_temp(dev)) {
			fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
				"Color temperature", "",
				fn_colortemp_labels, FN_COLORTEMP_COUNT, fn_colortemp_values, get_fn_colortemp, set_fn_colortemp, reset_fn_colortemp);
		}
		if (has_contrast_sat(dev)) {
			fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
				"Contrast", "",
				fn_contrast_labels, FN_CONTRAST_COUNT, fn_contrast_values, get_fn_contrast, set_fn_contrast, reset_fn_contrast);
			fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
				"Saturation", "",
				fn_saturation_labels, FN_SATURATION_COUNT, fn_saturation_values, get_fn_saturation, set_fn_saturation, reset_fn_saturation);
		}
		if (has_exposure(dev)) {
			fn_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
				"Exposure", "",
				fn_exposure_labels, FN_EXPOSURE_COUNT, fn_exposure_values, get_fn_exposure, set_fn_exposure, reset_fn_exposure);
		}
	}

	fn_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_fn_page);
	init_page(&fn_switch_page, "Settings | FN Switch", fn_items, idx, 0);
	fn_switch_page.desc = "While the FN switch is on, the device uses these settings.";

	// ============================
	// F1/F2 keys page (Brick family only)
	// ============================
	idx = 0;
	fn_tools_scan();
	fnkey_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"F1 launches", "",
		fn_tool_labels, fn_tool_count, NULL, get_fn1_tool, set_fn1_tool, reset_fn1_tool);
	fnkey_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"F2 launches", "",
		fn_tool_labels, fn_tool_count, NULL, get_fn2_tool, set_fn2_tool, reset_fn2_tool);
	fnkey_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_fn_keys_page);
	init_page(&fn_keys_page, "Settings | F1 / F2 Keys", fnkey_items, idx, 0);
	fn_keys_page.desc = "The tool each key opens from the main menu.";

	// ============================
	// Emulator shortcuts page (global, read by minarch at every launch; a
	// console/game cfg can override single shortcuts, in-game Options > Shortcuts)
	// ============================
	idx = 0;
	shortcuts_load();
	for (int i = 0; i < SHORTCUT_COUNT; i++) {
		if (!shortcut_shown(i))
			continue;
		const ShortcutRow* row = &shortcut_rows[i];
		// what every row shares is the page's description; a row keeps only what is its own
		const char* desc = i == SHORTCUT_TOGGLE_DPAD_JOYSTICK
							   ? "D-pad moves the left stick until pressed again (games and ports)."
							   : NULL;
		shortcut_items[idx] = (SettingItem)ITEM_CYCLE_INIT(
			shortcut_names[i], desc,
			(const char**)button_labels, SHORTCUT_LABEL_COUNT, NULL, row->get, row->set, row->clear);
		shortcut_items[idx].on_press = row->capture;
		shortcut_items[idx].on_clear = row->clear;
		idx++;
	}
	shortcut_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Clears every shortcut.",
		reset_shortcuts_page);
	init_page(&shortcuts_page, "Settings | Emulator Shortcuts", shortcut_items, idx, 0);
	shortcuts_page.on_hide = shortcuts_page_hide;
	shortcuts_page.desc = "Every console's shortcuts (in-game Options can override them).\n"
						  "A: press the button (or MENU+button) to use. X: clear.";

	// ============================
	// Notifications page
	// ============================
	idx = 0;
	notify_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Save states", "",
		on_off_labels, 2, on_off_values, get_notify_save, set_notify_save, reset_notify_save);
	notify_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Load states", "",
		on_off_labels, 2, on_off_values, get_notify_load, set_notify_load, reset_notify_load);
	notify_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Screenshots", "",
		on_off_labels, 2, on_off_values, get_notify_screenshot, set_notify_screenshot, reset_notify_screenshot);
	notify_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Volume and display changes", "Volume, brightness and color temperature as you change them.",
		on_off_labels, 2, on_off_values, get_notify_adjustments, set_notify_adjustments, reset_notify_adjustments);
	notify_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Duration", "How long a notification stays on screen.",
		notify_duration_labels, NOTIFY_DURATION_COUNT, notify_duration_values, get_notify_duration, set_notify_duration, reset_notify_duration);
	notify_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_notify_page);
	init_page(&notify_page, "Settings | In-game Notifications", notify_items, idx, 0);
	notify_page.desc = "What shows a notification during a game.";

	// ============================
	// Simple Mode page
	// ============================
	idx = 0;
	simple_mode_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Simple Mode", "A simpler menu for children or casual players.",
		on_off_labels, 2, on_off_values, get_simple_mode, set_simple_mode, reset_simple_mode);
	simple_mode_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"How it works", "Explains Simple Mode and PIN recovery.",
		show_simple_mode_help);
	init_page(&simple_mode_page, "Settings | Simple Mode", simple_mode_items, idx, 0);

	// ============================
	// About page
	// ============================
	idx = 0;
	about_items[idx++] = (SettingItem)ITEM_STATIC_INIT(
		"NX Redux version", "", get_about_version);
	about_items[idx++] = (SettingItem)ITEM_STATIC_INIT(
		"Release date", "", get_about_release_date);
	about_items[idx++] = (SettingItem)ITEM_STATIC_INIT(
		"Platform", "", get_about_platform);
	about_items[idx++] = (SettingItem)ITEM_STATIC_INIT(
		"Firmware version",
		"", get_about_os_version);
	about_items[idx++] = (SettingItem)ITEM_STATIC_INIT(
		"Busybox version", "", get_about_busybox);
	about_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Updater", "",
		updater_check_for_updates);
	// Licenses: what NX Redux ships and under which licenses, then where the full texts are
	about_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Licenses");
	about_items[idx++] = (SettingItem)ITEM_PARAGRAPH_INIT(
		"NX Redux is free software under the GNU General Public License v3.0. It does not host or distribute "
		"games: you play the ones you own.");
	about_items[idx++] = (SettingItem)ITEM_PARAGRAPH_INIT(
		"Its text is set in MiSans by Xiaomi, embedded under Xiaomi's MiSans font terms, which let software embed "
		"the font and ask it to say so. The font files are not distributed on their own.");
	about_items[idx++] = (SettingItem)ITEM_PARAGRAPH_INIT(
		"Games run on libretro emulator cores, among them mGBA, gpSP, Gambatte, Snes9x, FCEUmm, Genesis Plus GX, "
		"PicoDrive, PCSX ReARMed, SwanStation, Mupen64Plus-Next, Flycast, PPSSPP and FB Neo. Each keeps its own "
		"license, most of them the GPL; FB Neo, Genesis Plus GX, PicoDrive and Snes9x do not allow commercial use. "
		"Nintendo DS games run on DraStic, closed-source freeware.");
	about_items[idx++] = (SettingItem)ITEM_PARAGRAPH_INIT(
		"The launcher builds on NextUI and MinUI, with rcheevos for RetroAchievements (MIT), libretro-common (MIT) "
		"and libchdr (BSD-3-Clause) among other open-source libraries. Ports run through PortMaster, whose runtime "
		"and ports keep their own licenses.");
	about_items[idx++] = (SettingItem)ITEM_STATIC_INIT(
		"Full list of licenses", "Every license text is on the SD card in .system/licenses, and online at "
								 "nxredux.com/reference/licenses.",
		NULL);
	about_items[idx - 1].desc_short = "On the SD card in .system/licenses.";
	init_page(&about_page, "Settings | About", about_items, idx, 0);
	about_page.on_show = updater_about_on_show;
	about_page.on_tick = updater_about_on_tick;

	// ============================
	// Main page (category list)
	// ============================
	idx = 0;
	if (has_display_hw(dev) || has_contrast_sat(dev) || has_exposure(dev)) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"Display", "Brightness, color temperature and picture", &display_page);
	}
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Appearance", "UI customization", &appearance_page);
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Layouts", "Menu styles, tabs, hints and boot view", &layouts_page);
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"In-game Notifications", "Save state notifications", &notify_page);

	if (has_leds(dev)) {
		led_page_ptr = led_page_create();
		if (led_page_ptr) {
			main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
				"LED Control", "Configure LED lighting effects", led_page_ptr);
		}
	}

	if (has_wifi(dev)) {
		wifi_page_ptr = wifi_page_create();
		if (wifi_page_ptr) {
			main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT("Network", "Wi-Fi networks and diagnostics", wifi_page_ptr);
		}
	}

	if (has_bluetooth(dev)) {
		bt_page_ptr = bt_page_create();
		if (bt_page_ptr) {
			main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT("Bluetooth", "Pair and connect Bluetooth devices", bt_page_ptr);
		}
	}

	audio_page_ptr = audio_page_create();
	if (audio_page_ptr) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"Audio", "Output device and sample-rate policy", audio_page_ptr);
	}

	if (has_fn_switch(dev)) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"FN switch", "FN switch settings", &fn_switch_page);
	}

	// Hidden in simple mode along with the shortcuts themselves (they launch
	// tools, which simple mode hides from the main menu).
	if (has_fn_keys(dev) && !get_simple_mode()) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"F1 / F2 keys", "Launch a tool with the F1/F2 keys", &fn_keys_page);
	}

	// Hidden in simple mode, like the in-game Options it replaces there: a
	// shortcut bound to A could reset or quit every game.
	if (!get_simple_mode()) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"Emulator Shortcuts", "In-game shortcuts for every console", &shortcuts_page);
	}

	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Simple Mode", "Simplified menu for children", &simple_mode_page);

	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"System", "Sleep, buttons, time, saves and power", &system_page);

	dev_page_ptr = developer_page_create(dev->platform);
	if (dev_page_ptr) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"Developer", "Developer & debugging tools", dev_page_ptr);
	}

	main_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Input Tester", "Test buttons, D-pad, and joystick inputs",
		launch_input_tester);

	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"About", "Version, firmware and updates", &about_page);

	init_page(&main_page, "Settings", main_items, idx, 1);

	// ============================
	// Sync all CYCLE items
	// ============================
	{
		SettingsPage* pages[] = {
			&appearance_page, &layouts_page, &layouts_home_page, &layouts_games_page,
			&layouts_tab_pages[MENU_CAT_CONSOLES], &layouts_tab_pages[MENU_CAT_COLLECTIONS],
			&layouts_tab_pages[MENU_CAT_TOOLS], &layouts_toprow_page, &layouts_hints_page, &layouts_switcher_page,
			&display_page, &system_page, &fn_switch_page, &fn_keys_page, &notify_page, &simple_mode_page, &shortcuts_page, NULL};
		for (int p = 0; pages[p]; p++) {
			for (int i = 0; i < pages[p]->item_count; i++) {
				settings_item_sync(&pages[p]->items[i]);
			}
		}
	}
}

// ============================================
// Main
// ============================================

int main(int argc, char* argv[]) {
	(void)argc;
	(void)argv;
	SDL_Surface* screen = GFX_init(MODE_MAIN);
	g_screen = screen;
	UI_showSplashScreen(screen, "Settings");

	DeviceInfo dev = device_detect();

	char version[128];
	PLAT_getOsVersionInfo(version, 128);
	LOG_info("This is stock OS version %s\n", version);

	InitSettings();
	PWR_init();
	VIB_init(); // strength preview + boot-logo error pulse need the motor thread
	PAD_init();
	TIME_init();

	setup_signal_handlers();

	/* Generate dynamic label arrays */
	init_dynamic_labels();

	/* Initialize about info */
	init_about_info();

	/* Build menu tree */
	build_menu_tree(&dev);

	/* Set screen pointer on WiFi/BT pages for overlay rendering */
	if (wifi_page_ptr)
		wifi_page_ptr->screen = screen;
	if (bt_page_ptr)
		bt_page_ptr->screen = screen;
	if (dev_page_ptr)
		dev_page_ptr->screen = screen;
	about_page.screen = screen;

	settings_menu_init();
	settings_menu_push(&main_page);

	bool quit = false;
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	while (!quit && !app_quit) {
		GFX_startFrame();
		PAD_poll();

		UI_handleQuitRequest(screen, &quit, &dirty, "Exit Settings?",
							 "Your settings are automatically saved");
		settings_menu_handle_input(&quit, &dirty);

		// TG5050: keyboard may have triggered display recovery
		{
			SDL_Surface* ns = DisplayHelper_getReinitScreen();
			if (ns) {
				screen = ns;
				dirty = true;
			}
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			GFX_clear(screen);
			settings_menu_render(screen, show_setting);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}

	/* Clear screen to black to avoid visual artifacts on exit */
	GFX_clear(screen);
	GFX_flip(screen);

	/* Cleanup */
	if (led_page_ptr)
		led_page_destroy(led_page_ptr);
	if (wifi_page_ptr)
		wifi_page_destroy(wifi_page_ptr);
	if (bt_page_ptr)
		bt_page_destroy(bt_page_ptr);
	if (audio_page_ptr)
		audio_page_destroy(audio_page_ptr);
	if (dev_page_ptr)
		developer_page_destroy(dev_page_ptr);
	free_dynamic_labels();

	shortcuts_flush(); // exited straight from the shortcuts page
	VIB_quit();
	QuitSettings();
	PWR_quit();
	PAD_quit();
	BT_quit();
	GFX_quit();

	return EXIT_SUCCESS;
}
