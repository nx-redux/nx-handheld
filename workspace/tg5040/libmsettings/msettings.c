// tg5040
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <spawn.h>
#include <dlfcn.h>
#include <string.h>
#include <tinyalsa/mixer.h>

#include "msettings.h"

///////////////////////////////////////

// Legacy MinUI settings
typedef struct SettingsV3 {
	int version; // future proofing
	int brightness;
	int headphones;
	int speaker;
	int mute;
	int unused[2];
	int jack;
} SettingsV3;

// First NextUI settings format
typedef struct SettingsV4 {
	int version; // future proofing
	int brightness;
	int colortemperature; // 0-20
	int headphones;
	int speaker;
	int mute;
	int unused[2];
	int jack;
} SettingsV4;

// Second NextUI settings format
typedef struct SettingsV5 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int unused[2]; // for future use
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
} SettingsV5;

// Third NextUI settings format
typedef struct SettingsV6 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int contrast;
	int saturation;
	int exposure;
	int unused[2]; // for future use
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
} SettingsV6;

typedef struct SettingsV7 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int contrast;
	int saturation;
	int exposure;
	int mutedbrightness;
	int mutedcolortemperature;
	int mutedcontrast;
	int mutedsaturation;
	int mutedexposure;
	int unused[2]; // for future use
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
} SettingsV7;

typedef struct SettingsV8 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int contrast;
	int saturation;
	int exposure;
	int toggled_brightness;
	int toggled_colortemperature;
	int toggled_contrast;
	int toggled_saturation;
	int toggled_exposure;
	int toggled_volume;
	int unused[2]; // for future use
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
} SettingsV8;

typedef struct SettingsV9 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int contrast;
	int saturation;
	int exposure;
	int toggled_brightness;
	int toggled_colortemperature;
	int toggled_contrast;
	int toggled_saturation;
	int toggled_exposure;
	int toggled_volume;
	int disable_dpad_on_mute;
	int emulate_joystick_on_mute;
	int turbo_a;
	int turbo_b;
	int turbo_x;
	int turbo_y;
	int turbo_l1;
	int turbo_l2;
	int turbo_r1;
	int turbo_r2;
	int unused[2]; // for future use
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
} SettingsV9;

typedef struct SettingsV10 {
	int version;
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int contrast;
	int saturation;
	int exposure;
	int toggled_brightness;
	int toggled_colortemperature;
	int toggled_contrast;
	int toggled_saturation;
	int toggled_exposure;
	int toggled_volume;
	int disable_dpad_on_mute;
	int emulate_joystick_on_mute;
	int turbo_a;
	int turbo_b;
	int turbo_x;
	int turbo_y;
	int turbo_l1;
	int turbo_l2;
	int turbo_r1;
	int turbo_r2;
	int rumble_off;
	int rumble_strength;
	int jack;
	int audiosink;
} SettingsV10;

typedef struct SettingsV11 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int mute;
	int contrast;
	int saturation;
	int exposure;
	int toggled_brightness;
	int toggled_colortemperature;
	int toggled_contrast;
	int toggled_saturation;
	int toggled_exposure;
	int toggled_volume;
	int disable_dpad_on_mute;
	int emulate_joystick_on_mute;
	int turbo_a;
	int turbo_b;
	int turbo_x;
	int turbo_y;
	int turbo_l1;
	int turbo_l2;
	int turbo_r1;
	int turbo_r2;
	int rumble_off;		 // OSD motor switch, stored inverted so pre-existing files read as ON
	int rumble_strength; // Settings "Vibration strength": 0 Normal (default), 1 Light, 2 Strong
	// Software mixer levels are stored as one-based values so old settings
	// files (where these slots were zeroed unused fields) migrate to defaults.
	int game_volume;
	int music_volume;
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
	int audiosink;
} SettingsV11;

