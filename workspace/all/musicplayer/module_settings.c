#include "defines.h"
#include "api.h"
#include "module_common.h"
#include "module_settings.h"
#include "settings.h"
#include "music_client.h"
#include "music_balance.h"
#include "ui_confirmdialog.h"
#include "album_art.h"
#include "lyrics.h"
#include "settings_menu.h" // the Settings app's rows and page engine (../settings)
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

// Internal app state constant for controls help (the pattern ui_main.c uses)
#define SETTINGS_INTERNAL_MENU 40

#define MP_BALANCE_STEPS 11 // MusicBalance 0..10, 5 the middle

static SDL_Surface* mp_screen;
static SettingsPage mp_page;
static SettingItem mp_items[16];
static SettingItem* mp_balance_item;
static char mp_balance_error[128];
static char mp_art_label[64];
static char mp_lyrics_label[64];

static const char* mp_screen_off_labels[] = {"60s", "90s", "120s", "Off"};
static int mp_screen_off_values[] = {60, 90, 120, 0};
static const char* mp_bass_labels[] = {"Off", "80 Hz", "100 Hz", "120 Hz", "150 Hz", "200 Hz"};
static int mp_bass_values[] = {0, 80, 100, 120, 150, 200};
static const char* mp_limiter_labels[] = {"Off", "Mild", "Medium", "Strong"};
static int mp_limiter_values[] = {0, 1, 2, 3};
static const char* mp_rate_labels[] = {"Device default", "Follow source"};
static int mp_rate_values[] = {0, 1};
static const char* mp_quality_labels[] = {"Fast", "Medium", "Best"};
static int mp_quality_values[] = {0, 1, 2};
static const char* mp_buffer_labels[] = {"1024", "2048", "4096"};
static int mp_buffer_values[] = {1024, 2048, 4096};
static char mp_balance_label_buf[MP_BALANCE_STEPS][24];
static const char* mp_balance_labels[MP_BALANCE_STEPS];
static int mp_balance_values[MP_BALANCE_STEPS];

#define MP_BALANCE_DESC "Adjust the Game and Music mix"

static int mp_get_balance(void) {
	return MusicBalance_getValue();
}
// The mix lives in the shared volume settings, set through the service: a failure says why under the row
static void mp_set_balance(int v) {
	if (MusicBalance_setValue(v) == MUSIC_STATUS_OK) {
		mp_balance_error[0] = '\0';
		mp_balance_item->desc = MP_BALANCE_DESC;
	} else {
		snprintf(mp_balance_error, sizeof(mp_balance_error), "Balance update failed%s%s",
				 MusicClient_error()[0] ? ": " : "", MusicClient_error());
		mp_balance_item->desc = mp_balance_error;
	}
}
static int mp_get_rate(void) {
	return Settings_getRateModeFollowSource() ? 1 : 0;
}

static void mp_size_text(long bytes, char* buf, int size) {
	if (bytes >= 1024 * 1024)
		snprintf(buf, size, "%.1f MB", bytes / (1024.0 * 1024.0));
	else if (bytes >= 1024)
		snprintf(buf, size, "%.1f KB", bytes / 1024.0);
	else
		snprintf(buf, size, "%ld B", bytes);
}

// The clear rows name what they would free
static void mp_refresh_cache_labels(void) {
	char size[32];
	mp_size_text(album_art_get_cache_size(), size, sizeof(size));
	snprintf(mp_art_label, sizeof(mp_art_label), "Clear album art (%s)", size);
	mp_size_text(Lyrics_getCacheSize(), size, sizeof(size));
	snprintf(mp_lyrics_label, sizeof(mp_lyrics_label), "Clear lyrics (%s)", size);
}

// A yes / no over the page: A confirms, B cancels
static bool mp_confirm(const char* title) {
	IndicatorType show_setting = INDICATOR_NONE;
	bool dirty = true;
	PAD_reset();
	for (;;) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_A))
			return true;
		if (PAD_justPressed(BTN_B))
			return false;
		ModuleCommon_PWR_update(&dirty, &show_setting);
		if (dirty) {
			GFX_clear(mp_screen);
			settings_menu_render(mp_screen, show_setting);
			UI_renderConfirmDialog(mp_screen, title, NULL);
			GFX_flip(mp_screen);
			dirty = false;
		} else
			GFX_sync();
	}
}

static void mp_clear_art(void) {
	if (mp_confirm("Clear album art cache?")) {
		album_art_clear_disk_cache();
		mp_refresh_cache_labels();
	}
}

static void mp_clear_lyrics(void) {
	if (mp_confirm("Clear lyrics cache?")) {
		Lyrics_clearCache();
		mp_refresh_cache_labels();
	}
}

