#define _GNU_SOURCE
// tg5040
#include <stdio.h>
#include <stdlib.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <errno.h>
#include <assert.h>
#include <sched.h>
#include <string.h>
#include <sys/syscall.h>

#include <msettings.h>

#include "defines.h"
#include "platform.h"
#include "api.h"
#include "config.h"
#include "utils.h"
#include "uci_config.h"

#include <time.h>
#include <pthread.h>

#include <dirent.h>

int is_brick = 0;
int is_brickpro = 0;

#include "generic_platform.c"

void PLAT_initPlatform(void) {
	char* device = getenv("DEVICE");
	is_brick = exactMatch("brick", device);
	is_brickpro = exactMatch("brickpro", device);
}

void PLAT_initInput(void) {
	PLAT_initPlatform();
	// SDL's udev enumeration took ~100 ms of every app launch; its fallback
	// scans /dev/input itself (~30 ms) and watches it with inotify for
	// hotplugged controllers. Env only: SDL reads no hint for it.
	setenv("SDL_JOYSTICK_DISABLE_UDEV", "1", 0);
	initJoysticks();
}

void PLAT_getCPUSpeed() {
	perf.cpu_speed = getInt("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") / 1000;
}

void PLAT_getGPUTemp() {
	perf.gpu_temp = getInt("/sys/devices/virtual/thermal/thermal_zone2/temp") / 1000;
}

void PLAT_getGPUSpeed() {
	perf.gpu_speed = 660; // MHz
}

void PLAT_enableBacklight(int enable) {
	if (enable) {
		if (is_brick || is_brickpro)
			SetRawBrightness(8);
		SetBrightness(GetBrightness());
	} else {
		SetRawBrightness(0);
	}
}

///////////////////////////////

#define CPU_FREQ_MIN 408000
#define CPU_FREQ_MAX 2000000
// Governor used by the full/"Auto" ranges: change it only if a scripts/bench sweep
// shows another governor holds full speed at a lower average clock. The launcher's
// boot phase (PLAT_setCPUSpeedAuto) deliberately stays on schedutil.
#define CPU_AUTO_GOVERNOR "schedutil"

void PLAT_setCPUSpeed(int speed) {
	setGovernor("schedutil");
	switch (speed) {
	case CPU_SPEED_MENU:
		// Launcher / in-game menu: schedutil idles at 408 and ramps only while
		// navigating. 600 (the table's second step) left a ~15ms UI frame just
		// over the 16.6ms vblank and made boot-time daemons visibly steal frames;
		// 1008 stays on the low-voltage plateau of the A53 table (408 600 816
		// 1008 | 1200 1416 1608 1800 2000).
		setFreqRange(CPU_FREQ_MIN, 1008000);
		break;
	case CPU_SPEED_MENU_IDLE:
		// No input for a few seconds (nextui/cpu_policy.h). schedutil parks at
		// the cap when idle, so this IS the idle operating point; 600 keeps
		// the marquee/thumbnail loaders usable (~31ms frames) at
		// the lower voltage.
		setFreqRange(CPU_FREQ_MIN, 600000);
		break;
	case CPU_SPEED_POWERSAVE:
		setFreqRange(1200000, 1200000);
		break;
	case CPU_SPEED_NORMAL:
		setFreqRange(1608000, 1608000);
		break;
	case CPU_SPEED_PERFORMANCE:
		setFreqRange(CPU_FREQ_MAX, CPU_FREQ_MAX);
		break;
	}
}

void PLAT_setCPUSpeedAuto(void) {
	setGovernor("schedutil");
	setFreqRange(CPU_FREQ_MIN, CPU_FREQ_MAX);
}

void PLAT_setCPUSpeedRange(int min_khz, int max_khz) {
	setGovernor(CPU_AUTO_GOVERNOR);
	setFreqRange(min_khz, max_khz); // min, then max, then min (see setFreqRange)
}

// tg5040: FAST = cpu3 alone, SLOW = cpu0-2 (isolation, not a cluster split).
static void coreSetMask(int set, cpu_set_t* mask) {
	CPU_ZERO(mask);
	if (set == CPU_SET_SLOW) {
		CPU_SET(0, mask);
		CPU_SET(1, mask);
		CPU_SET(2, mask);
		return;
	}
	CPU_SET(3, mask);
}

#define MAX_STRENGTH 0xFFFF
#define MIN_VOLTAGE RUMBLE_MIN_VOLTAGE
#define MAX_VOLTAGE (is_brickpro ? RUMBLE_MAX_VOLTAGE_BRICKPRO : RUMBLE_MAX_VOLTAGE)

void PLAT_setRumble(int strength) {
	int voltage = MAX_VOLTAGE;

	if (strength > 0 && strength < MAX_STRENGTH) {
		voltage = MIN_VOLTAGE + (int)(strength * ((long long)(MAX_VOLTAGE - MIN_VOLTAGE) / MAX_STRENGTH));
		putInt(RUMBLE_VOLTAGE_PATH, voltage);
	} else {
		putInt(RUMBLE_VOLTAGE_PATH, MAX_VOLTAGE);
	}

	putInt(RUMBLE_PATH, (strength) ? 1 : 0);
}

