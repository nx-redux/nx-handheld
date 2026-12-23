#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "config.h"

#include <msettings.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static inline int hud_scale(const GFX_AssetSheet* sheet, int a) {
	if (sheet && sheet->scale != FIXED_SCALE)
		return (int)((a)*sheet->scale + 0.5f);
	return SCALE1(a);
}

// While charging with the percentage shown, the battery is the wider ASSET_BATTERY_CHARGING: the bolt alone would
// leave no room for the number.
static int batteryShowsChargingPercent(int is_charging) {
	return is_charging && CFG_getShowBatteryPercent();
}

// The battery glyph's rect as GFX_blitBatteryAtPosition draws it now, for laying out the status group around it.
static SDL_Rect batteryRect(void) {
	return GFX_getAssetSheet()->rects[batteryShowsChargingPercent(PWR_isCharging()) ? ASSET_BATTERY_CHARGING
																					: ASSET_BATTERY];
}

// The battery percentage in `room`: centred across it, one pixel above the middle.
static void blitBatteryPercent(SDL_Surface* dst, SDL_Rect room) {
	char percentage[16];
	snprintf(percentage, sizeof(percentage), "%i", PWR_getCharge());
	SDL_Surface* text = GFX_getCachedText(font.micro, percentage, uintToColour(THEME_COLOR6_255));
	if (text)
		SDL_BlitSurface(text, NULL, dst,
						&(SDL_Rect){room.x + (room.w - text->w) / 2, room.y + (room.h - text->h) / 2 - 1});
}

static void GFX_blitBatteryAtPosition(SDL_Surface* dst, int x, int y) {
	SDL_Rect battery_rect = GFX_getAssetSheet()->rects[ASSET_BATTERY];
	int is_charging = PWR_isCharging();

	if (batteryShowsChargingPercent(is_charging)) {
		SDL_Rect charging_rect = GFX_getAssetSheet()->rects[ASSET_BATTERY_CHARGING];
		GFX_blitAssetColor(ASSET_BATTERY_CHARGING, NULL, dst, &(SDL_Rect){x, y}, THEME_COLOR6);

		// the space right of the bolt (the glyph's units 7 to 23)
		int left = SCALE1(7);
		blitBatteryPercent(dst, (SDL_Rect){x + left, y, charging_rect.w - left - SCALE1(1), charging_rect.h});
	} else if (is_charging) {
		GFX_blitAssetColor(ASSET_BATTERY, NULL, dst, &(SDL_Rect){x, y}, THEME_COLOR6);
		GFX_blitAssetColor(ASSET_BATTERY_BOLT, NULL, dst, &(SDL_Rect){x + SCALE1(3), y + SCALE1(2)}, THEME_COLOR6);
	} else {
		int percent = PWR_getCharge();
		GFX_blitAssetColor(percent <= 10 ? ASSET_BATTERY_LOW : ASSET_BATTERY, NULL, dst, &(SDL_Rect){x, y}, THEME_COLOR6);

		if (CFG_getShowBatteryPercent()) {
			blitBatteryPercent(dst, (SDL_Rect){x + 1, y, battery_rect.w, battery_rect.h});
		} else {
			SDL_Rect fill_rect = GFX_getAssetSheet()->rects[ASSET_BATTERY_FILL];
			SDL_Rect clip = fill_rect;
			clip.w *= percent;
			clip.w /= 100;
			if (clip.w > 0) {
				clip.x = fill_rect.w - clip.w;
				clip.y = 0;
				GFX_blitAssetColor(percent <= 20 ? ASSET_BATTERY_FILL_LOW : ASSET_BATTERY_FILL, &clip, dst,
								   &(SDL_Rect){x + SCALE1(3) + clip.x, y + SCALE1(2)}, THEME_COLOR6);
			}
		}
	}
}