static void mp_build_page(void) {
	for (int v = 0; v < MP_BALANCE_STEPS; v++) {
		snprintf(mp_balance_label_buf[v], sizeof(mp_balance_label_buf[v]), "%s", MusicBalance_formatValue(v));
		mp_balance_labels[v] = mp_balance_label_buf[v];
		mp_balance_values[v] = v;
	}
	int idx = 0;
	SettingItem* it = mp_items;
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Auto screen off", "Turn off the screen while music plays",
											 mp_screen_off_labels, 4, mp_screen_off_values,
											 Settings_getScreenOffTimeout, Settings_setScreenOffTimeout, NULL);
	mp_balance_item = &it[idx];
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Balance", MP_BALANCE_DESC, mp_balance_labels, MP_BALANCE_STEPS,
											 mp_balance_values, mp_get_balance, mp_set_balance, NULL);
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("Speaker");
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Bass filter", "High-pass filter to reduce speaker distortion",
											 mp_bass_labels, 6, mp_bass_values, Settings_getBassFilterHz,
											 Settings_setBassFilterHz, NULL);
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Soft limiter", "Limit volume peaks to prevent clipping", mp_limiter_labels,
											 4, mp_limiter_values, Settings_getSoftLimiterIndex,
											 Settings_setSoftLimiterIndex, NULL);
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("Output");
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Sample rate",
											 "Follow source avoids resampling on USB DACs; applies on the next track",
											 mp_rate_labels, 2, mp_rate_values, mp_get_rate,
											 Settings_setRateModeFollowSource, NULL);
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Resampler quality",
											 "Higher quality uses more CPU; applies on the next track", mp_quality_labels,
											 3, mp_quality_values, Settings_getResamplerQuality,
											 Settings_setResamplerQuality, NULL);
	it[idx++] = (SettingItem)ITEM_CYCLE_INIT("Audio buffer",
											 "Larger buffers prevent dropouts; applies on the next track",
											 mp_buffer_labels, 3, mp_buffer_values, Settings_getBufferFrames,
											 Settings_setBufferFrames, NULL);
	it[idx++] = (SettingItem)ITEM_SECTION_INIT("Storage");
	it[idx++] = (SettingItem)ITEM_BUTTON_INIT(mp_art_label, "Delete the cached album art pictures", mp_clear_art);
	it[idx++] = (SettingItem)ITEM_BUTTON_INIT(mp_lyrics_label, "Delete the cached lyrics files", mp_clear_lyrics);

	memset(&mp_page, 0, sizeof(mp_page));
	mp_page.title = "Music Player | Settings";
	mp_page.items = mp_items;
	mp_page.item_count = idx;
	mp_page.max_items = idx;
	mp_page.dynamic_start = -1;
}

ModuleExitReason SettingsModule_run(SDL_Surface* screen) {
	static bool built = false;
	if (!built) {
		mp_build_page();
		built = true;
	}
	mp_screen = screen;
	mp_balance_error[0] = '\0';
	mp_balance_item->desc = MP_BALANCE_DESC;
	mp_refresh_cache_labels();
	for (int i = 0; i < mp_page.item_count; i++)
		settings_item_sync(&mp_items[i]);
	mp_page.selected = 0;
	mp_page.scroll = 0;
	settings_menu_init();
	settings_menu_set_root_back("BACK"); // B returns to the player's menu
	settings_menu_push(&mp_page);

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	int last_balance = MusicBalance_getValue();

	while (1) {
		int old_bass = Settings_getBassFilterHz();
		float old_limiter = Settings_getSoftLimiterThreshold();
		int old_rate_mode = Settings_getRateModeFollowSource();
		int old_quality = Settings_getResamplerQuality();
		int old_buffer = Settings_getBufferFrames();
		GFX_startFrame();
		PAD_poll();

		// MENU: this page's options menu
		ContextMenuItem ctx_items[1];
		int ctx_count = 0;
		ContextMenu_addItem(ctx_items, &ctx_count, "Quit App", CTX_ID_QUIT);
		GlobalInputResult global =
			ModuleCommon_handleGlobalInput(screen, &show_setting, SETTINGS_INTERNAL_MENU, ctx_items, ctx_count);
		if (global.should_quit) {
			settings_menu_init();
			return MODULE_EXIT_QUIT;
		}
		if (global.input_consumed) {
			if (global.dirty)
				dirty = true;
			GFX_sync();
			continue;
		}

		// SELECT: screen off while audio plays (redraw once woken)
		if (ModuleCommon_screenOffOnSelect(screen)) {
			dirty = true;
			continue;
		}

		bool back = false;
		settings_menu_handle_input(&back, &dirty); // B on the page pops it
		if (back) {
			settings_menu_init();
			return MODULE_EXIT_TO_MENU;
		}

		// the mix can change from elsewhere (the volume keys): the row follows
		int balance = MusicBalance_getValue();
		if (last_balance != balance) {
			last_balance = balance;
			settings_item_sync(mp_balance_item);
			dirty = true;
		}
		// the playback daemon takes the speaker and output values at once
		if (old_bass != Settings_getBassFilterHz() || old_limiter != Settings_getSoftLimiterThreshold() ||
			old_rate_mode != Settings_getRateModeFollowSource() || old_quality != Settings_getResamplerQuality() ||
			old_buffer != Settings_getBufferFrames()) {
			(void)MusicClient_setAudioSettings(Settings_getBassFilterHz(), Settings_getSoftLimiterThreshold(),
											   Settings_getRateModeFollowSource(), Settings_getResamplerQuality(),
											   Settings_getBufferFrames());
		}

		ModuleCommon_PWR_update(&dirty, &show_setting);

		if (dirty) {
			GFX_clear(screen);
			settings_menu_render(screen, show_setting);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
}