void PLAT_overrideMute(int mute) {
	putInt("/sys/class/speaker/mute", mute);
}

char* PLAT_getModel(void) {
	char* model = getenv("TRIMUI_MODEL");
	if (model)
		return model;
	return "Trimui Smart Pro";
}

// Zone display name paired with the sysfs node suffix it drives
// (/sys/class/led_anim/*_<filename>). Every other default is identical, so the
// tables only carry what actually differs between models.
typedef struct {
	const char* name;
	const char* filename;
} LedZone;

static const LedZone led_zones_brick[] = {
	{"FN 1 key", "f1"},
	{"FN 2 key", "f2"},
	{"Topbar", "m"},
	{"L/R triggers", "lr"},
};
static const LedZone led_zones_brickpro[] = {
	{"FN 1 key", "f1"},
	{"FN 2 key", "f2"},
	{"Topbar", "m"},
	{"Joysticks", "lr"},
	{"L/R triggers", "rear"},
};
static const LedZone led_zones_smartpro[] = {
	{"Joystick L", "l"},
	{"Joystick R", "r"},
	{"Logo", "m"},
};

static const LedZone* PLAT_getLedZones(int* count) {
	if (is_brickpro) {
		*count = sizeof(led_zones_brickpro) / sizeof(led_zones_brickpro[0]);
		return led_zones_brickpro;
	}
	if (is_brick) {
		*count = sizeof(led_zones_brick) / sizeof(led_zones_brick[0]);
		return led_zones_brick;
	}
	*count = sizeof(led_zones_smartpro) / sizeof(led_zones_smartpro[0]);
	return led_zones_smartpro;
}

int PLAT_getLedCount(void) {
	// callable before GFX_init (which is what normally sets the model flags)
	PLAT_initPlatform();

	int count = 0;
	PLAT_getLedZones(&count);
	return count;
}

void PLAT_initDefaultLeds() {
	PLAT_initPlatform();

	int count = 0;
	const LedZone* zones = PLAT_getLedZones(&count);
	for (int i = 0; i < count; i++) {
		lightsDefault[i] = (LightSettings){
			"",
			"",
			4,
			1000,
			5,
			0xFFFFFF,
			0xFFFFFF,
			0,
			{},
			1,
			0,
			0};
		strncpy(lightsDefault[i].name, zones[i].name, sizeof(lightsDefault[i].name) - 1);
		strncpy(lightsDefault[i].filename, zones[i].filename, sizeof(lightsDefault[i].filename) - 1);
	}
}
void PLAT_initLeds(LightSettings* lights) {
	PLAT_initDefaultLeds();
	const char* settings_file = "ledsettings.txt";
	if (is_brickpro)
		settings_file = "ledsettings_brickpro.txt";
	else if (is_brick)
		settings_file = "ledsettings_brick.txt";
	loadLedSettings(lights, settings_file);
}

// Brick/Brick Pro have per-zone brightness nodes; the Smart Pro has a single
// global one. f1 and f2 share max_scale_f1f2, which is why f2 writes are skipped.
// The generic suffix covers max_scale_lr (Brick triggers / Brick Pro joysticks)
// and max_scale_rear (Brick Pro triggers).
#define LED_PATH_GLOBAL "/sys/class/led_anim/max_scale"

static void PLAT_getLedBrightnessPath(LightSettings* led, char* filepath, size_t size) {
	if (is_brick || is_brickpro) {
		if (strcmp(led->filename, "m") == 0) {
			snprintf(filepath, size, LED_PATH_GLOBAL);
		} else if (strcmp(led->filename, "f1") == 0) {
			snprintf(filepath, size, "/sys/class/led_anim/max_scale_f1f2");
		} else {
			snprintf(filepath, size, "/sys/class/led_anim/max_scale_%s", led->filename);
		}
	} else {
		snprintf(filepath, size, LED_PATH_GLOBAL);
	}
}

static void PLAT_writeLedBrightness(LightSettings* led, int value) {
	if (strcmp(led->filename, "f2") == 0)
		return; // f2 shares f1's node, nothing of its own to write

	char filepath[256];
	PLAT_getLedBrightnessPath(led, filepath, sizeof(filepath));

	FILE* file = fopen(filepath, "w");
	if (file != NULL) {
		fprintf(file, "%i\n", value);
		fclose(file);
	}
}

void PLAT_setLedInbrightness(LightSettings* led) {
	PLAT_writeLedBrightness(led, led->inbrightness);
}
void PLAT_setLedBrightness(LightSettings* led) {
	PLAT_writeLedBrightness(led, led->brightness);
}

//////////////////////////////////////////////

