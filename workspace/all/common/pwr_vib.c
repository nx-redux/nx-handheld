#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "config.h"
#include "utils.h"
#include "vib_levels.h"

#include <errno.h>
#include <msettings.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static struct PWR_Context {
	int initialized;

	int can_sleep;
	int can_poweroff;
	int can_autosleep;
	int requested_sleep;
	int requested_wake;
	int resume_tick;
	int (*screen_off_check)(void);	  // see PWR_setScreenOffCheck
	PWR_callback_t terminate_handler; // see PWR_setTerminateHandler

	pthread_t battery_pt;
	SDL_atomic_t is_charging;
	SDL_atomic_t charge;
	SDL_atomic_t is_usb_connected; // active USB gadget link, not mere charging

	SDL_atomic_t is_online;
	SDL_atomic_t update_secs;
	SDL_atomic_t poll_network_status;

	IndicatorType show_setting;
} pwr = {0};

static int helper_thread_core_set = -1; // -1: nothing recorded -> PWR_pinHelperThread is a no-op
void PWR_setHelperThreadCoreSet(int set_or_minus1) {
	helper_thread_core_set = set_or_minus1;
}
void PWR_pinHelperThread(void) {
	if (helper_thread_core_set >= 0)
		PLAT_pinToCoreSet(helper_thread_core_set);
}
void PWR_pinBackgroundThread(void) {
	PLAT_pinToCoreSet(CPU_SET_SLOW);
}

// Rumble runs on its own thread so callers (the core's rumble callback, the
// launcher's sleep/boot pulses) never block on the sysfs writes behind
// PLAT_setRumble(). The thread only ticks while there is work: idle (motor off,
// nothing queued) it blocks on a condition variable and costs no wakeups at
// all; while a burst is in flight it polls every 17 ms (one 60 fps frame) so
// the 3-tick defer and the OSD "Motor" master switch work.
// The switch lives in libmsettings shared memory and is flipped by another
// process, so there is no in-process event to wait on for it; polling only
// while the motor is on is enough, because flipping it while idle needs no
// reaction anyway.
static struct VIB_Context {
	int initialized;
	pthread_t pt;
	pthread_mutex_t lock;
	pthread_cond_t wake;
	int queued_strength; // guarded by lock
	uint32_t pulse_end;	 // guarded by lock; VIB_startPulse's stop time (SDL ticks), 0 = none
	int quit;			 // guarded by lock
	int strength;		 // applied value; written by the thread only
} vib = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER};
#ifndef MAX_STRENGTH
#define MAX_STRENGTH 0xFFFF
#endif
// Below roughly 60% drive the motors on these devices spin but cannot be
// felt (Smart Pro S: a third-power 80 ms burst is invisible, 60% registers).
// Cores emulate cartridge rumble as short, partial
// bursts — gambatte reports the in-frame duty of the cart's rumble bit, so
// Pokémon Pinball asks for ~33% — which would all be lost. Map every
// non-zero request into the range of the user's "Vibration strength" level
// instead (vib_levels.h): weakest → floor, full → ceiling.
static int VIB_feltStrength(int strength) {
	if (strength <= 0)
		return 0;
	int floor_pct, ceil_pct;
	VIB_levelRange(GetRumbleStrength(), &floor_pct, &ceil_pct);
	int lo = (int)((long long)MAX_STRENGTH * floor_pct / 100);
	int hi = (int)((long long)MAX_STRENGTH * ceil_pct / 100);
	if (strength >= MAX_STRENGTH)
		return hi;
	return lo + (int)((long long)strength * (hi - lo) / MAX_STRENGTH);
}

