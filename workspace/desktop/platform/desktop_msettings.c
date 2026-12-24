// Desktop build: host stand-in for the device libmsettings (workspace/<plat>/libmsettings).
// Implements every function the platform's msettings.h declares, compiled once per
// platform against that header. Settings live in memory only, seeded from the header's
// SETTINGS_DEFAULT_* values: no shared memory file, no ALSA mixer, no display driver.
//
// One process can hold two users, as the device's shared memory has two processes: the
// Music Player UI and its in-process playback owner (platform/stubs/desktop_music.c)
// each call InitSettings/QuitSettings. So Init/Quit are reference counted under a
// mutex: only the first Init seeds the defaults and only the last Quit ends the session,
// so the owner starting late does not reset what the UI already set, and the owner
// stopping does not mark the UI's settings uninitialized. Every field is an int, read
// and written whole (as the device's shm fields are); the whole-struct copy (first Init)
// and SetVolume's read-then-write run under the same mutex.
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "msettings.h"

typedef struct {
	int brightness;
	int colortemp;
	int contrast;
	int saturation;
	int exposure;
	int speaker;
	int headphones;
	int game_volume;
	int music_volume;
	int jack;
	int audiosink;
	int fn_mode;
	int speaker_mute;
	int rumble;
	int rumble_strength;
	int fan_speed;
	int fn_brightness;
	int fn_colortemp;
	int fn_contrast;
	int fn_saturation;
	int fn_exposure;
	int fn_volume;
} DesktopSettings;

// the values before InitSettings too
#define DESKTOP_DEFAULTS                                  \
	{                                                     \
		.brightness = SETTINGS_DEFAULT_BRIGHTNESS,        \
		.colortemp = SETTINGS_DEFAULT_COLORTEMP,          \
		.contrast = SETTINGS_DEFAULT_CONTRAST,            \
		.saturation = SETTINGS_DEFAULT_SATURATION,        \
		.exposure = SETTINGS_DEFAULT_EXPOSURE,            \
		.speaker = SETTINGS_DEFAULT_VOLUME,               \
		.headphones = SETTINGS_DEFAULT_HEADPHONE_VOLUME,  \
		.game_volume = SETTINGS_DEFAULT_SOFTWARE_VOLUME,  \
		.music_volume = SETTINGS_DEFAULT_SOFTWARE_VOLUME, \
		.audiosink = AUDIO_SINK_DEFAULT,                  \
		.rumble = 1,                                      \
		.fan_speed = SETTINGS_DEFAULT_FAN_SPEED,          \
		.fn_brightness = SETTINGS_DEFAULT_FN_NO_CHANGE,   \
		.fn_colortemp = SETTINGS_DEFAULT_FN_NO_CHANGE,    \
		.fn_contrast = SETTINGS_DEFAULT_FN_NO_CHANGE,     \
		.fn_saturation = SETTINGS_DEFAULT_FN_NO_CHANGE,   \
		.fn_exposure = SETTINGS_DEFAULT_FN_NO_CHANGE,     \
		.fn_volume = 0, /* silent, as on the device */    \
	}

static const DesktopSettings defaults = DESKTOP_DEFAULTS;

static DesktopSettings s = DESKTOP_DEFAULTS;
static int initialized = 0; // InitSettings calls not yet matched by QuitSettings
static pthread_mutex_t settings_lock = PTHREAD_MUTEX_INITIALIZER;

