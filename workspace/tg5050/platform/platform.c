#define _GNU_SOURCE
// tg5050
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
#include "gpu_governor_hold.h"
#include "platform_internal.h"

#include <time.h>
#include <pthread.h>

#include <dirent.h>

///////////////////////////////

// Games run on the big cluster, except in paks that take cpu4 offline (its cpufreq folder goes with it)
static int bigCoreOnline(void) {
	return getInt("/sys/devices/system/cpu/cpu4/online") == 1;
}

void PLAT_getCPUSpeed() {
	perf.cpu_speed = getInt(bigCoreOnline() ? "/sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq"
											: "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") /
					 1000;
}

// zone 0: little cluster, 1: big cluster, 2: GPU
void PLAT_getCPUTemp() {
	perf.cpu_temp = getInt(bigCoreOnline() ? "/sys/devices/virtual/thermal/thermal_zone1/temp"
										   : "/sys/devices/virtual/thermal/thermal_zone0/temp") /
					1000;
}

void PLAT_getGPUTemp() {
	perf.gpu_temp = getInt("/sys/devices/virtual/thermal/thermal_zone2/temp") / 1000;
}

void PLAT_getGPUSpeed() {
	perf.gpu_speed = getInt("/sys/devices/platform/soc@3000000/1800000.gpu/devfreq/1800000.gpu/cur_freq") / 1000000;
}

void PLAT_getGPUUsage() {
	char buffer[256];
	buffer[0] = '\0';
	getFile("/sys/devices/platform/soc@3000000/1800000.gpu/sunxi_gpu/sunxi_gpu_freq", buffer, sizeof(buffer));

	// the usage is the first number followed by '%'
	char* ptr = buffer;
	while (*ptr) {
		if (*ptr >= '0' && *ptr <= '9') {
			char* start = ptr;
			while (*ptr >= '0' && *ptr <= '9') {
				ptr++;
			}
			if (*ptr == '%') {
				*ptr = '\0';
				perf.gpu_usage = (double)atoi(start);
				return;
			}
		} else {
			ptr++;
		}
	}

	perf.gpu_usage = 0.0;
}

void PLAT_enableBacklight(int enable) {
	if (enable) {
		SetBrightness(GetBrightness());
	} else {
		SetRawBrightness(0);
	}
}

///////////////////////////////

void PLAT_pinToCores(int core_type) {
	cpu_set_t cpuset;
	CPU_ZERO(&cpuset);

	// Add all potential cores to the mask, even if some are sleeping right now
	int from = core_type == CPU_CORE_EFFICIENCY ? 0 : 4;
	int to = core_type == CPU_CORE_EFFICIENCY ? 3 : 7;
	for (int i = from; i <= to; i++) {
		CPU_SET(i, &cpuset);
	}

	// This will SUCCEED as long as at least one of the cores is online
	pthread_t current_thread = pthread_self();
	int s = pthread_setaffinity_np(current_thread, sizeof(cpu_set_t), &cpuset);

	if (s != 0)
		LOG_error("Failed to pin: Are all cores sleeping?\n");
}

// tg5050: FAST = online big cores (cpu4-7), SLOW = cpu0-1.
void PLAT_coreSetMask(int set, cpu_set_t* mask) {
	CPU_ZERO(mask);
	if (set == CPU_SET_SLOW) {
		CPU_SET(0, mask);
		CPU_SET(1, mask);
		return;
	}
	for (int c = 4; c <= 7; c++) {
		char path[64];
		snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/online", c);
		if (getInt(path) == 1)
			CPU_SET(c, mask);
	}
}

#define CPU_FREQ_MIN 408000
#define CPU_FREQ_MAX 2160000
#define CPU_AUTO_GOVERNOR "schedutil" // 5.15 schedutil scales correctly here

#define GPU_PATH "/sys/devices/platform/soc@3000000/1800000.gpu"
#define GPU_GOVERNOR_PATH GPU_PATH "/devfreq/1800000.gpu/governor"
#define GPU_CUR_FREQ_PATH GPU_PATH "/devfreq/1800000.gpu/cur_freq"
#define GPU_MIN_FREQ_PATH GPU_PATH "/devfreq/1800000.gpu/min_freq"
#define GPU_POWER_POLICY_PATH GPU_PATH "/power_policy"