static void* VIB_thread(void* arg) {
#define DEFER_FRAMES 3
	int defer = 0;
	while (1) {
		pthread_mutex_lock(&vib.lock);
		// Idle: sleep until VIB_setStrength() or VIB_quit() signals. The first
		// tick after a wakeup applies the request immediately.
		while (!vib.quit && vib.queued_strength == 0 && vib.strength == 0) {
			defer = 0;
			pthread_cond_wait(&vib.wake, &vib.lock);
		}
		if (vib.pulse_end && (int32_t)(SDL_GetTicks() - vib.pulse_end) >= 0) {
			vib.pulse_end = 0;
			vib.queued_strength = 0;
		}
		int quit = vib.quit;
		int queued = vib.queued_strength;
		pthread_mutex_unlock(&vib.lock);

		if (quit) {
			if (vib.strength) { // never leave the motor running behind us
				vib.strength = 0;
				PLAT_setRumble(0);
			}
			break;
		}

		// Master motor switch (OSD "Motor" widget, libmsettings shm): while it
		// is off nothing reaches the motor, and flipping it mid-rumble stops
		// the motor on the next tick because the applied value diverges.
		int wanted = GetRumble() ? VIB_feltStrength(queued) : 0;
		if (wanted != vib.strength) {
			if (defer < DEFER_FRAMES && wanted == 0) { // minimize vacillation between 0 and some number (which this motor doesn't like)
				defer += 1;
			} else {
				vib.strength = wanted;
				defer = 0;
				PLAT_setRumble(vib.strength);
			}
		}
		SDL_Delay(17);
	}
	return 0;
}
void VIB_init(void) {
	vib.queued_strength = vib.strength = 0;
	vib.quit = 0;
	pthread_create(&vib.pt, NULL, &VIB_thread, NULL);
	vib.initialized = 1;
}
// Stops the thread and switches the motor off. Must run before QuitSettings()
// unmaps the libmsettings shm the thread reads while a burst is active.
void VIB_quit(void) {
	if (!vib.initialized)
		return;

	pthread_mutex_lock(&vib.lock);
	vib.queued_strength = 0;
	vib.quit = 1;
	pthread_cond_signal(&vib.wake);
	pthread_mutex_unlock(&vib.lock);
	pthread_join(vib.pt, NULL); // at most one 17 ms tick
	vib.initialized = 0;
}
void VIB_setStrength(int strength) {
	pthread_mutex_lock(&vib.lock);
	vib.pulse_end = 0; // a new request replaces a running VIB_startPulse
	if (vib.queued_strength != strength) {
		vib.queued_strength = strength;
		pthread_cond_signal(&vib.wake);
	}
	pthread_mutex_unlock(&vib.lock);
}
int VIB_getStrength(void) {
	return vib.strength;
}

#define MIN_STRENGTH 0x0000
#define NUM_INCREMENTS 10

static int VIB_scaleStrength(int strength) { // scale through 0-10 (NUM_INCREMENTS)
	int scaled_strength = MIN_STRENGTH + (int)(strength * ((long long)(MAX_STRENGTH - MIN_STRENGTH) / NUM_INCREMENTS));
	return scaled_strength; // between 0x0000 and 0xFFFF
}

void VIB_singlePulse(int strength, int duration_ms) {
	VIB_setStrength(VIB_scaleStrength(strength));
	usleep(duration_ms * 1000);
	VIB_setStrength(0);
}


// VIB_singlePulse without the wait: the vibration thread stops the motor
// after duration_ms, so the caller goes on at once.
void VIB_startPulse(int strength, int duration_ms) {
	pthread_mutex_lock(&vib.lock);
	vib.queued_strength = VIB_scaleStrength(strength);
	vib.pulse_end = SDL_GetTicks() + duration_ms;
	if (!vib.pulse_end)
		vib.pulse_end = 1; // 0 means no pulse
	pthread_cond_signal(&vib.wake);
	pthread_mutex_unlock(&vib.lock);
}

// Feedback for the "Vibration strength" setting: one pulse at the level's
// floor, i.e. what the weakest game rumble will feel like on that level.
void VIB_previewStrength(void) {
	VIB_setStrength(1); // any non-zero request maps to the floor
	usleep(150 * 1000);
	VIB_setStrength(0);
}

void VIB_triplePulse(int strength, int duration_ms, int gap_ms) {
	for (int i = 0; i < 3; i++) {
		if (i > 0)
			usleep(gap_ms * 1000);
		VIB_singlePulse(strength, duration_ms);
		usleep(gap_ms * 1000);
	}
}

///////////////////////////////