static int clampi(int v, int lo, int hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

void InitSettings(void) {
	pthread_mutex_lock(&settings_lock);
	if (initialized++ == 0)
		s = defaults;
	pthread_mutex_unlock(&settings_lock);
}
void InitSettingsNoApply(void) {
	InitSettings();
}
void QuitSettings(void) {
	pthread_mutex_lock(&settings_lock);
	if (initialized > 0)
		initialized--;
	pthread_mutex_unlock(&settings_lock);
}
int InitializedSettings(void) {
	pthread_mutex_lock(&settings_lock);
	int value = initialized > 0;
	pthread_mutex_unlock(&settings_lock);
	return value;
}

// FN (night) mode overrides the display/volume value unless set to "Unchanged"
#define FN_OR(fn, base) ((s.fn_mode && (fn) != SETTINGS_DEFAULT_FN_NO_CHANGE) ? (fn) : (base))

int GetBrightness(void) {
	return FN_OR(s.fn_brightness, s.brightness);
}
int GetColortemp(void) {
	return FN_OR(s.fn_colortemp, s.colortemp);
}
int GetContrast(void) {
	return FN_OR(s.fn_contrast, s.contrast);
}
int GetSaturation(void) {
	return FN_OR(s.fn_saturation, s.saturation);
}
int GetExposure(void) {
	return FN_OR(s.fn_exposure, s.exposure);
}
int GetVolume(void) {
	return FN_OR(s.fn_volume, (s.jack || s.audiosink != AUDIO_SINK_DEFAULT) ? s.headphones : s.speaker);
}
int GetGameVolume(void) {
	return s.game_volume;
}
int GetMusicVolume(void) {
	return s.music_volume;
}

// raw hardware levels: nothing to drive on the desktop
void SetRawBrightness(int value) {
	(void)value;
}
void SetRawColortemp(int value) {
	(void)value;
}
void SetRawContrast(int value) {
	(void)value;
}
void SetRawSaturation(int value) {
	(void)value;
}
void SetRawExposure(int value) {
	(void)value;
}
void SetRawVolume(int value) {
	(void)value;
}

void SetBrightness(int value) {
	if (s.fn_mode && s.fn_brightness != SETTINGS_DEFAULT_FN_NO_CHANGE)
		return;
	s.brightness = clampi(value, 0, 10);
}
int scaleBrightness(int value) {
	return value;
}
void SetColortemp(int value) {
	if (s.fn_mode && s.fn_colortemp != SETTINGS_DEFAULT_FN_NO_CHANGE)
		return;
	s.colortemp = clampi(value, 0, 40);
}
void SetContrast(int value) {
	if (s.fn_mode && s.fn_contrast != SETTINGS_DEFAULT_FN_NO_CHANGE)
		return;
	s.contrast = clampi(value, -4, 5);
}
void SetSaturation(int value) {
	if (s.fn_mode && s.fn_saturation != SETTINGS_DEFAULT_FN_NO_CHANGE)
		return;
	s.saturation = clampi(value, -5, 5);
}
void SetExposure(int value) {
	if (s.fn_mode && s.fn_exposure != SETTINGS_DEFAULT_FN_NO_CHANGE)
		return;
	s.exposure = clampi(value, -4, 5);
}
void SetVolume(int value) {
	if (s.fn_mode && s.fn_volume != SETTINGS_DEFAULT_FN_NO_CHANGE)
		return;
	value = clampi(value, 0, 20);
	pthread_mutex_lock(&settings_lock);
	if (s.jack || s.audiosink != AUDIO_SINK_DEFAULT)
		s.headphones = value;
	else
		s.speaker = value;
	pthread_mutex_unlock(&settings_lock);
}
void SetGameVolume(int value) {
	s.game_volume = clampi(value, 0, 20);
}
void SetMusicVolume(int value) {
	s.music_volume = clampi(value, 0, 20);
}

int GetJack(void) {
	return s.jack;
}
void SetJack(int value) {
	s.jack = value;
}
int GetAudioSink(void) {
	return s.audiosink;
}
void SetAudioSink(int value) {
	s.audiosink = value;
}
int GetFnMode(void) {
	return s.fn_mode;
}
void SetFnMode(int value) {
	s.fn_mode = value;
}
int GetSpeakerMute(void) {
	return s.speaker_mute;
}
void SetSpeakerMute(int value) {
	s.speaker_mute = value;
}
int GetRumble(void) {
	return s.rumble;
}
void SetRumble(int on) {
	s.rumble = on ? 1 : 0;
}
int GetRumbleStrength(void) {
	return s.rumble_strength;
}
void SetRumbleStrength(int level) {
	s.rumble_strength = clampi(level, 0, 2);
}

int GetFanSpeed(void) {
#ifdef PLATFORM_TG5050
	return s.fan_speed;
#else
	return 0;
#endif
}
void SetRawFanSpeed(int value) {
	(void)value;
}
void SetFanSpeed(int value) {
#ifdef PLATFORM_TG5050
	s.fan_speed = value;
#else
	(void)value;
#endif
}

int GetFnBrightness(void) {
	return s.fn_brightness;
}
int GetFnColortemp(void) {
	return s.fn_colortemp;
}
int GetFnContrast(void) {
	return s.fn_contrast;
}
int GetFnSaturation(void) {
	return s.fn_saturation;
}
int GetFnExposure(void) {
	return s.fn_exposure;
}
int GetFnVolume(void) {
	return s.fn_volume;
}
void SetFnBrightness(int value) {
	s.fn_brightness = value;
}
void SetFnColortemp(int value) {
	s.fn_colortemp = value;
}
void SetFnContrast(int value) {
	s.fn_contrast = value;
}
void SetFnSaturation(int value) {
	s.fn_saturation = value;
}
void SetFnExposure(int value) {
	s.fn_exposure = value;
}
void SetFnVolume(int value) {
	s.fn_volume = value;
}
