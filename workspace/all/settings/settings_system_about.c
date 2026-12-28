// The System page, the In-game Notifications page and the About page.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "settings_internal.h"
#include "api.h"
#include "config.h"
#include "defines.h"
#include "msettings.h"
#include "proc_spawn.h"
#include "settings_clock.h"
#include "settings_updater.h"
#include "utils.h"
#include "vib_levels.h"

static int has_active_cooling(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5050;
}

// Only tg5040's poweroff_next reads the setting
static int has_safe_poweroff(const DeviceInfo* dev) {
	return dev->platform == PLAT_TG5040;
}

static int has_stock_osd_restore(void) {
	const char* device = getenv("DEVICE");
	if (!device)
		return 0;
	char path[MAX_PATH];
	snprintf(path, sizeof(path), "%s/osd-stock/%s.zip", SYSTEM_PATH, device);
	return access(path, F_OK) == 0;
}

static void extract_busybox_version(const char* output, char* version_out, int max_len) {
	const char* p = strstr(output, "BusyBox v");
	if (!p) {
		version_out[0] = '\0';
		return;
	}
	p += strlen("BusyBox v");
	int i = 0;
	while (p[i] && p[i] != ' ' && p[i] != '\n' && p[i] != '\r' && i < max_len - 1) {
		version_out[i] = p[i];
		i++;
	}
	version_out[i] = '\0';
}

// ============================================
// Static label/value arrays
// ============================================

static int screen_timeout_values[] = {0, 5, 10, 15, 30, 45, 60, 90, 120, 240, 360, 600};
static const char* screen_timeout_labels[] = {"Never", "5s", "10s", "15s", "30s", "45s", "60s", "90s", "2m", "4m", "6m", "10m"};
#define SCREEN_TIMEOUT_COUNT 12

static int sleep_timeout_values[] = {5, 10, 15, 30, 45, 60, 90, 120, 240, 360, 600};
static const char* sleep_timeout_labels[] = {"5s", "10s", "15s", "30s", "45s", "60s", "90s", "2m", "4m", "6m", "10m"};
#define SLEEP_TIMEOUT_COUNT 11

static int notify_duration_values[] = {1, 2, 3, 4, 5};
static const char* notify_duration_labels[] = {"1s", "2s", "3s", "4s", "5s"};
#define NOTIFY_DURATION_COUNT 5

static int save_format_values[] = {SAVE_FORMAT_SAV, SAVE_FORMAT_SRM, SAVE_FORMAT_SRM_UNCOMPRESSED, SAVE_FORMAT_GEN};
static const char* save_format_labels[] = {"MinUI", "Retroarch (compressed)", "Retroarch (uncompressed)", "Generic"};
#define SAVE_FORMAT_COUNT 4

static int state_format_values[] = {STATE_FORMAT_SAV, STATE_FORMAT_SRM_EXTRADOT, STATE_FORMAT_SRM_UNCOMPRESSED_EXTRADOT, STATE_FORMAT_SRM, STATE_FORMAT_SRM_UNCOMPRESSED};
static const char* state_format_labels[] = {"MinUI", "Retroarch-ish (compressed)", "Retroarch-ish (uncompressed)", "Retroarch (compressed)", "Retroarch (uncompressed)"};
#define STATE_FORMAT_COUNT 5

