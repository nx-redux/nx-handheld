#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "config.h"
#include "utils.h"

#include <msettings.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int lights_initialized = 0;
LightSettings lightsDefault[MAX_LIGHTS] = {0};
static LightSettings lightsOff[MAX_LIGHTS];
static LightSettings lightsCharging[MAX_LIGHTS];
static LightSettings lightsLowBattery[MAX_LIGHTS];
static LightSettings lightsCriticalBattery[MAX_LIGHTS];
static LightSettings lightsSleep[MAX_LIGHTS];
static LightSettings lightsAmbient[MAX_LIGHTS];
static LightSettings (*lights)[MAX_LIGHTS] = NULL;
static bool lights_indicator = false; // `lights` is shown at its info brightness
// Ambient colour (under leds_mutex): set by the thread that presents the game, written to the LEDs by the ones applying
// the rules. Other processes write the LEDs too (the OSD's toggle), so an unchanged colour is still written this often.
#define AMBIENT_REWRITE_MS 1000
static bool ambient_changed = false;
static uint32_t ambient_written_at = 0;

#define PROFILE_OVERRIDE_SIZE 4
static int profile_override_top = -1;
static enum LightProfile profile_override[PROFILE_OVERRIDE_SIZE];

// The battery thread applies the LED rules too, so the profile state, the
// override stack and the LED writes take this lock. Recursive: the LEDS_
// functions call each other. Cancellation is held off while it is taken, as
// PWR_quit cancels the battery thread and a cancel inside would leave it locked.
static pthread_mutex_t leds_mutex;
static pthread_once_t leds_mutex_once = PTHREAD_ONCE_INIT;
static void leds_mutex_init(void) {
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&leds_mutex, &attr);
	pthread_mutexattr_destroy(&attr);
}
static int leds_lock(void) {
	int cancel_state;
	pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cancel_state);
	pthread_once(&leds_mutex_once, leds_mutex_init);
	pthread_mutex_lock(&leds_mutex);
	return cancel_state;
}
static void leds_unlock(int cancel_state) {
	pthread_mutex_unlock(&leds_mutex);
	int ignored;
	pthread_setcancelstate(cancel_state, &ignored);
}


static uint32_t GFX_extract_average_color(const void* data, unsigned width, unsigned height, size_t pitch) {
	if (!data) {
		return 0;
	}

	const uint32_t* pixels = (const uint32_t*)data;
	int pixel_count = 0;

	uint64_t total_r = 0;
	uint64_t total_g = 0;
	uint64_t total_b = 0;
	uint64_t total_rcolor = 0;
	uint64_t total_gcolor = 0;
	uint64_t total_bcolor = 0;
	uint32_t colorful_pixel_count = 0;

	// Downsample 7x7 instead of 8x8 to de-emphasize effect of
	// repeated scrolling tiles (intentionally interfere with patterns)
	for (unsigned y = 0; y < height; y += 7) {
		for (unsigned x = 0; x < width; x += 7) {
			uint32_t pixel = pixels[y * (pitch / 4) + x];

			// input pixel format: AABBGGRR
			uint8_t r = pixel & 0xFF;
			uint8_t g = (pixel >> 8) & 0xFF;
			uint8_t b = (pixel >> 16) & 0xFF;

			// max_c = max(max(r, g), b)
			uint8_t max_c = r > g ? r : g;
			max_c = max_c > b ? max_c : b;

			// min_c = min(min(r, g), b)
			uint8_t min_c = r < g ? r : g;
			min_c = min_c < b ? min_c : b;

			uint8_t saturation = max_c == 0 ? 0 : (max_c - min_c) * 255 / max_c;

			total_r += r;
			total_g += g;
			total_b += b;
			pixel_count++;
			if (saturation > 50 && max_c > 50) {
				total_rcolor += r;
				total_gcolor += g;
				total_bcolor += b;
				colorful_pixel_count++;
			}
		}
	}

	if (colorful_pixel_count > 0) {
		total_r = total_rcolor;
		total_g = total_gcolor;
		total_b = total_bcolor;
		pixel_count = colorful_pixel_count;
	}

	uint8_t ambient_r = total_r / pixel_count;
	uint8_t ambient_g = total_g / pixel_count;
	uint8_t ambient_b = total_b / pixel_count;

	// keep track of last invocation's values
	// in order to blend them
	static uint16_t amb_prev_r = 0;
	static uint16_t amb_prev_g = 0;
	static uint16_t amb_prev_b = 0;

	uint32_t average_color = (((amb_prev_r + ambient_r) / 2) << 16) |
							 (((amb_prev_g + ambient_g) / 2) << 8) |
							 ((amb_prev_b + ambient_b) / 2);

	amb_prev_r = ambient_r;
	amb_prev_g = ambient_g;
	amb_prev_b = ambient_b;

	return average_color;
}