bool PLAT_canDpadJoystick(void) {
	return is_brick;
}

//////////////////////////////////////////////

// Every app calls this at launch, but only choosing or changing a zone needs the list: those load it themselves.
void PLAT_initTimezones() {}

void PLAT_getTimezones(char timezones[MAX_TIMEZONES][MAX_TZ_LENGTH], int* tz_count) {
	load_timezones();
	if (cached_tz_count == -1) {
		*tz_count = 0;
		return;
	}

	memcpy(timezones, cached_timezones, sizeof(cached_timezones));
	*tz_count = cached_tz_count;
}

char* PLAT_getCurrentTimezone() {
	char* output = (char*)malloc(256);
	if (!output)
		return NULL;

	// Read at every app launch, so without a shell and a uci process. A change not committed yet is only in uci's
	// delta file: uci itself answers then, and for anything the file doesn't show plainly.
	struct stat delta;
	if (stat("/tmp/.uci/system", &delta) != 0 || delta.st_size == 0) {
		FILE* file = fopen("/etc/config/system", "r");
		if (file) {
			bool found = UCI_firstOption(file, "system", "zonename", output, 256);
			fclose(file);
			if (found)
				return output;
		}
	}

	FILE* fp = popen("uci get system.@system[0].zonename", "r");
	if (!fp) {
		free(output);
		return NULL;
	}
	char* line = fgets(output, 256, fp);
	pclose(fp);
	if (!line) {
		free(output);
		return NULL;
	}
	trimTrailingNewlines(output);
	if (output[0] == '\0') {
		free(output);
		return NULL;
	}

	return output;
}

void PLAT_setCurrentTimezone(const char* tz) {
	load_timezones();
	if (cached_tz_count == -1)
		return;

	if (!tz || strlen(tz) == 0) {
		LOG_warn("Error: Invalid timezone string.\n");
		return;
	}

	// Only a zone from zone.tab may reach the uci shell command below.
	int tz_index = -1;
	for (int i = 0; i < cached_tz_count; i++) {
		if (strcmp(cached_timezones[i], tz) == 0) {
			tz_index = i;
			break;
		}
	}

	if (tz_index == -1) {
		LOG_warn("Error: Timezone %s not found in cached list.\n", tz);
		return;
	}

	// This makes it permanent
	char* zonename = (char*)malloc(256);
	if (!zonename)
		return;
	snprintf(zonename, 256, "uci set system.@system[0].zonename=\"%s\"", tz);
	system(zonename);
	system("uci del -q system.@system[0].timezone");
	system("uci commit system");
	free(zonename);

	// This fixes the timezone until the next reboot
	char* tz_path = (char*)malloc(256);
	if (!tz_path) {
		return;
	}
	snprintf(tz_path, 256, ZONE_PATH "/%s", tz);
	// replace existing symlink
	if (unlink("/tmp/localtime") == -1) {
		LOG_error("Failed to remove existing symlink: %s\n", strerror(errno));
	}
	if (symlink(tz_path, "/tmp/localtime") == -1) {
		LOG_error("Failed to set timezone: %s\n", strerror(errno));
	}
	free(tz_path);

	// apply timezone to kernel
	system("date -k");
}

bool PLAT_getNetworkTimeSync(void) {
	char output[256] = {0};
	FILE* fp = popen("uci -q get system.ntp.enabled || uci -q get system.ntp.enable", "r");
	if (!fp)
		return false;
	fgets(output, sizeof(output), fp);
	pclose(fp);
	return (output[0] == '1');
}

void PLAT_setNetworkTimeSync(bool on) {
	// OpenWrt's procd service is /etc/init.d/sysntpd (S98sysntpd), which reads
	// system.ntp.enabled (with a 'd'). Calling /etc/init.d/ntpd only signals the
	// child process and procd immediately respawns it. Keep both enable/enabled
	// in sync and replace the stock hardcoded regional servers when enabling.
	if (on) {
		system("uci -q del_list system.ntp.server='ntp5.aliyun.com'; "
			   "uci -q del_list system.ntp.server='0.cn.pool.ntp.org'; "
			   "uci -q del_list system.ntp.server='time.cloudflare.com'; "
			   "uci -q add_list system.ntp.server='time.cloudflare.com'; "
			   "uci set system.ntp.enabled=1; uci set system.ntp.enable=1; "
			   "uci commit system; /etc/init.d/sysntpd reload 2>/dev/null || /etc/init.d/sysntpd start 2>/dev/null");
	} else {
		system("uci set system.ntp.enabled=0; uci set system.ntp.enable=0; "
			   "uci commit system; /etc/init.d/sysntpd stop 2>/dev/null; /etc/init.d/ntpd stop 2>/dev/null");
	}
}

/////////////////////////

#include "generic_video.c"

/////////////////////////

#define WIFI_SOCK_DIR "/etc/wifi/sockets"
#include "generic_wifi.c"

/////////////////////////

#include "generic_bt.c"
