// The Settings application: the main page, Simple Mode and the main loop. The other pages have their own files.

#include "msettings.h"
#include "defines.h"
#include "api.h"
#include "utils.h"
#include "ui_settings_menu.h"
#include "settings_internal.h"
#include "settings_wifi.h"
#include "settings_bt.h"
#include "settings_audio.h"
#include "settings_led.h"
#include "settings_developer.h"
#include "settings_input.h"
#include "ui_menubar.h"
#include "ui_confirmdialog.h"
#include "ui_modal.h"
#include "ui_quitrequest.h"
#include "ui_splash.h"
#include "ui_pindialog.h"
#include "ui_buttonhintbar.h"
#include "ui_list.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// ============================================
// Device detection
// ============================================

static DeviceInfo device_detect(void) {
	DeviceInfo dev = {PLAT_UNKNOWN, false};

	const char* device = getenv("DEVICE");
	if (!device)
		return dev;

	if (exactMatch("brick", device) || exactMatch("brickpro", device)) {
		dev.platform = PLAT_TG5040;
		dev.has_fn_keys = true;
	} else if (exactMatch("smartpro", device)) {
		dev.platform = PLAT_TG5040;
	} else if (exactMatch("smartpros", device)) {
		dev.platform = PLAT_TG5050;
	}
	return dev;
}

int has_color_temp(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5040;
}

int has_contrast_sat(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5040;
}

int has_exposure(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5040;
}

// ============================================
// Shared label/value arrays
// ============================================

const char* on_off_labels[] = {"Off", "On"};
int on_off_values[] = {0, 1};

// ============================================
// Generate dynamic labels at init
// ============================================

static void init_dynamic_labels(void) {
	init_display_labels();
	init_fn_labels();
	init_timezone_labels();
}

// ============================================
// Menu item arrays (static allocation)
// ============================================

#define MAX_SIMPLE_MODE_ITEMS 2
#define MAX_MAIN_ITEMS 18

static SettingItem simple_mode_items[MAX_SIMPLE_MODE_ITEMS];
static SettingItem main_items[MAX_MAIN_ITEMS];

static SettingsPage simple_mode_page;
static SettingsPage main_page;

/* Pages with their own file (created upfront in build_menu_tree) */
static SettingsPage* wifi_page_ptr = NULL;
static SettingsPage* bt_page_ptr = NULL;
static SettingsPage* audio_page_ptr = NULL;
static SettingsPage* led_page_ptr = NULL;
static SettingsPage* dev_page_ptr = NULL;

SDL_Surface* g_screen = NULL;

// Blocking PIN dialog on g_screen. Returns true and fills pin_out (5 bytes)
// on confirm, false on cancel.
static bool run_pin_dialog(const char* title, const char* error, char* pin_out) {
	if (!g_screen)
		return false;
	return UI_pinModal(g_screen, title, error, pin_out, &app_quit, false, true);
}

// Blocking confirmation modal on g_screen. A confirms, B cancels.
bool run_confirm_dialog(const char* title, const char* subtitle) {
	if (!g_screen)
		return false;
	return UI_confirmModal(g_screen, title, subtitle, &app_quit, false, true);
}

// Every page's "Reset to defaults" asks first: one press would otherwise wipe the whole menu's choices.
bool confirm_reset_page(void) {
	return run_confirm_dialog("Reset to defaults?", "Every option in this menu goes back to its default value.");
}

static void simple_mode_help_render(SDL_Surface* screen, void* ctx) {
	(void)ctx;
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

	GFX_clear(screen);
	UI_renderMenuBar(screen, "Settings | Simple Mode");
	GFX_blitMessage(font.small, help_text, screen,
					&(SDL_Rect){UI_listTextX(), 0, screen->w - 2 * UI_listTextX(), screen->h});
	UI_renderButtonHintBar(screen, (char*[]){"B", "CLOSE", NULL});
}

static int simple_mode_help_handle(void* ctx) {
	(void)ctx;
	if (PAD_justPressed(BTN_B))
		return 0;
	return UI_statusBarChanged() ? UI_MODAL_DIRTY : UI_MODAL_CONTINUE;
}

// Blocking full-screen help for Simple Mode. B closes.
static void show_simple_mode_help(void) {
	if (!g_screen)
		return;
	UI_ModalOpts opts = {
		.screen = g_screen,
		.render = simple_mode_help_render,
		.handle = simple_mode_help_handle,
		.quit_flag = &app_quit,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);
}

// ============================================
// Simple Mode callbacks
// ============================================

static int get_simple_mode(void) {
	return exists((char*)SIMPLE_MODE_PATH) ? 1 : 0;
}

// The main page rows Simple Mode hides, NULL when the device has none; and its own row
static SettingItem* fn_keys_row;
static SettingItem* shortcuts_row;
static SettingItem* simple_mode_row;