// Lowering the clock of a GPU that has gone to sleep (or is about to) freezes the
// device at the GPU's next use: seen after heavy work at 888 MHz, when the in-game
// menu or the launcher switched to simple_ondemand. So the GPU is kept powered until
// the clock has come down, then may sleep again. On a thread: the governor takes
// about 0.1 s to act, and the menu must not wait for it. A program that exits first
// leaves the GPU powered; the launcher's own call then lets it sleep.
static pthread_mutex_t gpu_lower_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool gpu_lower_running = false;
static bool gpu_lower_wanted = false; // false: a game speed came back, stop waiting
static void* gpuLowerThread(void* arg) {
	(void)arg;
	int min_freq = getInt(GPU_MIN_FREQ_PATH);
	// no time limit: letting go of a GPU still at a high clock is the freeze. A busy
	// one would not sleep anyway, so after the first second it only looks less often.
	for (int polls = 0;; polls++) {
		usleep(polls < 50 ? 20000 : 100000);
		int freq = getInt(GPU_CUR_FREQ_PATH);
		pthread_mutex_lock(&gpu_lower_mutex);
		if (!gpu_lower_wanted || freq <= min_freq) {
			putFile(GPU_POWER_POLICY_PATH, "coarse_demand"); // the driver's default: sleep when idle
			gpu_lower_running = false;
			pthread_mutex_unlock(&gpu_lower_mutex);
			return NULL;
		}
		pthread_mutex_unlock(&gpu_lower_mutex);
	}
}
static void gpuSetGovernor(const char* governor) {
	bool lower = strcmp(governor, GPU_GOV_BOOST) != 0;
	pthread_mutex_lock(&gpu_lower_mutex);
	gpu_lower_wanted = lower;
	if (lower)
		putFile(GPU_POWER_POLICY_PATH, "always_on");
	putFile(GPU_GOVERNOR_PATH, (char*)governor);
	if (lower && !gpu_lower_running) {
		pthread_t thread;
		if (pthread_create(&thread, NULL, gpuLowerThread, NULL) == 0) {
			pthread_detach(thread);
			gpu_lower_running = true;
		}
	}
	pthread_mutex_unlock(&gpu_lower_mutex);
}

// The menu speeds switch the GPU to simple_ondemand; the game speeds put back the
// governor the pak set (see gpu_governor_hold.h).
static GpuGovHold gpu_gov_hold;
static void gpuEnterMenu(void) {
	char current[32] = "";
	getFile(GPU_GOVERNOR_PATH, current, sizeof(current));
	gpuSetGovernor(GpuGovHold_enterMenu(&gpu_gov_hold, current));
}
static void gpuLeaveMenu(void) {
	const char* governor = GpuGovHold_leaveMenu(&gpu_gov_hold);
	if (governor)
		gpuSetGovernor(governor);
}
void PLAT_resetGPUGovernor(void) {
	gpuSetGovernor(GPU_GOV_MENU);
}
void PLAT_setGPUShaderBoost(int on, const char* base_governor) {
	const char* governor = GpuGovHold_setBoost(&gpu_gov_hold, on, base_governor);
	if (governor)
		gpuSetGovernor(governor);
}

// Apply governor + range to one cpufreq policy. Write min, then max, then min
// again: lowering (e.g. from a fixed 2160/2160 preset to 408-1032) needs min
// first or the kernel rejects a max below the current min; raising past the
// current max needs max first (the first min write is rejected silently and
// the last one lands). min-max-min is valid in both directions.
static void setPolicyRange(const char* cpu_dir, const char* governor, int min_khz, int max_khz) {
	char path[256];
	snprintf(path, sizeof(path), "%s/cpufreq/scaling_governor", cpu_dir);
	putFile(path, (char*)governor);
	snprintf(path, sizeof(path), "%s/cpufreq/scaling_min_freq", cpu_dir);
	putInt(path, min_khz);
	snprintf(path, sizeof(path), "%s/cpufreq/scaling_max_freq", cpu_dir);
	putInt(path, max_khz);
	snprintf(path, sizeof(path), "%s/cpufreq/scaling_min_freq", cpu_dir);
	putInt(path, min_khz);
}

// Every policy with an online CPU: cpu0 (the little cluster; the boot CPU has
// no "online" node) always, cpu4 (the big cluster) only when it is up. Values
// come from the big-core table; on the little cluster the kernel rounds them to
// its own table (1200 -> 1128/1224, 1680 and 2160 clamp to the 1416 ceiling).
static void setAllOnlinePoliciesRange(const char* governor, int min_khz, int max_khz) {
	setPolicyRange("/sys/devices/system/cpu/cpu0", governor, min_khz, max_khz);
	if (getInt("/sys/devices/system/cpu/cpu4/online") == 1)
		setPolicyRange("/sys/devices/system/cpu/cpu4", governor, min_khz, max_khz);
}