// --- capture-daemon indicators ----------------------------------------------
// The OSD screenshot/recorder daemons advertise themselves through PID files;
// the menu bar shows a camera/record icon while they're alive so the user
// knows a background capture service is armed. Cached briefly: this is read
// on every rendered frame via GFX_blitHardwareGroup.
static int capture_pidfile_alive(const char* path) {
	FILE* f = fopen(path, "r");
	if (!f)
		return 0;
	int pid = 0;
	int ok = fscanf(f, "%d", &pid) == 1;
	fclose(f);
	return ok && pid > 0 && kill(pid, 0) == 0;
}

void PWR_captureStatus(int* screenshot_armed, int* recording) {
	static uint32_t checked_at = 0;
	static int cap = 0;
	static int rec = 0;
	uint32_t now = SDL_GetTicks();
	if (!checked_at || now - checked_at >= 500) {
		checked_at = now ? now : 1;
		cap = capture_pidfile_alive("/tmp/screenshot.pid");
		rec = capture_pidfile_alive("/tmp/screenrecorder.pid");
	}
	if (screenshot_armed)
		*screenshot_armed = cap;
	if (recording)
		*recording = rec;
}

static void PWR_updateBatteryStatus(void) {
	int is_charging, charge;
	PLAT_getBatteryStatusFine(&is_charging, &charge);
	SDL_AtomicSet(&pwr.is_charging, is_charging);
	SDL_AtomicSet(&pwr.charge, charge);
	SDL_AtomicSet(&pwr.is_usb_connected, PLAT_isUSBConnected());

	// this is technically redundant, but PWR_update() might not always be called to conserve battery and cycles
	LEDS_applyRules();
}

static void PWR_updateNetworkStatus(void) {
	if (SDL_AtomicGet(&pwr.poll_network_status)) {
		int is_online;
		PLAT_getNetworkStatus(&is_online);
		SDL_AtomicSet(&pwr.is_online, is_online);
	}
}

void PWR_updateFrequency(int secs, int updateWifi) {
	if (secs > 0)
		SDL_AtomicSet(&pwr.update_secs, secs);
	SDL_AtomicSet(&pwr.poll_network_status, updateWifi);
}

static void* PWR_monitorBattery(void* arg) {
	while (1) {
		// Poll BEFORE the first sleep: the network status feeds the menu-bar
		// wifi icon and PWR_isOnline(), which every process starts with a
		// stale "offline": sleeping first would have each freshly launched app
		// claim no wifi for a full interval.
		PWR_updateBatteryStatus();
		PWR_updateNetworkStatus();
		struct PWR_Context* pwr_ctx = (struct PWR_Context*)arg;
		int interval = SDL_AtomicGet(&pwr_ctx->update_secs);
		if (interval <= 0)
			interval = 1;
		sleep(interval);
	}
	return NULL;
}

void PWR_init(void) {
	pwr.can_sleep = 1;
	pwr.can_poweroff = 1;
	pwr.can_autosleep = 1;

	pwr.requested_sleep = 0;
	pwr.requested_wake = 0;
	pwr.resume_tick = 0;

	SDL_AtomicSet(&pwr.charge, PWR_LOW_CHARGE);

	SDL_AtomicSet(&pwr.update_secs, 5);
	SDL_AtomicSet(&pwr.poll_network_status, 1);
	pwr.initialized = 1;

	if (CFG_getHaptics()) // the thread ends it: waiting here held up every app's launch by 100 ms
		VIB_startPulse(VIB_bootStrength, VIB_bootDuration_ms);

	PWR_updateBatteryStatus();

	pthread_create(&pwr.battery_pt, NULL, &PWR_monitorBattery, &pwr);
	LOG_info("PWR_init complete\n");
}
void PWR_quit(void) {
	if (!pwr.initialized)
		return;

	// cancel battery thread
	pthread_cancel(pwr.battery_pt);
	pthread_join(pwr.battery_pt, NULL);
}

int PWR_ignoreSettingInput(int btn, IndicatorType show_setting) {
	return show_setting && (btn == BTN_MOD_PLUS || btn == BTN_MOD_MINUS);
}