// The volume / brightness / colour-temperature indicator at the current scale (HW1). Returns its width.
static int GFX_blitHardwareIndicator(const GFX_AssetSheet* sheet, SDL_Surface* dst, int x, int y, IndicatorType indicator_type) {
	int setting_value;
	int setting_min;
	int setting_max;
	int asset;

	int ow = hud_scale(sheet, HW_INDICATOR_WIDTH);
	int ox = x;
	int oy = y;

	// Draw the pill background
	GFX_blitPillColorFromSheet(sheet, ASSET_WHITE_PILL, dst, &(SDL_Rect){ox, oy, ow, hud_scale(sheet, PILL_SIZE)}, THEME_COLOR2, RGB_WHITE);

	// Determine which setting to display
	if (indicator_type == INDICATOR_BRIGHTNESS) {
		setting_value = GetBrightness();
		setting_min = BRIGHTNESS_MIN;
		setting_max = BRIGHTNESS_MAX;
		asset = ASSET_BRIGHTNESS;
	} else if (indicator_type == INDICATOR_COLORTEMP) {
		setting_value = GetColortemp();
		setting_min = COLORTEMP_MIN;
		setting_max = COLORTEMP_MAX;
		asset = ASSET_COLORTEMP;
	} else // INDICATOR_VOLUME
	{
		setting_value = GetVolume();
		setting_min = VOLUME_MIN;
		setting_max = VOLUME_MAX;
		int show_muted = GetSpeakerMute() || setting_value == 0;
		if (GetAudioSink() == AUDIO_SINK_BLUETOOTH)
			asset = (show_muted ? ASSET_BLUETOOTH_OFF : ASSET_BLUETOOTH);
		else
			asset = (show_muted ? ASSET_VOLUME_MUTE : ASSET_VOLUME);
	}

	// Draw the icon
	SDL_Rect asset_rect = sheet->rects[asset];
	int ax = ox + (hud_scale(sheet, PILL_SIZE) - asset_rect.w) / 2;
	int ay = oy + (hud_scale(sheet, PILL_SIZE) - asset_rect.h) / 2;
	GFX_blitAssetColorFromSheet(sheet, asset, NULL, dst, &(SDL_Rect){ax, ay}, THEME_COLOR6);

	// Draw the progress bar background
	ox += hud_scale(sheet, PILL_SIZE);
	int bar_y = y + hud_scale(sheet, (PILL_SIZE - SETTINGS_SIZE) / 2);
	GFX_blitPillColorFromSheet(sheet, GFX_getMode() == MODE_MAIN ? ASSET_BAR_BG : ASSET_BAR_BG_MENU, dst,
							   &(SDL_Rect){ox, bar_y, hud_scale(sheet, SETTINGS_WIDTH), hud_scale(sheet, SETTINGS_SIZE)}, THEME_COLOR3, RGB_WHITE);

	// Draw the progress bar fill
	float percent = ((float)(setting_value - setting_min) / (setting_max - setting_min));
	if (indicator_type == 1 || indicator_type == 3 || setting_value > 0) {
		GFX_blitPillColorFromSheet(sheet, ASSET_BAR, dst, &(SDL_Rect){ox, bar_y, hud_scale(sheet, SETTINGS_WIDTH) * percent, hud_scale(sheet, SETTINGS_SIZE)}, THEME_COLOR1, RGB_WHITE);
	}

	return ow;
}