void PLAT_setCPUSpeed(int speed) {
	PLAT_setGovernor("schedutil");
	switch (speed) {
	case CPU_SPEED_MENU:
		// CPU_FREQ_BASE is the BIG-core policy (cpu4-7) on this device. The
		// little cluster (cpu0-3), where the launcher UI actually runs, is
		// left at launch.sh's uncapped 408-1416 schedutil range.
		// Measured: the glide frame is ~18 ms flat for any big-core cap from
		// 408 to 2160, but climbs to 36 ms if the little cluster is capped at
		// 408 — so the menu keeps the big core cheap (672, the second step)
		// and never touches the little cluster.
		PLAT_setFreqRange(CPU_FREQ_MIN, 672000);
		gpuEnterMenu();
		break;
	case CPU_SPEED_MENU_IDLE:
		// No input for a few seconds (nextui/cpu_policy.h): park the big core
		// at its floor, the same state launch.sh boots it in.
		PLAT_setFreqRange(CPU_FREQ_MIN, CPU_FREQ_MIN);
		gpuEnterMenu();
		break;
	case CPU_SPEED_POWERSAVE:
		gpuLeaveMenu();
		// The three user presets pin whatever cluster(s) the game can run on:
		// with a profiled pak cpu4 is offline (its launch.sh), so this is the
		// little cluster; with cpu4 up it is both. The launcher speeds above
		// stay big-core only on purpose — the launcher lives on the little
		// cluster and a cap there costs it frames.
		setAllOnlinePoliciesRange("schedutil", 1200000, 1200000);
		break;
	case CPU_SPEED_NORMAL:
		gpuLeaveMenu();
		setAllOnlinePoliciesRange("schedutil", 1680000, 1680000);
		break;
	case CPU_SPEED_PERFORMANCE:
		gpuLeaveMenu();
		setAllOnlinePoliciesRange("schedutil", CPU_FREQ_MAX, CPU_FREQ_MAX);
		break;
	}
}

void PLAT_setCPUSpeedAuto(void) {
	gpuLeaveMenu();
	PLAT_setGovernor("schedutil");
	PLAT_setFreqRange(CPU_FREQ_MIN, CPU_FREQ_MAX);
}

// minarch's Auto. The little cluster scales over the range; the big core, when
// it is up, is held at the top of it. A game on Auto runs every thread (emulation,
// audio, render, mali helpers) on cpu4 alone, and schedutil there swings
// 840-2160 MHz frame to frame: Mega Man 2 (fceumm), no shader, 18 frames/s late
// with audio crackle; held at 2160, 0.1/s at 40% CPU (scripts/bench).
void PLAT_setCPUSpeedRange(int min_khz, int max_khz) {
	gpuLeaveMenu();
	setPolicyRange("/sys/devices/system/cpu/cpu0", CPU_AUTO_GOVERNOR, min_khz, max_khz);
	if (getInt("/sys/devices/system/cpu/cpu4/online") == 1)
		setPolicyRange("/sys/devices/system/cpu/cpu4", CPU_AUTO_GOVERNOR, max_khz, max_khz);
}