IndicatorType PWR_getShowSetting(void) {
	return pwr.show_setting;
}

// Screen off instead of sleep (PWR_setScreenOffCheck): only the backlight goes
// off, so background music keeps playing. Mirrors PWR_update's power button: a
// tap turns the screen back on, a 1 s hold or the power-off event powers off.
// Returns true when the check stayed false for SCREEN_OFF_SLEEP_GRACE_MS (the
// music stopped, ended or was paused): the caller then sleeps as the tap asked.
// The grace keeps a radio rebuffer from ending it.
#define SCREEN_OFF_CHECK_MS 1000
#define SCREEN_OFF_SLEEP_GRACE_MS 5000
static bool PWR_screenOff(void) {
	LOG_info("Screen off (background audio playing)\n");
	PAD_reset();
	PLAT_enableBacklight(0);

	uint32_t power_pressed_at = 0;
	uint32_t checked_at = SDL_GetTicks();
	uint32_t idle_since = 0; // when the check first failed, 0 while it holds
	bool sleep_now = false;
	while (!sleep_now) {
		SDL_Delay(16);
		PAD_poll();
		uint32_t now = SDL_GetTicks();

		if (PAD_justPressed(BTN_POWER))
			power_pressed_at = now;
		if (PAD_justReleased(BTN_POWEROFF) || (power_pressed_at && now - power_pressed_at >= 1000)) {
			power_pressed_at = 0;
			system("gametimectl.elf stop_all");
			PWR_powerOff(0);
		}
		if (PAD_justReleased(BTN_SLEEP) && power_pressed_at)
			break;

		if (now - checked_at >= SCREEN_OFF_CHECK_MS) {
			checked_at = now;
			if (pwr.screen_off_check())
				idle_since = 0;
			else if (!idle_since)
				idle_since = now;
			else
				sleep_now = now - idle_since >= SCREEN_OFF_SLEEP_GRACE_MS;
		}
	}

	PAD_reset();
	if (!sleep_now)
		PLAT_enableBacklight(1);
	return sleep_now;
}

static uint32_t last_input_at = 0;	  // timestamp of last input (autosleep)
static uint32_t power_pressed_at = 0; // timestamp when power button was just pressed

// Set by PWR_updateDeferred, possibly on a thread of the core's own; run by
// PWR_runDeferred on the main thread.
static volatile enum {
	DEFERRED_NONE,
	DEFERRED_SLEEP,
	DEFERRED_POWEROFF,
} deferred_action = DEFERRED_NONE;

static void PWR_doPowerOff(PWR_callback_t before_sleep) {
	if (before_sleep)
		before_sleep();
	system("gametimectl.elf stop_all");
	PWR_powerOff(0);
}

static void PWR_doSleep(PWR_callback_t before_sleep, PWR_callback_t after_sleep) {
	if (before_sleep)
		before_sleep();
	PWR_sleep();
	if (after_sleep)
		after_sleep();
}

