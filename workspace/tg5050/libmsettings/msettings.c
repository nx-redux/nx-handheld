// tg5050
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
#include <dirent.h>
#include <tinyalsa/mixer.h>

#include "msettings.h"

///////////////////////////////////////

typedef struct SettingsV1 {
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
	int fanSpeed;
} SettingsV1;

typedef struct SettingsV2 {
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
	int game_volume;
	int music_volume;
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
	int audiosink;
	int fanSpeed; // 0-100, -1..-3 for auto
} SettingsV2;

typedef struct SettingsV3 {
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
	int game_volume;
	int music_volume;
	int speaker_mute; // OSD output mute, silences output only, independent of the FN switch
	// NOTE: doesn't really need to be persisted but still needs to be shared
	int jack;
	int audiosink;
	int fanSpeed; // 0-100, -1..-3 for auto
} SettingsV3;

// When incrementing SETTINGS_VERSION, update the Settings typedef and add
// backwards compatibility to migrateSettings!
// Keep all/common/msettings_shm.h (linkless mirror for osdctl/poweroff_next) in sync.
#define SETTINGS_VERSION 3
typedef SettingsV3 Settings;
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
	.turbo_a = 0,
	.turbo_b = 0,
	.turbo_x = 0,
	.turbo_y = 0,
	.turbo_l1 = 0,
	.turbo_l2 = 0,
	.turbo_r1 = 0,
	.turbo_r2 = 0,
	.jack = 0,
	.audiosink = AUDIO_SINK_DEFAULT,
	.fanSpeed = SETTINGS_DEFAULT_FAN_SPEED,
	.game_volume = SETTINGS_DEFAULT_SOFTWARE_VOLUME + 1,
	.music_volume = SETTINGS_DEFAULT_SOFTWARE_VOLUME + 1,
	.speaker_mute = 0,
};

#define DISP_ATTR_DIR "/sys/devices/virtual/disp/disp/attr"
#define FN_MODE_REAPPLIES_VOLUME 0
#include "../../all/common/generic_msettings.c"

static void migrateSettings(int fd, int version) {
	if (version == 2) {
		printf("Found settings v2.\n");
		SettingsV2 old;
		if (read(fd, &old, sizeof(SettingsV2)) != sizeof(SettingsV2))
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
		settings->fanSpeed = old.fanSpeed;
		// speaker_mute is new in v3; leave it at the default 0
	} else if (version == 1) {
		printf("Found settings v1.\n");
		SettingsV1 old;
		if (read(fd, &old, sizeof(SettingsV1)) != sizeof(SettingsV1))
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
		settings->fanSpeed = old.fanSpeed;
	} else {
		printf("Found unsupported settings version: %i.\n", version);
	}
}

// Routing defaults asserted on every app start. Raw controls through tinyalsa: the same
// through amixer is six process spawns, ~0.3s of every app switch.
static void setMixerDefaults(void) {
	struct mixer* mixer = mixer_open(codecCardNumber());
	if (!mixer)
		return;
	static const struct {
		const char* name;
		int value;
	} values[] = {
		{"SPK Switch", 1},
		{"HPOUT Switch", 1},
		{"LINEOUTL Switch", 1},
		{"LINEOUTR Switch", 1},
		// driver default is 19 (-18dB) and our boot path skips stock's
		// runtrimui-original.sh which raises it; the speaker amp is fed from
		// LINEOUT, so anything below max leaves it audibly quiet
		{"LINEOUT Gain", 31},
	};
	for (unsigned int i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
		struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, values[i].name);
		if (!ctl)
			continue;
		unsigned int n = mixer_ctl_get_num_values(ctl);
		for (unsigned int j = 0; j < n; j++)
			mixer_ctl_set_value(ctl, j, values[i].value);
	}
	struct mixer_ctl* swap = mixer_get_ctl_by_name(mixer, "DACL DACR Swap");
	if (swap)
		mixer_ctl_set_enum_by_string(swap, "On");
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

	// 'DAC Volume' raw steps are 1.16dB each from -74.24dB, so a linear
	// percent mapping parks 50% at ~-38dB — inaudible on the speaker.
	// Taper: dB = 36.4*log10(val/100) - 4.6, i.e. 50% ≈ -15dB; the top is
	// held 4.6dB under full scale — the speaker amp audibly distorts when
	// the DAC runs at 0dB. Below 40% it bends down a further
	// 13.8*((40-val)/35)^2 dB so the first step (5%) lands at ~-66dB
	// instead of a loud -52dB.
	static const unsigned char DAC_TAPER[101] = {
		0, 0, 0, 0, 4, 7, 10, 13, 16, 18, 20, 22, 24, 25, 27, 28,
		29, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 41, 42, 43, 43,
		44, 44, 45, 45, 46, 46, 47, 47, 48, 48, 48, 49, 49, 49, 49, 50,
		50, 50, 51, 51, 51, 51, 52, 52, 52, 52, 53, 53, 53, 53, 54, 54,
		54, 54, 54, 55, 55, 55, 55, 55, 56, 56, 56, 56, 56, 56, 57, 57,
		57, 57, 57, 57, 58, 58, 58, 58, 58, 58, 59, 59, 59, 59, 59, 59,
		59, 60, 60, 60, 60};
	struct mixer_ctl* digital = mixer_get_ctl_by_name(mixer, "DAC Volume");
	if (digital) {
		int v = val < 0 ? 0 : (val > 100 ? 100 : val);
		mixer_ctl_set_value(digital, 0, DAC_TAPER[v]);
	}

	mixer_close(mixer);

	// The speaker amp mute pin is owned by audiomon's spk_guard, which also
	// mutes the amp at volume 0 (hiss); libmsettings drives DAC Volume only.
}

