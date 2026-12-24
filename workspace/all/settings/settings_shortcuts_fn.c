// The FN Switch page, the F1 / F2 Keys page and the Emulator Shortcuts page.

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "settings_internal.h"
#include "api.h"
#include "config.h"
#include "defines.h"
#include "emu_shortcuts.h"
#include "msettings.h"
#include "settings_audio.h"
#include "ui_buttonhintbar.h"
#include "ui_list.h"
#include "ui_menubar.h"
#include "utils.h"

// ============================================
// FN Switch "when FN is on" arrays
// ============================================

/* Volume when FN is on: Unchanged, Muted, 5%, 10%, ... 100% (22 entries) */
#define FN_VOLUME_COUNT (VOLUME_LABEL_COUNT + 1)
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

/* "Unchanged", then every whole number from lo to hi: the arrays hold hi - lo + 2 entries */
static void build_fn_options(int* values, const char** labels, char (*label_buf)[12], int lo, int hi) {
	values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	labels[0] = "Unchanged";
	for (int v = lo; v <= hi; v++) {
		int idx = v - lo + 1;
		values[idx] = v;
		snprintf(label_buf[idx], sizeof(label_buf[idx]), "%d", v);
		labels[idx] = label_buf[idx];
	}
}

void init_fn_labels(void) {
	int i;

	fn_volume_values[0] = (int)SETTINGS_DEFAULT_FN_NO_CHANGE;
	fn_volume_labels[0] = "Unchanged";
	for (i = 0; i < VOLUME_LABEL_COUNT; i++) {
		fn_volume_values[i + 1] = i;
		fn_volume_labels[i + 1] = volume_labels[i];
	}

	build_fn_options(fn_brightness_values, fn_brightness_labels, fn_brightness_label_buf, 0, 10);
	build_fn_options(fn_colortemp_values, fn_colortemp_labels, fn_colortemp_label_buf, 0, 40);
	build_fn_options(fn_contrast_values, fn_contrast_labels, fn_contrast_label_buf, -4, 5);
	build_fn_options(fn_saturation_values, fn_saturation_labels, fn_saturation_label_buf, -5, 5);
	build_fn_options(fn_exposure_values, fn_exposure_labels, fn_exposure_label_buf, -4, 5);
}

// ============================================
// FN Switch callbacks
// ============================================

VALUE_CALLBACKS(fn_volume, GetFnVolume, SetFnVolume, 0)
BOOL_CALLBACKS(fn_leds, CFG_getFnLEDs, CFG_setFnLEDs, CFG_DEFAULT_FNLEDS, 0)
VALUE_CALLBACKS(fn_brightness, GetFnBrightness, SetFnBrightness, SETTINGS_DEFAULT_FN_NO_CHANGE)
VALUE_CALLBACKS(fn_colortemp, GetFnColortemp, SetFnColortemp, SETTINGS_DEFAULT_FN_NO_CHANGE)
VALUE_CALLBACKS(fn_contrast, GetFnContrast, SetFnContrast, SETTINGS_DEFAULT_FN_NO_CHANGE)
VALUE_CALLBACKS(fn_saturation, GetFnSaturation, SetFnSaturation, SETTINGS_DEFAULT_FN_NO_CHANGE)
VALUE_CALLBACKS(fn_exposure, GetFnExposure, SetFnExposure, SETTINGS_DEFAULT_FN_NO_CHANGE)

// ============================================
// Menu item arrays (static allocation)
// ============================================

#define MAX_FN_ITEMS 20
#define MAX_FNKEY_ITEMS 3
#define MAX_SHORTCUT_ITEMS (SHORTCUT_COUNT + 1)

static SettingItem fn_items[MAX_FN_ITEMS];
static SettingItem fnkey_items[MAX_FNKEY_ITEMS];
static SettingItem shortcut_items[MAX_SHORTCUT_ITEMS];

SettingsPage fn_switch_page = {0}; /* wraps fn_items into "FN Switch" titled page */
SettingsPage fn_keys_page = {0};
SettingsPage shortcuts_page = {0};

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
void shortcuts_flush(void) {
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
// Reset button callbacks
// ============================================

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

// ============================================
// Build the pages
// ============================================

void build_fn_switch_page(const DeviceInfo* dev) {
	int idx;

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

	fn_items[idx++] = (SettingItem)ITEM_BUTTON_INIT(
		"Reset to defaults", "Resets all options in this menu to their default values.",
		reset_fn_page);
	init_page(&fn_switch_page, "Settings | FN Switch", fn_items, idx, 0);
	fn_switch_page.desc = "While the FN switch is on, the device uses these settings.";
}

void build_fn_keys_page(void) {
	int idx;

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
}

void build_shortcuts_page(void) {
	int idx;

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
}