static void PWR_updateImpl(bool* _dirty, IndicatorType* _show_setting, PWR_callback_t before_sleep, PWR_callback_t after_sleep, bool defer) {
	bool dirty = _dirty ? *_dirty : false;
	IndicatorType show_setting = _show_setting ? *_show_setting : INDICATOR_NONE;

	static uint32_t checked_charge_at = 0;	  // timestamp of last time checking charge
	static uint32_t setting_shown_at = 0;	  // timestamp when settings started being shown
	static uint32_t mod_unpressed_at = 0;	  // timestamp of last time brightness modifier was NOT held
	static uint32_t colortemp_pressed_at = 0; // timestamp of the color-temperature modifier's press edge
	static int was_fn_on = -1;
	static int was_speaker_muted = -1;
	if (was_fn_on == -1 && InitializedSettings()) {
		was_fn_on = GetFnMode();
		was_speaker_muted = GetSpeakerMute();
	}

	static int was_charging = -1;
	if (was_charging == -1)
		was_charging = SDL_AtomicGet(&pwr.is_charging);

	uint32_t now = SDL_GetTicks();
	if (PAD_anyPressed() || last_input_at == 0)
		last_input_at = now;

#define CHARGE_DELAY 1000
	if (dirty || now - checked_charge_at >= CHARGE_DELAY) {
		int is_charging = SDL_AtomicGet(&pwr.is_charging);
		if (was_charging != is_charging) {
			was_charging = is_charging;
			dirty = true;
		}
		// the percentage, when shown, follows the charge (it climbs while charging)
		static int was_charge = -1;
		int charge = SDL_AtomicGet(&pwr.charge);
		if (was_charge != charge) {
			if (was_charge != -1 && CFG_getShowBatteryPercent())
				dirty = true;
			was_charge = charge;
		}
		checked_charge_at = now;
	}

	// Capture daemons (screenshot/recorder): redraw the menu bar when their
	// state flips so the indicator appears/disappears promptly.
	{
		static int was_cap = -1;
		static int was_rec = -1;
		int cap, rec;
		PWR_captureStatus(&cap, &rec);
		if (cap != was_cap || rec != was_rec) {
			if (was_cap != -1)
				dirty = true;
			was_cap = cap;
			was_rec = rec;
		}
	}

	if (PAD_justReleased(BTN_POWEROFF) || (power_pressed_at && now - power_pressed_at >= 1000)) {
		// cleared so a hold where power-off is disabled fires once, not every frame
		power_pressed_at = 0;
		if (pwr.can_poweroff) {
			if (defer)
				deferred_action = DEFERRED_POWEROFF;
			else
				PWR_doPowerOff(before_sleep);
		}
	}

	if (PAD_justPressed(BTN_POWER)) {
		if (now - pwr.resume_tick < 1000) {
			LOG_debug("ignoring spurious power button press (just resumed)\n");
			power_pressed_at = 0;
		} else {
			power_pressed_at = now;
		}
	}

	const int screenOffDelay = CFG_getScreenTimeoutSecs() * 1000;
	if (screenOffDelay == 0 || (now - last_input_at >= screenOffDelay && PWR_preventAutosleep()))
		last_input_at = now;

	const bool autosleep_expired = screenOffDelay > 0 && now - last_input_at >= screenOffDelay;
	const bool power_tap = pwr.can_sleep && PAD_justReleased(BTN_SLEEP) && power_pressed_at;
	bool sleep_now = pwr.requested_sleep || power_tap || autosleep_expired;

	if (!defer && power_tap && pwr.screen_off_check && pwr.screen_off_check()) {
		sleep_now = PWR_screenOff();
		last_input_at = now = SDL_GetTicks();
		power_pressed_at = 0;
		dirty = true;
	}

	if (sleep_now) {
		pwr.requested_sleep = 0;
		if (!defer)
			PWR_doSleep(before_sleep, after_sleep);
		else if (deferred_action != DEFERRED_POWEROFF)
			deferred_action = DEFERRED_SLEEP;
		last_input_at = now = SDL_GetTicks();
		power_pressed_at = 0;
		dirty = true;
	}
	// A tap that did not sleep (sleep disabled) must not leave the hold timer
	// running, or the power-off check above fires a second later.
	if (PAD_justReleased(BTN_POWER))
		power_pressed_at = 0;


	// Track when brightness modifier is not held (for delayed overlay show)
	if (!BTN_MOD_BRIGHTNESS || !PAD_isPressed(BTN_MOD_BRIGHTNESS)) {
		mod_unpressed_at = now;
	}
	// Color-temperature modifier: time the hold from its press edge, not from the
	// last frame it was not held — so holding it alone still shows the indicator/
	// hint after MOD_DELAY like brightness does. The media/music players consume
	// the START button (they open a controls modal on it) and skip PWR_update on
	// those frames, so a "not held" counter would go stale and flash the indicator
	// when PWR_update later resumes with START still down. Keying off justPressed
	// means the hold only counts when PWR_update actually observed the press.
	if (PAD_justPressed(BTN_MOD_COLORTEMP)) {
		colortemp_pressed_at = now;
	} else if (!BTN_MOD_COLORTEMP || !PAD_isPressed(BTN_MOD_COLORTEMP)) {
		colortemp_pressed_at = 0;
	}

	// Hide the setting overlay after a delay, or immediately when modifier is released
#define SETTING_DELAY 500
	int brightness_held = BTN_MOD_BRIGHTNESS && PAD_isPressed(BTN_MOD_BRIGHTNESS);
	int colortemp_held = BTN_MOD_COLORTEMP && PAD_isPressed(BTN_MOD_COLORTEMP);
	if (show_setting && now - setting_shown_at >= SETTING_DELAY && !brightness_held && !colortemp_held) {
		show_setting = INDICATOR_NONE;
		dirty = true;
	}

	// Show setting overlay when adjusting volume or brightness
#define MOD_DELAY 250
	int plus_minus_active = PAD_isPressed(BTN_MOD_PLUS) || PAD_isPressed(BTN_MOD_MINUS);
	int plus_minus_repeated = PAD_justRepeated(BTN_MOD_PLUS) || PAD_justRepeated(BTN_MOD_MINUS);
	int brightness_long_held = brightness_held && now - mod_unpressed_at >= MOD_DELAY;
	int colortemp_long_held = colortemp_held && colortemp_pressed_at && now - colortemp_pressed_at >= MOD_DELAY;
	if (
		(brightness_long_held) ||
		(colortemp_long_held) ||
		(brightness_held && plus_minus_active) ||
		(colortemp_held && plus_minus_active) ||
		((!BTN_MOD_VOLUME || !BTN_MOD_BRIGHTNESS || !BTN_MOD_COLORTEMP) && plus_minus_repeated)) {
		setting_shown_at = now;
		if (brightness_held) {
			show_setting = INDICATOR_BRIGHTNESS;
		} else if (colortemp_held) {
			show_setting = INDICATOR_COLORTEMP;
		} else {
			show_setting = INDICATOR_VOLUME;
		}
	}

	if (InitializedSettings()) {
		int fn_on = GetFnMode();
		int speaker_muted = GetSpeakerMute();
		if (fn_on != was_fn_on || speaker_muted != was_speaker_muted) {
			was_fn_on = fn_on;
			was_speaker_muted = speaker_muted;
			show_setting = INDICATOR_VOLUME;
			setting_shown_at = now;
		}
	}

	LEDS_applyRules();

	if (show_setting)
		dirty = true; // shm is slow or keymon is catching input on the next frame
	// Callers that pass no _show_setting (keyboard, confirm dialog) restart
	// from INDICATOR_NONE every frame, so the hide branch above never runs for
	// them: on modifier release the published state dropped to NONE without a
	// repaint and the hint bar kept showing the modifier pairs (e.g. "COLOR
	// TEMP") until something else dirtied the screen. Any transition of the
	// published state must repaint.
	if (pwr.show_setting != show_setting)
		dirty = true;
	pwr.show_setting = show_setting;
	if (_dirty)
		*_dirty = dirty;
	if (_show_setting)
		*_show_setting = show_setting;
}