static int fan_speed_values[] = {-3, -2, -1, 0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100};
static const char* fan_speed_labels[] = {"Performance", "Normal", "Quiet", "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
#define FAN_SPEED_COUNT 14

// "Vibration strength": values are libmsettings rumble_strength levels
// (vib_levels.h); 0 = Normal is the default and sits in the middle of the UI.
static const char* rumble_strength_labels[] = {"Light", "Normal", "Strong"};
static int rumble_strength_values[] = {VIB_LEVEL_LIGHT, VIB_LEVEL_NORMAL, VIB_LEVEL_STRONG};

static const char* button_layout_labels[] = {"Nintendo", "Xbox"};
static int button_layout_values[] = {BUTTON_LAYOUT_NINTENDO, BUTTON_LAYOUT_XBOX};
static const char* hint_labels_labels[] = {"Layout letters", "Printed caps"};
// The "Hint labels" row only matters under the Xbox layout; hidden otherwise.
static SettingItem* hint_labels_item = NULL;

// ============================================
// Timezone arrays (dynamic)
// ============================================

static char timezones[MAX_TIMEZONES][MAX_TZ_LENGTH];
static int tz_count = 0;
static const char** tz_labels = NULL;

void init_timezone_labels(void) {
	int i;

	TIME_getTimezones(timezones, &tz_count);
	if (tz_count > 0) {
		tz_labels = (const char**)calloc(tz_count, sizeof(const char*));
		for (i = 0; i < tz_count; i++)
			tz_labels[i] = timezones[i];
	}
}

void free_dynamic_labels(void) {
	free(tz_labels);
	tz_labels = NULL;
}

// ============================================
// System callbacks
// ============================================

BOOL_CALLBACKS(a_resumes, CFG_getAResumes, CFG_setAResumes, CFG_DEFAULT_ARESUMES, 0)
VALUE_CALLBACKS(screen_timeout, CFG_getScreenTimeoutSecs, CFG_setScreenTimeoutSecs, CFG_DEFAULT_SCREENTIMEOUTSECS)
VALUE_CALLBACKS(suspend_timeout, CFG_getSuspendTimeoutSecs, CFG_setSuspendTimeoutSecs, CFG_DEFAULT_SUSPENDTIMEOUTSECS)
BOOL_CALLBACKS(haptics, CFG_getHaptics, CFG_setHaptics, CFG_DEFAULT_HAPTICS, 0)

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

BOOL_CALLBACKS(ntp, TIME_getNetworkTimeSync, TIME_setNetworkTimeSync, CFG_DEFAULT_NTP, 0)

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

VALUE_CALLBACKS(save_format, CFG_getSaveFormat, CFG_setSaveFormat, CFG_DEFAULT_SAVEFORMAT)
VALUE_CALLBACKS(state_format, CFG_getStateFormat, CFG_setStateFormat, CFG_DEFAULT_STATEFORMAT)
BOOL_CALLBACKS(use_extracted_filename, CFG_getUseExtractedFileName, CFG_setUseExtractedFileName,
			   CFG_DEFAULT_EXTRACTEDFILENAME, 0)
BOOL_CALLBACKS(power_off_protection, CFG_getPowerOffProtection, CFG_setPowerOffProtection,
			   CFG_DEFAULT_POWEROFFPROTECTION, 0)
VALUE_CALLBACKS(fan_speed, GetFanSpeed, SetFanSpeed, SETTINGS_DEFAULT_FAN_SPEED)

// ============================================
// Notification callbacks
// ============================================

BOOL_CALLBACKS(notify_save, CFG_getNotifyManualSave, CFG_setNotifyManualSave, CFG_DEFAULT_NOTIFY_MANUAL_SAVE, 0)
BOOL_CALLBACKS(notify_load, CFG_getNotifyLoad, CFG_setNotifyLoad, CFG_DEFAULT_NOTIFY_LOAD, 0)
BOOL_CALLBACKS(notify_screenshot, CFG_getNotifyScreenshot, CFG_setNotifyScreenshot, CFG_DEFAULT_NOTIFY_SCREENSHOT, 0)
BOOL_CALLBACKS(notify_adjustments, CFG_getNotifyAdjustments, CFG_setNotifyAdjustments,
			   CFG_DEFAULT_NOTIFY_ADJUSTMENTS, 0)
VALUE_CALLBACKS(notify_duration, CFG_getNotifyDuration, CFG_setNotifyDuration, CFG_DEFAULT_NOTIFY_DURATION)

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
	if (!about_busybox_version[0]) { // read here, not at start: it runs a command
		char output[512];
		if (run_cmd_capture("cat --help 2>&1", output, sizeof(output)) >= 0)
			extract_busybox_version(output, about_busybox_version, sizeof(about_busybox_version));
		if (!about_busybox_version[0])
			snprintf(about_busybox_version, sizeof(about_busybox_version), "BusyBox version not found.");
	}
	return about_busybox_version;
}
void init_about_info(void) {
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

	char* model = PLAT_getModel();
	if (model) {
		strncpy(about_platform, model, sizeof(about_platform) - 1);
		about_platform[sizeof(about_platform) - 1] = '\0';
	}

	PLAT_getOsVersionInfo(about_os_version, sizeof(about_os_version));
	LOG_info("This is stock OS version %s\n", about_os_version);
}

