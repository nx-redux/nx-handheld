// make -C workspace/desktop test
// Host unit test for workspace/desktop/platform/desktop_msettings.c:
// - refcounted InitSettings / QuitSettings
// - FN (night) mode Set*() guard: when fn_mode == 1 and fn_<field> != UNCHANGED,
//   Set*() must not overwrite the underlying base setting; when fn_<field> == UNCHANGED,
//   Set*() updates the base setting normally (matching device generic_msettings.c)
// - fan speed accessors on tg5050
#include <assert.h>
#include <stdio.h>

#include "msettings.h"

static void test_refcount_init_quit(void) {
	assert(!InitializedSettings());
	InitSettings();
	assert(InitializedSettings());
	SetBrightness(7);
	assert(GetBrightness() == 7);

	// Second InitSettings (e.g. musicplayerd thread) must not reset state
	InitSettingsNoApply();
	assert(InitializedSettings());
	assert(GetBrightness() == 7);

	// First QuitSettings keeps settings initialized for the remaining owner
	QuitSettings();
	assert(InitializedSettings());
	assert(GetBrightness() == 7);

	// Last QuitSettings marks uninitialized; next InitSettings resets to defaults
	QuitSettings();
	assert(!InitializedSettings());
	InitSettings();
	assert(GetBrightness() == SETTINGS_DEFAULT_BRIGHTNESS);
	QuitSettings();
}

static void test_fn_mode_preserves_base_settings(void) {
	InitSettings();

	// Establish known base values
	SetBrightness(8);
	SetColortemp(30);
	SetContrast(3);
	SetSaturation(2);
	SetExposure(1);
	SetJack(0);
	SetAudioSink(AUDIO_SINK_DEFAULT);
	SetVolume(15);

	// Configure FN overrides for brightness/colortemp/contrast/saturation/exposure/volume
	SetFnBrightness(1);
	SetFnColortemp(10);
	SetFnContrast(-2);
	SetFnSaturation(-3);
	SetFnExposure(-1);
	SetFnVolume(0);

	// Enable FN mode: getters return FN overrides, setters must NOT clobber base values
	SetFnMode(1);
	assert(GetBrightness() == 1);
	assert(GetColortemp() == 10);
	assert(GetContrast() == -2);
	assert(GetSaturation() == -3);
	assert(GetExposure() == -1);
	assert(GetVolume() == 0);

	SetBrightness(4);
	SetColortemp(5);
	SetContrast(-4);
	SetSaturation(-5);
	SetExposure(-4);
	SetVolume(3);

	// Disable FN mode: every base value must still equal what it was before FN mode
	SetFnMode(0);
	assert(GetBrightness() == 8);
	assert(GetColortemp() == 30);
	assert(GetContrast() == 3);
	assert(GetSaturation() == 2);
	assert(GetExposure() == 1);
	assert(GetVolume() == 15);

	// When an FN override is UNCHANGED, Set*() while in FN mode updates the base value
	SetFnBrightness(SETTINGS_DEFAULT_FN_NO_CHANGE);
	SetFnVolume(SETTINGS_DEFAULT_FN_NO_CHANGE);
	SetFnMode(1);
	assert(GetBrightness() == 8);
	assert(GetVolume() == 15);
	SetBrightness(6);
	SetVolume(11);
	SetFnMode(0);
	assert(GetBrightness() == 6);
	assert(GetVolume() == 11);

	QuitSettings();
}

static void test_fan_speed(void) {
	InitSettings();
	assert(GetFanSpeed() == SETTINGS_DEFAULT_FAN_SPEED);
	SetFanSpeed(75);
	assert(GetFanSpeed() == 75);
	SetFanSpeed(-3);
	assert(GetFanSpeed() == -3);
	QuitSettings();
}

int main(void) {
	test_refcount_init_quit();
	test_fn_mode_preserves_base_settings();
	test_fan_speed();
	printf("test_desktop_msettings: ok\n");
	return 0;
}