void PWR_update(bool* dirty, IndicatorType* show_setting, PWR_callback_t before_sleep, PWR_callback_t after_sleep) {
	PWR_updateImpl(dirty, show_setting, before_sleep, after_sleep, false);
}

void PWR_updateDeferred(bool* dirty, IndicatorType* show_setting) {
	PWR_updateImpl(dirty, show_setting, NULL, NULL, true);
}

void PWR_runDeferred(PWR_callback_t before_sleep, PWR_callback_t after_sleep) {
	int action = deferred_action;
	if (action == DEFERRED_NONE)
		return;
	deferred_action = DEFERRED_NONE;
	if (action == DEFERRED_POWEROFF) {
		if (pwr.can_poweroff)
			PWR_doPowerOff(before_sleep);
		return;
	}
	PWR_doSleep(before_sleep, after_sleep);
	last_input_at = SDL_GetTicks();
	power_pressed_at = 0;
}

// Whether the sleep button puts the device to sleep
void PWR_disableSleep(void) {
	pwr.can_sleep = 0;
}
void PWR_enableSleep(void) {
	pwr.can_sleep = 1;
}

void PWR_setScreenOffCheck(int (*check)(void)) {
	pwr.screen_off_check = check;
}

void PWR_disablePowerOff(void) {
	pwr.can_poweroff = 0;
}
void PWR_enablePowerOff(void) {
	pwr.can_poweroff = 1;
}
void PWR_beginCritical(void) {
	PWR_disablePowerOff();
	putInt(POWEROFF_BLOCKED_PATH, (int)getpid());
}
void PWR_endCritical(void) {
	PWR_enablePowerOff();
	if (getInt(POWEROFF_BLOCKED_PATH) == (int)getpid()) // another app's marker is left alone
		unlink(POWEROFF_BLOCKED_PATH);
}