// ============================================
// Menu item arrays (static allocation)
// ============================================

#define MAX_SYSTEM_ITEMS 28
#define MAX_NOTIFY_ITEMS 8
#define MAX_ABOUT_ITEMS 16

static SettingItem system_items[MAX_SYSTEM_ITEMS];
static SettingItem notify_items[MAX_NOTIFY_ITEMS];
static SettingItem about_items[MAX_ABOUT_ITEMS];

SettingsPage system_page = {0};
SettingsPage notify_page = {0};
SettingsPage about_page = {0};

// ============================================
// Button callbacks
// ============================================

static void reset_system_page(void) {
	if (!confirm_reset_page())
		return;
	settings_page_reset_all(&system_page);
}
static void reset_notify_page(void) {
	if (!confirm_reset_page())
		return;
	CFG_beginBatch();
	settings_page_reset_all(&notify_page);
	CFG_endBatch();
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
	char script[MAX_PATH];
	snprintf(script, sizeof(script), "%s/paks/MinUI.pak/restore-stock-osd.sh", SYSTEM_PATH);
	char* argv[] = {"/bin/sh", script, (char*)device, NULL};
	int rc = spawn_vp_status(argv, -1, -1, false);
	if (restore_osd_item)
		restore_osd_item->desc = (rc == 0)
									 ? "Done! Stock files restored."
									 : "Restore failed.";
}

static void launch_clock_adjustment(void) {
	if (!g_screen)
		return;
	clock_adjustment_run(g_screen);
	// SELECT in the editor switches the 24-hour setting shown on Appearance
	for (int i = 0; i < appearance_page.item_count; i++)
		settings_item_sync(&appearance_page.items[i]);
}

// ============================================
// Build the pages
// ============================================

void build_system_page(const DeviceInfo* dev) {
	int idx;

	// ============================
	// System page
	// ============================
	idx = 0;
	// Power, Controls, Date and time, Games; then the maintenance rows
	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Power");
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Screen timeout", "How long the screen stays on with nothing pressed.",
		screen_timeout_labels, SCREEN_TIMEOUT_COUNT, screen_timeout_values, get_screen_timeout, set_screen_timeout, reset_screen_timeout);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Suspend timeout", "How long after the screen turns off the device sleeps.",
		sleep_timeout_labels, SLEEP_TIMEOUT_COUNT, sleep_timeout_values, get_suspend_timeout, set_suspend_timeout, reset_suspend_timeout);
	if (has_safe_poweroff(dev)) {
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
		hint_labels_labels, 2, NULL, get_hint_labels, set_hint_labels, reset_hint_labels);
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
			tz_labels, tz_count, NULL, get_timezone, set_timezone, reset_timezone);
	}

	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Games");
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"A resumes", "A resumes a game with a save state. Off: A starts it fresh.",
		on_off_labels, 2, on_off_values, get_a_resumes, set_a_resumes, reset_a_resumes);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Save format", "MinUI's own or RetroArch's. Earlier saves keep their old name.",
		save_format_labels, SAVE_FORMAT_COUNT, save_format_values, get_save_format, set_save_format, reset_save_format);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Save state format", "MinUI's own, or RetroArch's to share save states with it.",
		state_format_labels, STATE_FORMAT_COUNT, state_format_values, get_state_format, set_state_format, reset_state_format);
	system_items[idx++] = (SettingItem)ITEM_CYCLE_INIT(
		"Use extracted file name", "A zipped game's saves and cheats take the name of the file inside the zip. Earlier saves keep their old name.",
		on_off_labels, 2, on_off_values, get_use_extracted_filename, set_use_extracted_filename, reset_use_extracted_filename);

	system_items[idx++] = (SettingItem)ITEM_SECTION_INIT("Maintenance");
	if (has_stock_osd_restore()) {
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
}

void build_notify_page(void) {
	int idx;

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
}

void build_about_page(void) {
	int idx;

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
	// MiSans' license requires the software itself to say it uses MiSans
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
}