// The status group (indicator, or recording, capture, audio, controller, Wi-Fi, battery and clock), centred in the top
// bar. Returns its width in px.
int GFX_blitHardwareGroup(SDL_Surface* dst, IndicatorType show_setting) {
	int ox;
	int ow = 0;

	int bar_h = SCALE1(BUTTON_SIZE) + SCALE1(BUTTON_MARGIN * 2);
	// the right inset: the group's last icon (a BUTTON_MARGIN inside its end) ends on the screen's side margin, as the
	// page title starts on it
	int pad = NX_DP(NX_EDGE_DP) - SCALE1(BUTTON_MARGIN);

	if (show_setting) {
		// the indicator keeps its own size (INDICATOR_SCALE), centred in the top bar
		int oh;
		GFX_hardwareIndicatorSize(&ow, &oh);
		ox = dst->w - pad - ow;
		GFX_blitHardwareIndicatorFixed(dst, ox, (BAR_HEIGHT - oh) / 2, (IndicatorType)show_setting);
	} else {
		ConnectionStrength strength = PLAT_connectionStrength();
		int show_wifi = strength > SIGNAL_STRENGTH_OFF;
		// External audio sink (Bluetooth or USB DAC) — same headphone glyph for both
		int show_ext_audio = GetAudioSink() != AUDIO_SINK_DEFAULT;
		static uint32_t js1_checked_at = 0;
		static int js1_cached = 0;
		uint32_t js1_now = SDL_GetTicks();
		if (js1_checked_at == 0 || js1_now - js1_checked_at >= 500) {
			js1_cached = (access("/dev/input/js1", F_OK) == 0);
			js1_checked_at = js1_now ? js1_now : 1;
		}
		int show_bt_controller = js1_cached;
		bool show_clock = CFG_getShowClock();
		int show_cap = 0;
		int show_rec = 0;
		PWR_captureStatus(&show_cap, &show_rec);
		SDL_Rect battery_rect = batteryRect();

		if (!show_ext_audio && !show_bt_controller && !show_wifi && !show_clock && !show_cap && !show_rec) {
			ow = battery_rect.w + SCALE1(BUTTON_MARGIN * 2);
			ox = dst->w - pad - ow;

			int battery_x = ox + (ow - battery_rect.w) / 2;
			int battery_y = (bar_h - battery_rect.h) / 2;

			GFX_blitBatteryAtPosition(dst, battery_x, battery_y);
		} else {
			ow = SCALE1(BUTTON_MARGIN);

			if (show_rec) {
				SDL_Rect rec_rect = GFX_getAssetSheet()->rects[ASSET_RECORD];
				ow += rec_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_cap) {
				SDL_Rect cap_rect = GFX_getAssetSheet()->rects[ASSET_SCREENSHOT];
				ow += cap_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_ext_audio) {
				SDL_Rect audio_rect = GFX_getAssetSheet()->rects[ASSET_AUDIO];
				ow += audio_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_bt_controller) {
				SDL_Rect ctrl_rect = GFX_getAssetSheet()->rects[ASSET_CONTROLLER];
				ow += ctrl_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_wifi) {
				SDL_Rect wifi_rect = GFX_getAssetSheet()->rects[ASSET_WIFI];
				ow += wifi_rect.w + SCALE1(BUTTON_MARGIN);
			}

			ow += battery_rect.w + SCALE1(BUTTON_MARGIN);

			SDL_Surface* clock = NULL; // cache-owned — do not free
			if (show_clock) {
				int clock_width = 0;
				char timeString[12];
				time_t t = time(NULL);
				struct tm tm = *localtime(&t);
				if (CFG_getClock24H())
					strftime(timeString, 12, "%R", &tm);
				else
					strftime(timeString, 12, "%-I:%M %p", &tm);
				GFX_measureText(font.small, timeString, &clock_width, NULL);
				// Cached: redrawn every frame during list animation but the
				// string only changes once a minute (one stale entry at most).
				clock = GFX_getCachedText(font.small, timeString, uintToColour(THEME_COLOR6_255));
				ow += clock_width + SCALE1(BUTTON_MARGIN);
			}

			ox = dst->w - pad - ow;

			ox += SCALE1(BUTTON_MARGIN);

			if (show_rec) {
				// classic "recording" red dot
				SDL_Rect rec_rect = GFX_getAssetSheet()->rects[ASSET_RECORD];
				int y = (bar_h - rec_rect.h) / 2;

				GFX_blitAssetColor(ASSET_RECORD, NULL, dst, &(SDL_Rect){ox, y}, 0xFF453A);
				ox += rec_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_cap) {
				// camera: screenshot daemon armed (L2+R2 captures)
				SDL_Rect cap_rect = GFX_getAssetSheet()->rects[ASSET_SCREENSHOT];
				int y = (bar_h - cap_rect.h) / 2;

				GFX_blitAssetColor(ASSET_SCREENSHOT, NULL, dst, &(SDL_Rect){ox, y}, THEME_COLOR6);
				ox += cap_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_ext_audio) {
				SDL_Rect audio_rect = GFX_getAssetSheet()->rects[ASSET_AUDIO];
				int x = ox;
				int y = (bar_h - audio_rect.h) / 2;

				GFX_blitAssetColor(ASSET_AUDIO, NULL, dst, &(SDL_Rect){x, y}, THEME_COLOR6);
				ox += audio_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_bt_controller) {
				SDL_Rect ctrl_rect = GFX_getAssetSheet()->rects[ASSET_CONTROLLER];
				int x = ox;
				int y = (bar_h - ctrl_rect.h) / 2;

				GFX_blitAssetColor(ASSET_CONTROLLER, NULL, dst, &(SDL_Rect){x, y}, THEME_COLOR6);
				ox += ctrl_rect.w + SCALE1(BUTTON_MARGIN);
			}

			if (show_wifi) {
				int asset =
					strength == SIGNAL_STRENGTH_HIGH ? ASSET_WIFI : strength == SIGNAL_STRENGTH_MED ? ASSET_WIFI_MED
																: strength == SIGNAL_STRENGTH_LOW	? ASSET_WIFI_LOW
																									: ASSET_WIFI_OFF;
				SDL_Rect wifi_rect = GFX_getAssetSheet()->rects[asset];
				int x = ox;
				int y = (bar_h - wifi_rect.h) / 2;

				GFX_blitAssetColor(asset, NULL, dst, &(SDL_Rect){x, y}, THEME_COLOR6);
				ox += wifi_rect.w + SCALE1(BUTTON_MARGIN);
			}

			int battery_x = ox;
			int battery_y = (bar_h - battery_rect.h) / 2;

			GFX_blitBatteryAtPosition(dst, battery_x, battery_y);
			ox += battery_rect.w + SCALE1(BUTTON_MARGIN);

			if (show_clock && clock) {
				int x = ox;
				int y = (bar_h - clock->h) / 2;
				SDL_BlitSurface(clock, NULL, dst, &(SDL_Rect){x, y});
				// no free — surface is owned by the text cache
			}
		}
	}

	return ow;
}