static void setAmbientLight(LightSettings* light, uint32_t color, int effect) {
	if (light->color1 == color && light->effect == effect)
		return;
	light->color1 = color;
	light->effect = effect;
	ambient_changed = true;
}

// By the zone's file name: the zones and their order differ per device. `mode` is the index in minarch's ambient
// labels. "lr" is the triggers on a Brick but the stick rings on a Brick Pro, whose triggers are "rear"; "l" and "r"
// are the stick rings of the Smart Pro family, which has no trigger LEDs.
static bool ambientModeHasZone(int mode, const char* zone, bool has_fn_zones, bool has_rear) {
	bool top = exactMatch(zone, "m");
	bool single_stick = exactMatch(zone, "l") || exactMatch(zone, "r");
	bool sticks = single_stick || (has_rear && exactMatch(zone, "lr"));
	bool lr = has_rear ? exactMatch(zone, "rear") : (single_stick || exactMatch(zone, "lr"));
	switch (mode) {
	case 1: // All
		return true;
	case 2: // Top
		return top;
	case 3: // FN: the sticks on a device without F keys, where saved settings rely on it
		return has_fn_zones ? exactMatch(zone, "f1") || exactMatch(zone, "f2") : single_stick;
	case 4: // LR
		return lr;
	case 5: // Top/LR
		return top || lr;
	case 6: // Sticks (offered on the Brick Pro)
		return sticks;
	case 7: // Sticks/LR (offered on the Brick Pro)
		return sticks || lr;
	}
	return false;
}

void GFX_setAmbientColor(const void* data, unsigned width, unsigned height, size_t pitch, int mode) {
	if (mode == 0 || MAX_LIGHTS < 4) // the desktop has no lights
		return;

	uint32_t dominant_color = GFX_extract_average_color(data, width, height, pitch);

	int cancel_state = leds_lock();
	bool has_fn_zones = false, has_rear = false;
	for (int i = 0; i < MAX_LIGHTS; i++) {
		has_fn_zones |= exactMatch(lightsAmbient[i].filename, "f1");
		has_rear |= exactMatch(lightsAmbient[i].filename, "rear");
	}
	for (int i = 0; i < MAX_LIGHTS; i++) {
		if (ambientModeHasZone(mode, lightsAmbient[i].filename, has_fn_zones, has_rear))
			setAmbientLight(&lightsAmbient[i], dominant_color, LED_EFFECT_STATIC);
		else // may still hold the game's colour from another mode
			setAmbientLight(&lightsAmbient[i], lightsDefault[i].color1, lightsDefault[i].effect);
	}
	leds_unlock(cancel_state);
}