static void update_simple_mode_rows(void) {
	int visible = !get_simple_mode();
	if (fn_keys_row)
		fn_keys_row->visible = visible;
	shortcuts_row->visible = visible;
	// the hidden rows sit above it: keep the cursor on the row the page was opened from
	main_page.selected = settings_page_actual_to_visible(&main_page, (int)(simple_mode_row - main_items));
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
		writeFileAtomic(SIMPLE_MODE_PATH, pin, strlen(pin)); // an empty file would open Settings without a PIN
	} else {
		unlink(SIMPLE_MODE_PATH);
	}
	update_simple_mode_rows();
}
static void reset_simple_mode(void) {
	unlink(SIMPLE_MODE_PATH);
	update_simple_mode_rows();
}

// ============================================
// Input Tester
// ============================================

static void launch_input_tester(void) {
	if (g_screen)
		input_tester_run(g_screen);
}

// ============================================
// Build menu tree
// ============================================

void init_page(SettingsPage* page, const char* title, SettingItem* items, int count, int is_list) {
	memset(page, 0, sizeof(SettingsPage));
	page->title = title;
	page->items = items;
	page->item_count = count;
	page->is_list = is_list;
	page->dynamic_start = -1;
	page->max_items = count;
}

void sync_page_items(SettingsPage* page) {
	for (int i = 0; i < page->item_count; i++)
		settings_item_sync(&page->items[i]);
}

static void build_menu_tree(const DeviceInfo* dev) {
	int idx;

	build_layouts_pages();
	build_appearance_page();
	build_display_page(dev);
	build_system_page(dev);
	build_fn_switch_page(dev);
	build_fn_keys_page();
	build_shortcuts_page();
	build_notify_page();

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

	build_about_page();

	// ============================
	// Main page (category list)
	// ============================
	idx = 0;
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Display", "Brightness, color temperature and picture", &display_page);
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Appearance", "UI customization", &appearance_page);
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Layouts", "Menu styles, tabs, hints and boot view", &layouts_page);
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"In-game Notifications", "Save state notifications", &notify_page);

	led_page_ptr = led_page_create();
	if (led_page_ptr) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"LED Control", "Configure LED lighting effects", led_page_ptr);
	}

	wifi_page_ptr = wifi_page_create();
	if (wifi_page_ptr) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT("Network", "Wi-Fi networks and diagnostics", wifi_page_ptr);
	}

	bt_page_ptr = bt_page_create();
	if (bt_page_ptr) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT("Bluetooth", "Pair and connect Bluetooth devices", bt_page_ptr);
	}

	audio_page_ptr = audio_page_create();
	if (audio_page_ptr) {
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"Audio", "Output device and sample-rate policy", audio_page_ptr);
	}

	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"FN switch", "FN switch settings", &fn_switch_page);

	// Hidden in simple mode along with the shortcuts themselves (they launch
	// tools, which simple mode hides from the main menu).
	if (dev->has_fn_keys) {
		fn_keys_row = &main_items[idx];
		main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
			"F1 / F2 keys", "Launch a tool with the F1/F2 keys", &fn_keys_page);
		fn_keys_row->visible = !get_simple_mode();
	}

	// Hidden in simple mode, like the in-game Options it replaces there: a
	// shortcut bound to A could reset or quit every game.
	shortcuts_row = &main_items[idx];
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Emulator Shortcuts", "In-game shortcuts for every console", &shortcuts_page);
	shortcuts_row->visible = !get_simple_mode();

	simple_mode_row = &main_items[idx];
	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"Simple Mode", "Simplified menu for children", &simple_mode_page);

	main_items[idx++] = (SettingItem)ITEM_SUBMENU_INIT(
		"System", "Sleep, buttons, time, saves and power", &system_page);

	dev_page_ptr = developer_page_create(dev->platform == PLAT_TG5050);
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

	SettingsPage* const other_pages[] = {&appearance_page, &display_page, &system_page, &fn_switch_page, &fn_keys_page,
										 &notify_page, &simple_mode_page, &shortcuts_page};
	for (size_t p = 0; p < sizeof(other_pages) / sizeof(other_pages[0]); p++)
		sync_page_items(other_pages[p]);
	sync_layouts_pages();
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

	InitSettings();
	PWR_init();
	VIB_init(); // strength preview + boot-logo error pulse need the motor thread
	PAD_init();
	TIME_init();

	setup_signal_handlers();

	init_dynamic_labels();

	init_about_info();

	build_menu_tree(&dev);

	/* the pages that draw overlays */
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

		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			settings_menu_render(screen);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}

	while (settings_menu_current())
		settings_menu_pop();

	/* Clear screen to black to avoid visual artifacts on exit */
	GFX_clear(screen);
	GFX_flip(screen);

	if (wifi_page_ptr)
		wifi_page_destroy(wifi_page_ptr);
	if (bt_page_ptr)
		bt_page_destroy(bt_page_ptr);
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
