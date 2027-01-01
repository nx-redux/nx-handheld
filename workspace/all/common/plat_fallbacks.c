#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "utils.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

FALLBACK_IMPLEMENTATION void PLAT_pinToCores(int core_type) {
	// no-op
}

FALLBACK_IMPLEMENTATION void PLAT_pinToCoreSet(int set) {
	(void)set;
}
FALLBACK_IMPLEMENTATION void PLAT_pinOtherThreadsToCoreSet(int set) {
	(void)set;
}
FALLBACK_IMPLEMENTATION void PLAT_pinThreadsByCommToCoreSet(const char* comm_prefix, int set) {
	(void)comm_prefix;
	(void)set;
}

FALLBACK_IMPLEMENTATION void* PLAT_cpu_monitor(void* arg) {
	return NULL;
}

FALLBACK_IMPLEMENTATION void PLAT_getCPUTemp() {
	perf.cpu_temp = 0;
}

FALLBACK_IMPLEMENTATION void PLAT_getCPUSpeed() {
	perf.cpu_speed = 0;
}

FALLBACK_IMPLEMENTATION void PLAT_getGPUTemp() {
	perf.gpu_temp = 0;
}

FALLBACK_IMPLEMENTATION void PLAT_getGPUSpeed() {
	perf.gpu_speed = 0;
}

FALLBACK_IMPLEMENTATION void PLAT_getGPUUsage() {
	perf.gpu_usage = 0.0;
}

FALLBACK_IMPLEMENTATION void PLAT_setEffectColor(int next_color) {}

FALLBACK_IMPLEMENTATION void PLAT_audioDeviceWatchRegister(void (*cb)(void)) {}
FALLBACK_IMPLEMENTATION void PLAT_audioDeviceWatchUnregister(void) {}
FALLBACK_IMPLEMENTATION void PLAT_overrideMute(int mute) {}

FALLBACK_IMPLEMENTATION void PLAT_initLid(void) {}
FALLBACK_IMPLEMENTATION int PLAT_lidChanged(int* state) {
	return 0;
}

FALLBACK_IMPLEMENTATION void PLAT_pokeCapture(void) {}
FALLBACK_IMPLEMENTATION void PLAT_setBigCoreOnline(bool online) {
	(void)online; // single cluster (tg5040): nothing to hotplug
}
FALLBACK_IMPLEMENTATION void PLAT_resetGPUGovernor(void) {} // fixed GPU clock (tg5040)
FALLBACK_IMPLEMENTATION void PLAT_setCPUSpeedRange(int min_khz, int max_khz) {
	(void)min_khz;
	(void)max_khz; // platform has no cpufreq range control
}
FALLBACK_IMPLEMENTATION void PLAT_setGPUShaderBoost(int on, const char* base_governor) {
	(void)on;
	(void)base_governor; // fixed GPU clock (tg5040): nothing to boost
}
// tg5040: cpu0's cpufreq policy is the only one. tg5050 overrides
// this to also span the big cluster's policy4 when cpu4 is online.
FALLBACK_IMPLEMENTATION bool PLAT_getCPUHwRangeKhz(int* min_khz, int* max_khz) {
	int lo = getInt("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_min_freq");
	int hi = getInt("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq");
	if (lo <= 0 || hi <= 0) // no cpufreq
		return false;
	*min_khz = lo;
	*max_khz = hi;
	return true;
}