// Hardware bounds spanning every online policy (see api.h). cpu0's little
// cluster always; cpu4's big cluster too when it is up, so a big-core cap
// isn't truncated to the little cluster's 1416 MHz ceiling.
bool PLAT_getCPUHwRangeKhz(int* min_khz, int* max_khz) {
	int lo = getInt("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_min_freq");
	int hi = getInt("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
	if (lo <= 0 || hi <= 0)
		return false;
	if (getInt("/sys/devices/system/cpu/cpu4/online") == 1) {
		int big_lo = getInt("/sys/devices/system/cpu/cpu4/cpufreq/cpuinfo_min_freq");
		int big_hi = getInt("/sys/devices/system/cpu/cpu4/cpufreq/cpuinfo_max_freq");
		if (big_lo > 0 && big_lo < lo)
			lo = big_lo;
		if (big_hi > hi)
			hi = big_hi;
	}
	*min_khz = lo;
	*max_khz = hi;
	return true;
}
// The launcher runs on the little cluster (glide ~18 ms for any big-core cap),
// so while it is up the big core is taken offline outright — an
// offline core is power-gated, a parked one at 408 is not. Only the launcher
// calls this (nextui/cpu_policy.h): minarch's in-game menu must keep cpu4 up
// because the emulator returns to it. MinUI.pak/launch.sh onlines cpu4 before
// every pak (N64 runs minarch on the big cluster, DC/NDS/PS set its clocks, minarch
// drives policy4), and the post-pak restore leaves it online for the relaunch,
// which offlines it again at its first frame. While cpu4 is offline, policy4's
// sysfs is gone and PLAT_setCPUSpeed's writes to it fail silently by design.
void PLAT_setBigCoreOnline(bool online) {
	putInt("/sys/devices/system/cpu/cpu4/online", online ? 1 : 0);
}

#define MAX_STRENGTH 0xFFFF

void PLAT_setRumble(int strength) {
	// Level 0 is motor off, so a full-strength request must clamp to the top
	// level rather than fall through to 0.
	if (strength <= 0)
		strength = 0;
	else if (strength > MAX_STRENGTH)
		strength = MAX_STRENGTH;

	putInt(RUMBLE_LEVEL_PATH, strength);
	putInt(RUMBLE_PATH, (strength) ? 1 : 0);
}

void PLAT_overrideMute(int mute) {
	// No-op on tg5050: the speaker amp mute pin is owned by audiomon's spk_guard,
	// whose anti-pop sequencing this would race (called from SND_resetAudio and
	// the mediaplayer audio-reopen path).
	(void)mute;
}

char* PLAT_getModel(void) {
	char* model = getenv("TRIMUI_MODEL");
	if (model)
		return model;
	return "Trimui Smart Pro S";
}

const LedZone* PLAT_getLedZones(int* count) {
	*count = sizeof(plat_led_zones_smartpro) / sizeof(plat_led_zones_smartpro[0]);
	return plat_led_zones_smartpro;
}

void PLAT_initLeds(LightSettings* lights) {
	PLAT_initDefaultLeds();
	PLAT_loadLedSettings(lights, "ledsettings.txt");
}

// Every zone shares one brightness node.
static void PLAT_writeLedBrightness(int value) {
	FILE* file = fopen("/sys/class/led_anim/max_scale", "w");
	if (file != NULL) {
		fprintf(file, "%i\n", value);
		fclose(file);
	}
}

void PLAT_setLedInbrightness(LightSettings* led) {
	PLAT_writeLedBrightness(led->inbrightness);
}
void PLAT_setLedBrightness(LightSettings* led) {
	PLAT_writeLedBrightness(led->brightness);
}

//////////////////////////////////////////////

char* PLAT_getCurrentTimezone() {
	PLAT_loadTimezones();
	// easy enough, get current index from config and return the string
	int tz_index = CFG_getCurrentTimezone();
	if (tz_index < 0 || tz_index >= plat_cached_tz_count) {
		LOG_warn("Error: Current timezone index %d out of bounds.\n", tz_index);
		return NULL;
	}

	char* output = (char*)malloc(256);
	if (!output)
		return NULL;

	strncpy(output, plat_cached_timezones[tz_index], 256 - 1);
	output[256 - 1] = '\0'; // Ensure null-termination

	return output;
}

void PLAT_setCurrentTimezone(const char* tz) {
	PLAT_loadTimezones();
	if (plat_cached_tz_count == -1) {
		LOG_warn("Error: Timezones not initialized.\n");
		return;
	}

	if (!tz || strlen(tz) == 0) {
		LOG_warn("Error: Invalid timezone string.\n");
		return;
	}

	// get index of timezone
	int tz_index = -1;
	for (int i = 0; i < plat_cached_tz_count; i++) {
		if (strcmp(plat_cached_timezones[i], tz) == 0) {
			tz_index = i;
			break;
		}
	}

	if (tz_index == -1) {
		LOG_warn("Error: Timezone %s not found in cached list.\n", tz);
		return;
	}

	// set in config
	CFG_setCurrentTimezone(tz_index);

	// This fixes the timezone until the next reboot
	char* tz_path = (char*)malloc(256);
	if (!tz_path) {
		return;
	}
	snprintf(tz_path, 256, ZONE_PATH "/%s", tz);
	// replace existing symlink
	if (unlink("/tmp/localtime") == -1) {
		LOG_debug("Failed to remove existing symlink: %s\n", strerror(errno));
	}
	if (symlink(tz_path, "/tmp/localtime") == -1) {
		LOG_error("Failed to set timezone: %s\n", strerror(errno));
	}
	free(tz_path);

	// apply timezone to RTC and kernel
	system("hwclock -u -w && hwclock --systz -u");
}

bool PLAT_getNetworkTimeSync(void) {
	return CFG_getNTP();
}

// Stock /etc/init.d/S49ntp starts ntpd on every boot (rcS runs every S??*
// script) and has no on/off setting of its own; it only sources
// /etc/default/ntpd. Off writes that file so a boot-time "start" returns
// before ntpd runs, and On removes it: the choice lives on the rootfs and
// survives a reboot with no boot-time check. On is the default: install/update.sh
// turns it on once for existing cards, then follows the saved setting.
#define NTP_OFF_GATE "/etc/default/ntpd"

void PLAT_setNetworkTimeSync(bool on) {
	CFG_setNTP(on);
	if (on) {
		unlink(NTP_OFF_GATE);
		system("/etc/init.d/S49ntp restart &");
	} else {
		mkdir("/etc/default", 0755);
		FILE* gate = fopen(NTP_OFF_GATE, "w");
		if (gate) {
			fputs("# NX Redux: Network Time Sync is off - skip the boot-time start\n"
				  "[ \"$1\" = start ] && exit 0\n",
				  gate);
			fclose(gate);
		}
		system("/etc/init.d/S49ntp stop &");
	}
}
