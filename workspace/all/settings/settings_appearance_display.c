// The Appearance page (colours, status bar, art, animations, boot logo) and the Display page (brightness and picture).

#include <stdint.h>
#include <stdio.h>

#include "settings_internal.h"
#include "config.h"
#include "defines.h"
#include "msettings.h"
#include "rgba.h"
#include "settings_bootlogo.h"
#include "settings_led.h" // color_values, color_labels

// ============================================
// Color values and labels (110 entries)
// ============================================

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

/* Appearance's Unselected art */
static const char* unselected_art_labels[] = {"Row focus", "Full colour", "Greyscale"};
static int unselected_art_values[] = {UNSELECTED_ART_ROW_FOCUS, UNSELECTED_ART_FULL_COLOUR, UNSELECTED_ART_GREYSCALE};

void init_display_labels(void) {
	int i;

	for (i = 0; i < COLORTEMP_LABEL_COUNT; i++) {
		snprintf(colortemp_label_buf[i], sizeof(colortemp_label_buf[i]), "%d", i);
		colortemp_labels[i] = colortemp_label_buf[i];
	}
}

// ============================================
// Appearance callbacks
// ============================================

// The colour presets are 0xRRGGBB: a colour's setter keeps the opacity stored with it, which has its own rows.

#define COLOR_CALLBACKS(_id)                                                                       \
	static int get_color##_id(void) {                                                              \
		return (int)RGBA_toRGB(CFG_getColor(_id));                                                 \
	}                                                                                              \
	static void set_color##_id(int val) {                                                          \
		CFG_setColor(_id, RGBA_withAlpha(RGBA_fromRGB((uint32_t)val), RGBA_a(CFG_getColor(_id)))); \
	}                                                                                              \
	static void reset_color##_id(void) {                                                           \
		CFG_setColor(_id, CFG_DEFAULT_COLOR##_id);                                                 \
	}
/* Color 1 - Main Color */
COLOR_CALLBACKS(1)

/* Color 2 - Primary Accent */
COLOR_CALLBACKS(2)

/* Color 3 - Secondary Accent */
COLOR_CALLBACKS(3)

/* Color 6 - Hint Info */
COLOR_CALLBACKS(6)

/* Color 4 - List Text */
COLOR_CALLBACKS(4)

/* Color 5 - List Text Selected */
COLOR_CALLBACKS(5)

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

#define COLOR_OPACITY_CALLBACKS(_id)               \
	static int get_color##_id##_opacity(void) {    \
		return color_opacity_get(_id);             \
	}                                              \
	static void set_color##_id##_opacity(int v) {  \
		color_opacity_set(_id, v);                 \
	}                                              \
	static void reset_color##_id##_opacity(void) { \
		color_opacity_set(_id, 100);               \
	}
COLOR_OPACITY_CALLBACKS(1)
COLOR_OPACITY_CALLBACKS(2)
COLOR_OPACITY_CALLBACKS(3)
BOOL_CALLBACKS(show_battery_percent, CFG_getShowBatteryPercent, CFG_setShowBatteryPercent,
			   CFG_DEFAULT_SHOWBATTERYPERCENT, 0)
BOOL_CALLBACKS(menu_animations, CFG_getMenuAnimations, CFG_setMenuAnimations, CFG_DEFAULT_SHOWMENUANIMATIONS, 0)
BOOL_CALLBACKS(menu_transitions, CFG_getMenuTransitions, CFG_setMenuTransitions, CFG_DEFAULT_SHOWMENUTRANSITIONS, 0)
BOOL_CALLBACKS(grid_ring, CFG_getGridRing, CFG_setGridRing, CFG_DEFAULT_GRIDRING, 0)
BOOL_CALLBACKS(clock24h, CFG_getClock24H, CFG_setClock24H, CFG_DEFAULT_CLOCK24H, 0)
BOOL_CALLBACKS(show_clock, CFG_getShowClock, CFG_setShowClock, CFG_DEFAULT_SHOWCLOCK, 0)

/* Appearance's Unselected art */
VALUE_CALLBACKS(unselected_art, CFG_getUnselectedArt, CFG_setUnselectedArt, CFG_DEFAULT_UNSELECTEDART)

// ============================================
// Display callbacks
// ============================================

VALUE_CALLBACKS(brightness, GetBrightness, SetBrightness, SETTINGS_DEFAULT_BRIGHTNESS)
VALUE_CALLBACKS(colortemp, GetColortemp, SetColortemp, SETTINGS_DEFAULT_COLORTEMP)
VALUE_CALLBACKS(contrast, GetContrast, SetContrast, SETTINGS_DEFAULT_CONTRAST)
VALUE_CALLBACKS(saturation, GetSaturation, SetSaturation, SETTINGS_DEFAULT_SATURATION)
VALUE_CALLBACKS(exposure, GetExposure, SetExposure, SETTINGS_DEFAULT_EXPOSURE)

// ============================================
// Menu item arrays (static allocation)
// ============================================

#define MAX_APPEARANCE_ITEMS 28
#define MAX_DISPLAY_ITEMS 8

static SettingItem appearance_items[MAX_APPEARANCE_ITEMS];
static SettingItem display_items[MAX_DISPLAY_ITEMS];

SettingsPage appearance_page = {0};
SettingsPage display_page = {0};

// ============================================
// Button callbacks
// ============================================

static void launch_bootlogo(void) {
	if (g_screen)
		bootlogo_run(g_screen);
}
static void reset_appearance_page(void) {
	if (!confirm_reset_page())
		return;
	CFG_beginBatch();
	settings_page_reset_all(&appearance_page);
	CFG_endBatch();
}
static void reset_display_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&display_page);
}

// ============================================
// Build the pages
// ============================================

void build_appearance_page(void) {
	int idx;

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
}

void build_display_page(const DeviceInfo* dev) {
	int idx;

	// ============================
	// Display page
	// ============================
	idx = 0;
	display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Brightness", "",
		brightness_labels, BRIGHTNESS_LABEL_COUNT, NULL, get_brightness, set_brightness, reset_brightness);

	if (has_color_temp(dev)) {
		display_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
			"Color temperature", "",
			colortemp_labels, COLORTEMP_LABEL_COUNT, NULL, get_colortemp, set_colortemp, reset_colortemp);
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
}