FALLBACK_IMPLEMENTATION int PLAT_supportsDeepSleep(void) {
	return 0;
}
FALLBACK_IMPLEMENTATION int PLAT_deepSleep(void) {
	const char* state_path = "/sys/power/state";
	int state_fd = 0;

	for (int i = 0; i < 5; i++) {
		// Check for power button press while waiting to retry
		uint32_t attempt_ticks = SDL_GetTicks();
		if (i > 0) { // Don't wait on first attempt
			while (1) {
				if (PWR_consumeRequestedWake() || PAD_wake()) {
					return 0;
				}
				SDL_Delay(200);
				if (SDL_GetTicks() - attempt_ticks >= 2000) {
					break;
				}
			}
		}

		state_fd = open(state_path, O_WRONLY);
		if (state_fd < 0) {
			LOG_error("failed to open %s: %d\n", state_path, errno);
			LOG_info("retrying suspend in 2 seconds...\n");
			close(state_fd);
			continue;
		}

		LOG_info("suspending to RAM\n");
		int ret = write(state_fd, "mem", 3);
		if (ret < 0) {
			// Can fail shortly after resuming with EBUSY
			LOG_error("failed to set power state: %d\n", errno);
			LOG_info("retrying suspend in 2 seconds...\n");
			close(state_fd);
			continue;
		}

		LOG_info("returned from suspend\n");
		close(state_fd);
		return 0;
	}

	return -1;
}

FALLBACK_IMPLEMENTATION int PLAT_setDateTime(int y, int m, int d, int h, int i, int s) {
	char cmd[512];
	sprintf(cmd, "date -s '%d-%d-%d %d:%d:%d'; hwclock --utc -w", y, m, d, h, i, s);
	system(cmd);
	return 0;
}

///////////////////////////////
// RGB LEDs

FALLBACK_IMPLEMENTATION int PLAT_getLedCount(void) {
	return 0;
}
FALLBACK_IMPLEMENTATION void PLAT_initLeds(LightSettings* lights) {}
FALLBACK_IMPLEMENTATION void PLAT_setLedBrightness(LightSettings* led) {}
FALLBACK_IMPLEMENTATION void PLAT_setLedEffect(LightSettings* led) {}
FALLBACK_IMPLEMENTATION void PLAT_setLedColor(LightSettings* led) {}
FALLBACK_IMPLEMENTATION void PLAT_setLedInbrightness(LightSettings* led) {}
FALLBACK_IMPLEMENTATION void PLAT_setLedEffectCycles(LightSettings* led) {}
FALLBACK_IMPLEMENTATION void PLAT_setLedEffectSpeed(LightSettings* led) {}

FALLBACK_IMPLEMENTATION bool PLAT_canTurbo(void) {
	return false;
}
FALLBACK_IMPLEMENTATION bool PLAT_canDpadJoystick(void) {
	return false;
}
FALLBACK_IMPLEMENTATION int PLAT_toggleTurbo(int btn_id) {
	return 0;
}
FALLBACK_IMPLEMENTATION void PLAT_clearTurbo() {}
FALLBACK_IMPLEMENTATION uint32_t PLAT_getTurboButtons(void) {
	return 0;
}
FALLBACK_IMPLEMENTATION void PLAT_updateInput(const SDL_Event* event) {}

/////////////////////////////////////////////////////////////////////////////////////////

FALLBACK_IMPLEMENTATION FILE* PLAT_OpenSettings(const char* filename) {
	char diskfilename[256];
	snprintf(diskfilename, sizeof(diskfilename), "%s/%s", SHARED_USERDATA_PATH, filename);

	FILE* file = fopen(diskfilename, "r");
	if (file == NULL) {
		return NULL;
	}
	return file;
}

/////////////////////////////////////////////////////////////////////////////////////////

FALLBACK_IMPLEMENTATION void PLAT_initPlatform(void) {}

/////////////////////////////////////////////////////////////////////////////////////////

FALLBACK_IMPLEMENTATION void PLAT_initTimezones() {}
FALLBACK_IMPLEMENTATION void PLAT_getTimezones(char timezones[MAX_TIMEZONES][MAX_TZ_LENGTH], int* tz_count) {
	(void)timezones;
	if (tz_count)
		*tz_count = 0;
}
FALLBACK_IMPLEMENTATION char* PLAT_getCurrentTimezone() {
	return strdup("Foo/Bar");
}
FALLBACK_IMPLEMENTATION void PLAT_setCurrentTimezone(const char* tz) {}
FALLBACK_IMPLEMENTATION bool PLAT_getNetworkTimeSync(void) {
	return true;
}
FALLBACK_IMPLEMENTATION void PLAT_setNetworkTimeSync(bool on) {}