void PWR_setTerminateHandler(PWR_callback_t handler) {
	pwr.terminate_handler = handler;
}
void PWR_terminate(void) {
	if (!pwr.can_poweroff)
		return;
	if (pwr.terminate_handler)
		pwr.terminate_handler();
	else
		PWR_doPowerOff(NULL);
}
void PWR_powerOff(int reboot) {
	if (pwr.can_poweroff) {
		CFG_flushPending(); // a Settings value mid-edit is only in memory until its edit ends
		SDL_Surface* screen = GFX_resize(FIXED_WIDTH, FIXED_HEIGHT, FIXED_PITCH);
		GFX_setScreen(screen);

		char* msg;
		if (HAS_POWER_BUTTON || HAS_POWEROFF_BUTTON) {
			if (exists(AUTO_RESUME_PATH))
				msg = (char*)"Quicksave created,\npowering off";
			else if (reboot > 0)
				msg = (char*)"Rebooting";
			else
				msg = (char*)"Powering off";
		} else {
			msg = exists(AUTO_RESUME_PATH) ? (char*)"Quicksave created,\npower off now" : (char*)"Power off now";
		}

		PLAT_clearLayers(0);
		PLAT_clearAll();
		GFX_blitMessage(font.large, msg, screen, &(SDL_Rect){0, 0, screen->w, screen->h});
		GFX_flip(screen);

		/* The music owner is independent of the foreground app; only an actual
		 * poweroff ends it, and a missing/crashed owner is harmless. */
		system("musicplayerctl.elf shutdown >/dev/null 2>&1");
		system("killall -TERM keymon.elf");
		system("killall -TERM audiomon.elf");

		PWR_updateFrequency(-1, false);

		PLAT_powerOff(reboot);
	}
}

// The Smart Pro S's speaker amp is switched off by audiomon, at its next poll after the volume goes to 0 (elsewhere
// the volume write does it): stopped before that, it would leave the amp on for the whole sleep. It polls every
// 50 ms; 120 ms allows two polls, and bounds the wait when the amp stays on.
static void PWR_waitSpeakerAmpOff(void) {
	if (strcmp(PLATFORM, "tg5050") != 0)
		return;
	for (int waited = 0; waited < 120 && getInt("/sys/class/speaker/mute") != 1; waited += 10)
		SDL_Delay(10);
}

static void PWR_enterSleep(void) {
	CFG_flushPending(); // a Settings value mid-edit is only in memory until its edit ends
	system("musicplayerctl.elf sleep >/dev/null 2>&1");
	SND_pauseAudio(true);
	LEDS_pushProfileOverride(LIGHT_PROFILE_SLEEP);
	if (CFG_getHaptics()) {
		VIB_singlePulse(VIB_sleepStrength, VIB_sleepDuration_ms);
	}
	PLAT_enableBacklight(0);
	SetRawVolume(MUTE_VOLUME_RAW);
	system("killall -STOP keymon.elf");
	// keymon stopped in the middle of a buzz leaves the motor on
	PLAT_setRumble(0);
	PWR_waitSpeakerAmpOff();
	system("killall -STOP audiomon.elf");

	PWR_updateFrequency(-1, false);

	sync();
}
static void PWR_exitSleep(void) {
	LEDS_popProfileOverride(LIGHT_PROFILE_SLEEP);

	PWR_updateFrequency(-1, true);

	system("killall -CONT keymon.elf");
	system("killall -CONT audiomon.elf");

	if (CFG_getHaptics()) {
		VIB_singlePulse(VIB_sleepStrength, VIB_sleepDuration_ms);
	}
	PLAT_enableBacklight(1);
	// reinitialize audio after sleep otherwise it doesnt come back on sometimes
	LOG_info("Reinitialize audio after sleep\n");
	SND_reinitAfterSleep();

	// Restore volume (also unmutes speaker amp) AFTER audio device is reinitialized
	SetVolume(GetVolume());
	/* audiomon is running again and has republished routing before the owner
	 * is asked to reopen its stream. */
	system("musicplayerctl.elf wake >/dev/null 2>&1");

	sync();
}