// Not in msettings.h: the FN switch drives neither turbo nor the D-pad. Kept only
// as targets of the compatibility aliases at the bottom of generic_msettings.c.
int GetFnDpadDisabled(void) {
	return 0;
}
int GetFnDpadJoystick(void) {
	return 0;
}
void SetFnDpadDisabled(int value) {
	//
}
void SetFnDpadJoystick(int value) {
	//
}

///////// Platform specific scaling

int scaleBrightness(int value) {
	if (value <= 0)
		return 10;
	if (value >= 10)
		return 220;
	return 10 + 21 * value;
}

int scaleFanSpeed(int value) {
	if (value < -3)
		return -2; // auto medium
	if (value > 100)
		return 100;

	// Mapping is done in fan control daemon, pass on percentage
	return value;
}

///////// Platform specific, unscaled accessors

void SetRawBrightness(int val) { // 0 - 255 - stock clamps to 10-220
	printf("SetRawBrightness(%i)\n", val);
	fflush(stdout);

	FILE* fd = fopen("/sys/class/backlight/backlight0/brightness", "w");
	if (fd) {
		fprintf(fd, "%i", val);
		fclose(fd);
	}
}

#define FAN_SPEED_CONTROL "/mnt/SDCARD/.system/bin/fancontrol"
#define FAN_LOCK_FILE "/var/run/fan-control.lock"
#define FAN_MODE_FILE "/tmp/nx_fan_mode" // the mode SetRawFanSpeed last started fancontrol with

// A fancontrol process is alive (it is a shell script: its comm is its name)
static int fanControlRunning(void) {
	DIR* dir = opendir("/proc");
	if (!dir)
		return 0;
	int found = 0;
	struct dirent* entry;
	while (!found && (entry = readdir(dir))) {
		if (entry->d_name[0] < '0' || entry->d_name[0] > '9')
			continue;
		char path[64], comm[32] = {0};
		snprintf(path, sizeof(path), "/proc/%s/comm", entry->d_name);
		int fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		int n = read(fd, comm, sizeof(comm) - 1);
		close(fd);
		found = n > 0 && strncmp(comm, "fancontrol\n", 11) == 0;
	}
	closedir(dir);
	return found;
}
// -100 (never matches a mode) when no mode was recorded this boot
static int appliedFanMode(void) {
	char buf[16] = {0};
	int fd = open(FAN_MODE_FILE, O_RDONLY);
	if (fd < 0)
		return -100;
	int n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	return n > 0 ? atoi(buf) : -100;
}

void SetRawFanSpeed(int val) { // 0-100 %, -1/-2/-3 auto quiet/normal/performance
	printf("SetRawFanSpeed(%i)\n", val);
	fflush(stdout);

	int mode_fd = open(FAN_MODE_FILE, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	if (mode_fd >= 0) {
		char buf[16];
		int n = snprintf(buf, sizeof(buf), "%d", val);
		write(mode_fd, buf, n);
		close(mode_fd);
	}

	// Kill any existing fancontrol process and wait for it to exit
	system("killall fancontrol 2>/dev/null");
	usleep(100000); // 100ms - give time for process to clean up

	// Clean up stale lock file just in case
	unlink(FAN_LOCK_FILE);

	if (val == -1) { // auto quiet
		system(FAN_SPEED_CONTROL " quiet &");
	} else if (val == -2) { // auto normal
		system(FAN_SPEED_CONTROL " normal &");
	} else if (val == -3) { // auto performance
		system(FAN_SPEED_CONTROL " performance &");
	} else if (val >= 0 && val <= 100) { // manual percentage
		char cmd[128];
		snprintf(cmd, sizeof(cmd), "%s %d &", FAN_SPEED_CONTROL, val);
		system(cmd);
	} else {
		// let fan control figure out a valid default behavior
		system(FAN_SPEED_CONTROL " &");
		return;
	}
}

int GetFanSpeed(void) {
	return settings->fanSpeed;
}
void SetFanSpeed(int value) {
	settings->fanSpeed = value;
	SetRawFanSpeed(scaleFanSpeed(value));
	SaveSettings();
}

static void applyPlatformSettings(void) {
	// Restarting the fan controller costs ~160 ms (a 100 ms wait and two shells):
	// only when it is not already running the mode the settings ask for
	int fan_mode = scaleFanSpeed(settings->fanSpeed);
	if (!fanControlRunning() || appliedFanMode() != fan_mode)
		SetRawFanSpeed(fan_mode);
}