static void leds_setProfileLocked(int profile) {
	if (lights_initialized == 0)
		return;

	// The OSD LED toggle owns this flag: while it exists the user has
	// explicitly switched the LEDs off, so no profile may relight them.
	if (profile != LIGHT_PROFILE_OFF && access(LEDS_DISABLED_PATH, F_OK) == 0)
		profile = LIGHT_PROFILE_OFF;

	LightSettings* new_lights = NULL;
	bool indicator = true;

	switch (profile) {
	case LIGHT_PROFILE_DEFAULT:
		new_lights = lightsDefault;
		indicator = false;
		break;
	case LIGHT_PROFILE_OFF:
		new_lights = lightsOff;
		indicator = false;
		break;
	case LIGHT_PROFILE_LOW_BATTERY:
		new_lights = lightsLowBattery;
		break;
	case LIGHT_PROFILE_CRITICAL_BATTERY:
		new_lights = lightsCriticalBattery;
		break;
	case LIGHT_PROFILE_CHARGING:
		new_lights = lightsCharging;
		break;
	case LIGHT_PROFILE_SLEEP:
		new_lights = lightsSleep;
		break;
	case LIGHT_PROFILE_AMBIENT:
		new_lights = lightsAmbient;
		indicator = false;
		break;
	default:
		return;
	}
	const uint32_t now = SDL_GetTicks();
	if (lights == (LightSettings(*)[MAX_LIGHTS])new_lights &&
		(profile != LIGHT_PROFILE_AMBIENT || (!ambient_changed && now - ambient_written_at < AMBIENT_REWRITE_MS)))
		return;
	if (profile == LIGHT_PROFILE_AMBIENT) {
		ambient_changed = false;
		ambient_written_at = now;
	}
	lights = (LightSettings(*)[MAX_LIGHTS])new_lights;
	lights_indicator = indicator;

	LEDS_updateLeds();
}

void LEDS_setProfile(int profile) {
	int cancel_state = leds_lock();
	leds_setProfileLocked(profile);
	leds_unlock(cancel_state);
}

static void leds_applyRulesLocked(void) {
	if (lights_initialized == 0) {
		LOG_error("LEDS_applyRules: lights not initialized, skipping\n");
		return;
	}

	// some rules rely on pwr.is_charging and pwr.charge being valid
	bool pwr_ready = PWR_isInitialized();
	if (!pwr_ready)
		LOG_warn("LEDS_applyRules called before PWR_init\n");
	// some rules rely in InitSettings() being called (e.g GetFnMode())
	if (!InitializedSettings())
		LOG_warn("LEDS_applyRules called before InitSettings\n");

	// these are defined in order of priority, not necessarily in the order
	// of LightProfile enum.
	// e.g.
	// - if charging and low battery, charging takes priority
	if (pwr_ready && PWR_isCharging()) {
		LEDS_setProfile(LIGHT_PROFILE_CHARGING);
	}
	// - if critical battery, critical battery takes priority over everything
	else if (pwr_ready && PWR_getCharge() < PWR_LOW_CHARGE) {
		LEDS_setProfile(LIGHT_PROFILE_CRITICAL_BATTERY);
	}
	// - FN switch on (night mode) with "FN turns off LEDs": all off, over everything except critical battery
	else if (InitializedSettings() && CFG_getFnLEDs() && GetFnMode()) {
		LEDS_setProfile(LIGHT_PROFILE_OFF);
	}
	// other rules
	else if (pwr_ready && PWR_getCharge() < PWR_LOW_CHARGE + 10 && PWR_getCharge() >= PWR_LOW_CHARGE) {
		LEDS_setProfile(LIGHT_PROFILE_LOW_BATTERY);
	}
	// - if no other rule applies, use default (or temporary override)
	// manual rules to be set on demand: LIGHT_PROFILE_SLEEP, LIGHT_PROFILE_AMBIENT
	else {
		LEDS_setProfile(LEDS_getProfileOverride());
	}
}

void LEDS_applyRules() {
	int cancel_state = leds_lock();
	leds_applyRulesLocked();
	leds_unlock(cancel_state);
}

static void leds_updateLedsLocked(void) {
	if (lights_initialized == 0) {
		LOG_error("LEDS_updateLeds: lights not initialized, skipping\n");
		return;
	}

	int lightsize = PLAT_getLedCount();
	if (!lights) {
		LOG_error("LEDS_updateLeds called but lights is NULL\n");
		return;
	}
	for (int i = 0; i < lightsize; i++) {
		LightSettings led = (*lights)[i]; // local copy — we may force .effect off below
		int eff_bright = lights_indicator ? led.inbrightness : led.brightness;

		// set brightness of each led
		if (lights_indicator)
			PLAT_setLedInbrightness(&led);
		else
			PLAT_setLedBrightness(&led);

		PLAT_setLedEffectCycles(&led); // set how many times animation should loop
		PLAT_setLedEffectSpeed(&led);  // set animation speed
		PLAT_setLedColor(&led);		   // set color

		// On trimui led_anim hardware a brightness (max_scale) of 0 does NOT stop a
		// running animation — the zone keeps showing its colour (e.g. the green charging
		// breathe with Info Brightness=0, or a muted/disabled zone). Disable the effect
		// outright when the effective brightness is 0 so "0" reliably means off. Operates
		// on the local copy, so the configured effect shown in the UI is untouched.
		if (eff_bright == 0)
			led.effect = 0;		 // "disable"
		PLAT_setLedEffect(&led); // finally set the effect, on trimui devices this also applies the settings
	}
}