/////////////////////////////////////////////////////////////////////////////////////////

FALLBACK_IMPLEMENTATION void PLAT_wifiInit() {}
FALLBACK_IMPLEMENTATION bool PLAT_hasWifi() {
	return false;
}
FALLBACK_IMPLEMENTATION bool PLAT_wifiEnabled() {
	return false;
}
FALLBACK_IMPLEMENTATION void PLAT_wifiEnable(bool on) {}

FALLBACK_IMPLEMENTATION int PLAT_wifiScan(struct WIFI_network* networks, int max) {
	return 0;
}
FALLBACK_IMPLEMENTATION bool PLAT_wifiConnected() {
	return false;
}
FALLBACK_IMPLEMENTATION int PLAT_wifiConnection(struct WIFI_connection* connection_info) {
	return 0;
}
FALLBACK_IMPLEMENTATION bool PLAT_wifiHasCredentials(char* ssid, WifiSecurityType sec) {
	return false;
}
FALLBACK_IMPLEMENTATION void PLAT_wifiForget(char* ssid, WifiSecurityType sec) {}
FALLBACK_IMPLEMENTATION int PLAT_wifiConnect(char* ssid, WifiSecurityType sec) {
	return WIFI_CONNECT_ERROR;
}
FALLBACK_IMPLEMENTATION int PLAT_wifiConnectPass(const char* ssid, WifiSecurityType sec, const char* pass) {
	return WIFI_CONNECT_ERROR;
}
FALLBACK_IMPLEMENTATION void PLAT_wifiDisconnect() {}
FALLBACK_IMPLEMENTATION bool PLAT_wifiDiagnosticsEnabled() {
	return false;
}
FALLBACK_IMPLEMENTATION void PLAT_wifiDiagnosticsEnable(bool on) {}

/////////////////////////////////////////////////////////////////////////////////////////

FALLBACK_IMPLEMENTATION void PLAT_bluetoothInit() {}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothDeinit() {}
FALLBACK_IMPLEMENTATION bool PLAT_hasBluetooth() {
	return false;
}
FALLBACK_IMPLEMENTATION bool PLAT_bluetoothEnabled() {
	return false;
}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothEnable(bool on) {}
FALLBACK_IMPLEMENTATION bool PLAT_bluetoothDiagnosticsEnabled() {
	return false;
}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothDiagnosticsEnable(bool on) {}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothDiscovery(int on) {}
FALLBACK_IMPLEMENTATION int PLAT_bluetoothScan(struct BT_device* devices, int max) {
	return 0;
}
FALLBACK_IMPLEMENTATION int PLAT_bluetoothPaired(struct BT_devicePaired* devices, int max) {
	return 0;
}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothPair(char* addr) {}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothUnpair(char* addr) {}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothConnect(char* addr) {}
FALLBACK_IMPLEMENTATION void PLAT_bluetoothDisconnect(char* addr) {}
FALLBACK_IMPLEMENTATION bool PLAT_bluetoothConnected() {
	return false;
}
FALLBACK_IMPLEMENTATION bool PLAT_btIsConnected(void) {
	return PLAT_bluetoothConnected();
}

FALLBACK_IMPLEMENTATION int PLAT_wifiForgetPrefix(const char* prefix) {
	(void)prefix;
	return 0;
}
FALLBACK_IMPLEMENTATION void PLAT_wifiEnableAll(void) {}
FALLBACK_IMPLEMENTATION void PLAT_wifiReconnect(void) {}
FALLBACK_IMPLEMENTATION void PLAT_wifiSelectOnly(const char* ssid) {
	(void)ssid;
}