static void PWR_waitForWake(void) {
	uint32_t sleep_ticks = SDL_GetTicks();
	const int sleepDelay = CFG_getSuspendTimeoutSecs() * 1000;
	while (!PAD_wake()) {
		if (pwr.requested_wake) {
			pwr.requested_wake = 0;
			break;
		}
		SDL_Delay(200);
#ifdef NX_DESKTOP
		// the desktop stays asleep until a wake key: no deep sleep, no power off
		(void)sleep_ticks;
		(void)sleepDelay;
		continue;
#endif
		if (sleepDelay > 0 && SDL_GetTicks() - sleep_ticks >= sleepDelay) {
			if (SDL_AtomicGet(&pwr.is_charging) ||
				(CFG_getKeepAwakeUSB() && SDL_AtomicGet(&pwr.is_usb_connected))) {
				sleep_ticks += 60000; // check again in a minute
				continue;
			}
			if (PLAT_supportsDeepSleep()) {
				int ret = PWR_deepSleep();
				if (ret == 0) {
					return;
				} else {
					LOG_warn("failed to enter deep sleep - powering off\n");
				}
			}
			if (pwr.can_poweroff)
				PWR_powerOff(0);
		}
	}
}

void PWR_sleep(void) {
	LOG_info("Entering hybrid sleep\n");

	system("gametimectl.elf stop_all");

	GFX_clear(GFX_getScreen());
	PAD_reset();
	PWR_enterSleep();
	PWR_waitForWake();
	PWR_exitSleep();
	PAD_reset();

	system("gametimectl.elf resume");

	pwr.resume_tick = SDL_GetTicks();
}

int PWR_deepSleep(void) {
	// Run `${BIN_PATH}/suspend` if it exists, then fall back
	// to the PLAT_deepSleep implementation.
	//
	// We assume the suspend executable exits after a full
	// suspend/resume cycle.
	if (exists(BIN_PATH "/suspend")) {
		LOG_info("suspending using platform suspend executable\n");

		int ret = system("'" BIN_PATH "/suspend'");
		if (ret < 0) {
			LOG_error("failed to launch suspend executable: %d\n", errno);
			return -1;
		}

		LOG_info("suspend executable exited with %d\n", ret);
		return ret == 0 ? 0 : -1;
	}

	return PLAT_deepSleep();
}

void PWR_disableAutosleep(void) {
	pwr.can_autosleep = 0;
}
void PWR_enableAutosleep(void) {
	// the time spent with it off is not idle time: a video leaves no input behind
	if (!pwr.can_autosleep)
		last_input_at = SDL_GetTicks();
	pwr.can_autosleep = 1;
}
int PWR_preventAutosleep(void) {
#ifdef NX_DESKTOP
	return 1; // the desktop never sleeps when idle (a Power tap still does)
#endif
	return !pwr.can_autosleep ||
		   (CFG_getKeepAwakeUSB() && SDL_AtomicGet(&pwr.is_usb_connected));
}

// updated by PWR_updateNetworkStatus()
int PWR_isOnline(void) {
	return SDL_AtomicGet(&pwr.is_online);
}


bool PWR_isInitialized(void) {
	return pwr.initialized != 0;
}

int PWR_isCharging(void) {
	return SDL_AtomicGet(&pwr.is_charging);
}

int PWR_getCharge(void) {
	return SDL_AtomicGet(&pwr.charge);
}

bool PWR_consumeRequestedWake(void) {
	if (!pwr.requested_wake)
		return false;
	pwr.requested_wake = 0;
	return true;
}