typedef struct SettingsV12 {
	int version; // future proofing
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int fn_mode;
	int contrast;
	int saturation;
	int exposure;
	int fn_brightness;
	int fn_colortemperature;
	int fn_contrast;
	int fn_saturation;
	int fn_exposure;
	int fn_volume;
	// Unused since the FN switch no longer drives input; kept for the file layout.
	int fn_dpad_disabled;
	int fn_dpad_joystick;
	int turbo_a;
	int turbo_b;
	int turbo_x;
	int turbo_y;
	int turbo_l1;
	int turbo_l2;
	int turbo_r1;
	int turbo_r2;
	int rumble_off;		 // OSD motor switch, stored inverted so pre-existing files read as ON
	int rumble_strength; // Settings "Vibration strength": 0 Normal (default), 1 Light, 2 Strong
	// Software mixer levels are stored as one-based values so old settings
	// files (where these slots were zeroed unused fields) migrate to defaults.
	int game_volume;
	int music_volume;
	int speaker_mute; // OSD output mute, silences output only, independent of the FN switch
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
	int audiosink;
} SettingsV12;

// When incrementing SETTINGS_VERSION, update the Settings typedef and add
// backwards compatibility to migrateSettings! Keep all/common/msettings_shm.h
// (the linkless mirror used by osdctl and poweroff_next) in sync too.
#define SETTINGS_VERSION 12
typedef SettingsV12 Settings;
static Settings DefaultSettings = {
	.version = SETTINGS_VERSION,
	.brightness = SETTINGS_DEFAULT_BRIGHTNESS,
	.colortemperature = SETTINGS_DEFAULT_COLORTEMP,
	.headphones = SETTINGS_DEFAULT_HEADPHONE_VOLUME,
	.speaker = SETTINGS_DEFAULT_VOLUME,
	.fn_mode = 0,
	.contrast = SETTINGS_DEFAULT_CONTRAST,
	.saturation = SETTINGS_DEFAULT_SATURATION,
	.exposure = SETTINGS_DEFAULT_EXPOSURE,
	.fn_brightness = SETTINGS_DEFAULT_FN_NO_CHANGE,
	.fn_colortemperature = SETTINGS_DEFAULT_FN_NO_CHANGE,
	.fn_contrast = SETTINGS_DEFAULT_FN_NO_CHANGE,
	.fn_saturation = SETTINGS_DEFAULT_FN_NO_CHANGE,
	.fn_exposure = SETTINGS_DEFAULT_FN_NO_CHANGE,
	.fn_volume = 0, // silent by default
	.fn_dpad_disabled = 0,
	.fn_dpad_joystick = 0,
	.turbo_a = 0,
	.turbo_b = 0,
	.turbo_x = 0,
	.turbo_y = 0,
	.turbo_l1 = 0,
	.turbo_l2 = 0,
	.turbo_r1 = 0,
	.turbo_r2 = 0,
	.game_volume = SETTINGS_DEFAULT_SOFTWARE_VOLUME + 1,
	.music_volume = SETTINGS_DEFAULT_SOFTWARE_VOLUME + 1,
	.speaker_mute = 0,
	.jack = 0,
	.audiosink = AUDIO_SINK_DEFAULT,
};

#define DISP_ATTR_DIR "/sys/class/disp/disp/attr"
// InitSettings runs this in every new process, which must start with the codec at the right level.
#define FN_MODE_REAPPLIES_VOLUME 1
#include "../../all/common/generic_msettings.c"