void LEDS_updateLeds(void) {
	int cancel_state = leds_lock();
	leds_updateLedsLocked();
	leds_unlock(cancel_state);
}

void LEDS_initLeds() {
	int cancel_state = leds_lock();
	PLAT_initLeds(lightsDefault);

	int lightsize = sizeof(lightsDefault) / sizeof(LightSettings);
	for (int i = 0; i < lightsize; i++) {
		// LIGHT_PROFILE_OFF
		lightsOff[i] = lightsDefault[i];
		lightsOff[i].brightness = 0;
		lightsOff[i].inbrightness = 0;

		// LIGHT_PROFILE_LOW_BATTERY
		lightsLowBattery[i] = lightsDefault[i];
		lightsLowBattery[i].effect = 3; // blink
		lightsLowBattery[i].color1 = 0xFF3300;
		lightsLowBattery[i].cycles = -1; // infinite

		// LIGHT_PROFILE_CRITICAL_BATTERY
		lightsCriticalBattery[i] = lightsDefault[i];
		lightsCriticalBattery[i].effect = 3; // blink
		lightsCriticalBattery[i].color1 = 0xFF0000;
		lightsCriticalBattery[i].cycles = -1; // infinite

		// LIGHT_PROFILE_CHARGING
		lightsCharging[i] = lightsDefault[i];
		lightsCharging[i].effect = 2; // breathe
		lightsCharging[i].color1 = 0x00FF00;
		lightsCharging[i].cycles = -1; // infinite

		// LIGHT_PROFILE_SLEEP
		lightsSleep[i] = lightsDefault[i];
		lightsSleep[i].effect = 2; // breathe
		lightsSleep[i].cycles = 5;

		// LIGHT_PROFILE_AMBIENT
		// just to have sensible defaults, will be updated by GFX_setAmbientColor
		lightsAmbient[i] = lightsDefault[i];
	}

	// this might be called more than once (for reasons), so reset to consistent state
	profile_override_top = -1;

	lights_initialized = 1;

	// once is enough to get us started, will be called by the main loop afterwards
	LEDS_applyRules();
	leds_unlock(cancel_state);
}

bool LEDS_pushProfileOverride(int profile) {
	int cancel_state = leds_lock();
	bool pushed = profile_override_top < PROFILE_OVERRIDE_SIZE - 1;
	if (pushed) {
		profile_override[++profile_override_top] = profile;
		LEDS_applyRules();
	} else {
		LOG_debug("LED_profile stack is full, ignoring.\n");
	}
	leds_unlock(cancel_state);
	return pushed;
}

bool LEDS_popProfileOverride(int profile) {
	int cancel_state = leds_lock();
	bool popped = false;
	if (profile_override_top == -1) {
		LOG_debug("LED_profile stack is empty, nothing to pop.\n");
	} else if (profile_override[profile_override_top] != profile) {
		LOG_debug("LEDS_popProfileOverride attempted to remove %d, but top of stack is %d\n", profile,
				  profile_override[profile_override_top]);
	} else {
		profile_override_top--;
		LEDS_applyRules();
		popped = true;
	}
	leds_unlock(cancel_state);
	return popped;
}

// returns top of stack, or default if stack is empty
int LEDS_getProfileOverride() {
	int cancel_state = leds_lock();
	int profile = profile_override_top == -1 ? LIGHT_PROFILE_DEFAULT : (int)profile_override[profile_override_top];
	leds_unlock(cancel_state);
	return profile;
}