// The volume / brightness / colour-temperature indicator draws at INDICATOR_SCALE (defines.h), two thirds of the UI

#define IND1(a) ((int)((a) * INDICATOR_SCALE + 0.5f))

void GFX_hardwareIndicatorSize(int* w, int* h) {
	bool fixed = GFX_getIndicatorAssetSheet() != NULL;
	*w = fixed ? IND1(HW_INDICATOR_WIDTH) : SCALE1(HW_INDICATOR_WIDTH);
	*h = fixed ? IND1(PILL_SIZE) : SCALE1(PILL_SIZE);
}

int GFX_blitHardwareIndicatorFixed(SDL_Surface* dst, int x, int y, IndicatorType indicator_type) {
	const GFX_AssetSheet* sheet = GFX_getIndicatorAssetSheet();
	if (!sheet)
		sheet = GFX_getAssetSheet();
	return GFX_blitHardwareIndicator(sheet, dst, x, y, indicator_type);
}

char** GFX_getHardwareHintPairs(IndicatorType show_setting) {
	static char* brightness_pairs[] = {BRIGHTNESS_BUTTON_LABEL, "BRIGHTNESS", NULL};
	static char* colortemp_pairs[] = {BRIGHTNESS_BUTTON_LABEL, "COLOR TEMP", NULL};

	if (show_setting == INDICATOR_BRIGHTNESS)
		return brightness_pairs;
	if (show_setting == INDICATOR_COLORTEMP)
		return colortemp_pairs;
	// Volume alone shows no hint
	return NULL;
}