static void migrateSettings(int fd, int version) {
	if (version == 11) {
		printf("Found settings v11.\n");
		SettingsV11 old;
		if (read(fd, &old, sizeof(SettingsV11)) != sizeof(SettingsV11))
			return;

		settings->brightness = old.brightness;
		settings->colortemperature = old.colortemperature;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->contrast = old.contrast;
		settings->saturation = old.saturation;
		settings->exposure = old.exposure;
		settings->fn_brightness = old.toggled_brightness;
		settings->fn_colortemperature = old.toggled_colortemperature;
		settings->fn_contrast = old.toggled_contrast;
		settings->fn_saturation = old.toggled_saturation;
		settings->fn_exposure = old.toggled_exposure;
		settings->fn_volume = old.toggled_volume;
		settings->fn_dpad_disabled = old.disable_dpad_on_mute;
		settings->fn_dpad_joystick = old.emulate_joystick_on_mute;
		settings->turbo_a = old.turbo_a;
		settings->turbo_b = old.turbo_b;
		settings->turbo_x = old.turbo_x;
		settings->turbo_y = old.turbo_y;
		settings->turbo_l1 = old.turbo_l1;
		settings->turbo_l2 = old.turbo_l2;
		settings->turbo_r1 = old.turbo_r1;
		settings->turbo_r2 = old.turbo_r2;
		settings->rumble_off = old.rumble_off;
		settings->rumble_strength = old.rumble_strength;
		settings->game_volume = old.game_volume;
		settings->music_volume = old.music_volume;
		settings->jack = old.jack;
		settings->audiosink = old.audiosink;
		// speaker_mute is new in v12; leave it at the default 0
	} else if (version == 10) {
		printf("Found settings v10.\n");
		SettingsV10 old;
		if (read(fd, &old, sizeof(SettingsV10)) != sizeof(SettingsV10))
			return;

		settings->brightness = old.brightness;
		settings->colortemperature = old.colortemperature;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->contrast = old.contrast;
		settings->saturation = old.saturation;
		settings->exposure = old.exposure;
		settings->fn_brightness = old.toggled_brightness;
		settings->fn_colortemperature = old.toggled_colortemperature;
		settings->fn_contrast = old.toggled_contrast;
		settings->fn_saturation = old.toggled_saturation;
		settings->fn_exposure = old.toggled_exposure;
		settings->fn_volume = old.toggled_volume;
		settings->fn_dpad_disabled = old.disable_dpad_on_mute;
		settings->fn_dpad_joystick = old.emulate_joystick_on_mute;
		settings->turbo_a = old.turbo_a;
		settings->turbo_b = old.turbo_b;
		settings->turbo_x = old.turbo_x;
		settings->turbo_y = old.turbo_y;
		settings->turbo_l1 = old.turbo_l1;
		settings->turbo_l2 = old.turbo_l2;
		settings->turbo_r1 = old.turbo_r1;
		settings->turbo_r2 = old.turbo_r2;
		settings->rumble_off = old.rumble_off;
		settings->rumble_strength = old.rumble_strength;
		settings->jack = old.jack;
		settings->audiosink = old.audiosink;
	} else if (version == 9) {
		printf("Found settings v9.\n");
		SettingsV9 old;
		if (read(fd, &old, sizeof(SettingsV9)) != sizeof(SettingsV9))
			return;

		settings->fn_dpad_disabled = old.disable_dpad_on_mute;
		settings->fn_dpad_joystick = old.emulate_joystick_on_mute;
		settings->turbo_a = old.turbo_a;
		settings->turbo_b = old.turbo_b;
		settings->turbo_x = old.turbo_x;
		settings->turbo_y = old.turbo_y;
		settings->turbo_l1 = old.turbo_l1;
		settings->turbo_l2 = old.turbo_l2;
		settings->turbo_r1 = old.turbo_r1;
		settings->turbo_r2 = old.turbo_r2;

		settings->fn_volume = old.toggled_volume;

		settings->fn_brightness = old.toggled_brightness;
		settings->fn_colortemperature = old.toggled_colortemperature;
		settings->fn_contrast = old.toggled_contrast;
		settings->fn_exposure = old.toggled_exposure;
		settings->fn_saturation = old.toggled_saturation;

		settings->saturation = old.saturation;
		settings->contrast = old.contrast;
		settings->exposure = old.exposure;

		settings->colortemperature = old.colortemperature;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else if (version == 8) {
		printf("Found settings v8.\n");
		SettingsV8 old;
		if (read(fd, &old, sizeof(SettingsV8)) != sizeof(SettingsV8))
			return;

		settings->fn_volume = old.toggled_volume;

		settings->fn_brightness = old.toggled_brightness;
		settings->fn_colortemperature = old.toggled_colortemperature;
		settings->fn_contrast = old.toggled_contrast;
		settings->fn_exposure = old.toggled_exposure;
		settings->fn_saturation = old.toggled_saturation;

		settings->saturation = old.saturation;
		settings->contrast = old.contrast;
		settings->exposure = old.exposure;

		settings->colortemperature = old.colortemperature;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else if (version == 7) {
		printf("Found settings v7.\n");
		SettingsV7 old;
		if (read(fd, &old, sizeof(SettingsV7)) != sizeof(SettingsV7))
			return;

		// muted* -> toggled*
		settings->fn_brightness = old.mutedbrightness;
		settings->fn_colortemperature = old.mutedcolortemperature;
		settings->fn_contrast = old.mutedcontrast;
		settings->fn_exposure = old.mutedexposure;
		settings->fn_saturation = old.mutedsaturation;

		settings->saturation = old.saturation;
		settings->contrast = old.contrast;
		settings->exposure = old.exposure;

		settings->colortemperature = old.colortemperature;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else if (version == 6) {
		printf("Found settings v6.\n");
		SettingsV6 old;
		if (read(fd, &old, sizeof(SettingsV6)) != sizeof(SettingsV6))
			return;

		settings->saturation = old.saturation;
		settings->contrast = old.contrast;
		settings->exposure = old.exposure;

		settings->colortemperature = old.colortemperature;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else if (version == 5) {
		printf("Found settings v5.\n");
		SettingsV5 old;
		if (read(fd, &old, sizeof(SettingsV5)) != sizeof(SettingsV5))
			return;

		settings->colortemperature = old.colortemperature;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else if (version == 4) {
		printf("Found settings v4.\n");
		SettingsV4 old;
		if (read(fd, &old, sizeof(SettingsV4)) != sizeof(SettingsV4))
			return;

		// colortemp was 0-20 here
		settings->colortemperature = old.colortemperature * 2;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else if (version == 3) {
		printf("Found settings v3.\n");
		SettingsV3 old;
		if (read(fd, &old, sizeof(SettingsV3)) != sizeof(SettingsV3))
			return;

		settings->brightness = old.brightness;
		settings->headphones = old.headphones;
		settings->speaker = old.speaker;
		settings->fn_mode = old.mute;
		settings->jack = old.jack;
	} else {
		printf("Found unsupported settings version: %i.\n", version);
	}
}

// Routing defaults asserted on every app start. Raw controls through tinyalsa: the same
// through amixer is three process spawns, ~0.1s of every app switch.
static void setMixerDefaults(void) {
	struct mixer* mixer = mixer_open(codecCardNumber());
	if (!mixer)
		return;
	static const struct {
		const char* name;
		int value;
	} values[] = {
		{"Headphone Volume", 0},
		// Not "digital volume": it counts attenuation, so 0 is full scale, and
		// InitSettings runs this in every new process (nextui after an app
		// exits, each game). With background music playing that blip was an
		// audible pop until SetFnMode re-applied the volume a moment later.
	};
	for (unsigned int i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
		struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, values[i].name);
		if (!ctl)
			continue;
		unsigned int n = mixer_ctl_get_num_values(ctl);
		for (unsigned int j = 0; j < n; j++)
			mixer_ctl_set_value(ctl, j, values[i].value);
	}
	struct mixer_ctl* swap = mixer_get_ctl_by_name(mixer, "DAC Swap");
	if (swap)
		mixer_ctl_set_enum_by_string(swap, "Off");
	mixer_close(mixer);
}

static void setCodecVolume(int val) {
	// Speaker path: find internal codec card dynamically (card number varies)
	struct mixer* mixer = mixer_open(codecCardNumber());
	if (!mixer) {
		printf("Failed to open mixer\n");
		fflush(stdout);
		return;
	}

	// 'digital volume' counts attenuation at 1.16dB per raw step (opposite
	// of its TLV metadata), so a
	// linear percent mapping parks 50% at ~-37dB — inaudible on the speaker.
	// Taper: dB = 36.4*log10(val/100) - 4.6, i.e. 50% ≈ -15dB; the top is
	// held 4.6dB under full scale — the speaker amp audibly distorts when
	// the DAC runs at 0dB. Below 40% it bends down a further
	// 13.8*((40-val)/35)^2 dB so the first step (5%) lands at ~-66dB
	// instead of a loud -52dB.
	static const unsigned char DIGITAL_ATT_TAPER[101] = {
		63, 63, 63, 63, 60, 57, 54, 51, 48, 46, 44, 42, 40, 39, 37, 36,
		35, 33, 32, 31, 30, 29, 28, 27, 26, 25, 24, 23, 23, 22, 21, 21,
		20, 20, 19, 19, 18, 18, 17, 17, 16, 16, 16, 15, 15, 15, 15, 14,
		14, 14, 13, 13, 13, 13, 12, 12, 12, 12, 11, 11, 11, 11, 10, 10,
		10, 10, 10, 9, 9, 9, 9, 9, 8, 8, 8, 8, 8, 8, 7, 7,
		7, 7, 7, 7, 6, 6, 6, 6, 6, 6, 5, 5, 5, 5, 5, 5,
		5, 4, 4, 4, 4};
	struct mixer_ctl* digital = mixer_get_ctl_by_name(mixer, "digital volume");
	if (digital) {
		int v = val < 0 ? 0 : (val > 100 ? 100 : val);
		mixer_ctl_set_value(digital, 0, DIGITAL_ATT_TAPER[v]);
	}

	// Digital volume does not quite go to 0, so also mute the DAC volume
	struct mixer_ctl* dac = mixer_get_ctl_by_name(mixer, "DAC volume");
	if (dac) {
		int dac_val = (val == 0 ? 0 : 160);
		unsigned int num_values = mixer_ctl_get_num_values(dac);
		for (unsigned int i = 0; i < num_values; i++)
			mixer_ctl_set_value(dac, i, dac_val);
	}
	mixer_close(mixer);

	// Really, actually, finally turn the speaker off - including the hissing
	putInt("/sys/class/speaker/mute", val == 0 ? 1 : 0);
}

// Not in msettings.h: the FN switch drives neither turbo nor the D-pad. Kept only
// as targets of the compatibility aliases at the bottom of generic_msettings.c.
int GetFnDpadDisabled(void) {
	return settings->fn_dpad_disabled;
}
int GetFnDpadJoystick(void) {
	return settings->fn_dpad_joystick;
}
void SetFnDpadDisabled(int value) {
	settings->fn_dpad_disabled = value;
	SaveSettings();
}
void SetFnDpadJoystick(int value) {
	settings->fn_dpad_joystick = value;
	SaveSettings();
}

///////// Platform specific scaling

int scaleBrightness(int value) {
	// the Brick Pro's panel takes the same curve as the Brick's
	static const int brick[] = {1, 8, 16, 32, 48, 72, 96, 128, 160, 192, 255};
	static const int other[] = {4, 6, 10, 16, 32, 48, 64, 96, 128, 192, 255};
	value = clampInt(value, 0, 10);
	char* device = getenv("DEVICE");
	int brick_panel = exactMatch("brick", device) || exactMatch("brickpro", device);
	return brick_panel ? brick[value] : other[value];
}

///////// Platform specific, unscaled accessors

#define DISP_LCD_SET_BRIGHTNESS 0x102
void SetRawBrightness(int val) { // 0 - 255
	printf("SetRawBrightness(%i)\n", val);
	fflush(stdout);

	int fd = open("/dev/disp", O_RDWR);
	if (fd >= 0) {
		unsigned long param[4] = {0, val, 0, 0};
		ioctl(fd, DISP_LCD_SET_BRIGHTNESS, &param);
		close(fd);
	}
}

static void applyPlatformSettings(void) {}
