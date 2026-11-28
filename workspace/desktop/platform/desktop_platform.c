// Desktop build: host stand-in for workspace/<plat>/platform/platform.c (and the
// generic_wifi.c / generic_bt.c it #includes; generic_video.c is compiled on its own).
// Every global symbol nextui links from there, including the ones api.c has weak
// fallbacks for, so the desktop behaves like the device on purpose rather than by
// fallback: battery full and not charging, Wi-Fi on and connected (the Mac's network),
// no Bluetooth, rumble/LEDs/CPU/turbo no-ops, power off leaves the same /tmp marker the
// device does.
// Built per platform; PLATFORM_TG5040 / PLATFORM_TG5050 pick the per-platform parts.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <msettings.h>

#include "defines.h"
#include "platform.h"
#include "api.h"
#include "utils.h"

#ifdef PLATFORM_TG5040
int is_brick = 0;
int is_brickpro = 0;
#endif
float ui_scale = 0;

///////////////////////////////
// platform + input

void PLAT_initPlatform(void) {
#ifdef PLATFORM_TG5040
	// $DEVICE picks Brick / Brick Pro / Smart Pro, as on the device
	char* device = getenv("DEVICE");
	is_brick = exactMatch("brick", device);
	is_brickpro = exactMatch("brickpro", device);
#endif
}

void PLAT_initInput(void) {
	PLAT_initPlatform();
}
void PLAT_quitInput(void) {}
void PLAT_updateInput(const SDL_Event* event) {
	(void)event;
}

// TRIMUI_MODEL is what MinUI.pak/launch.sh reads from the stock MainUI (the app sets it
// for tools); the fallback is the device platform.c's
char* PLAT_getModel(void) {
	char* model = getenv("TRIMUI_MODEL");
	if (model)
		return model;
#ifdef PLATFORM_TG5040
	return "Trimui Smart Pro";
#else
	return "Trimui Smart Pro S";
#endif
}

// the stock OS version (/etc/version on the device): there is none on the desktop
void PLAT_getOsVersionInfo(char* output_str, size_t max_len) {
	if (output_str && max_len > 0)
		snprintf(output_str, max_len, "desktop");
}

///////////////////////////////
// power, battery, display

void PLAT_getBatteryStatusFine(int* is_charging, int* charge) {
	if (is_charging)
		*is_charging = 0;
	if (charge)
		*charge = 100;
}

int PLAT_isUSBConnected(void) {
	return 0;
}

void PLAT_enableBacklight(int enable) {
	LOG_info("[desktop] backlight %s\n", enable ? "on" : "off");
}

void PLAT_powerOff(int reboot) {
	LOG_info("[desktop] %s\n", reboot > 0 ? "reboot" : "power off");
	unlink("/tmp/nextui_exec");
	// the app's launch loop reads this marker once nextui exits: write it before the
	// teardown, so it is there however that ends (with an injected
	// libnxdesktop_paths.dylib it lands in <instance>/tmp)
	touch(reboot > 0 ? "/tmp/reboot" : "/tmp/poweroff");
	SND_quit();
	VIB_quit();
	PWR_quit();
	GFX_quit();
	exit(0);
}

int PLAT_supportsDeepSleep(void) {
	return 0;
}

void PLAT_overrideMute(int mute) {
	(void)mute;
}

void PLAT_setRumble(int strength) {
	(void)strength;
}

void PLAT_audioDeviceWatchRegister(void (*cb)(int, int)) {
	(void)cb;
}
void PLAT_audioDeviceWatchUnregister(void) {}

///////////////////////////////
// CPU / GPU

void PLAT_getCPUTemp() {
	perf.cpu_temp = 0;
}
void PLAT_getCPUSpeed() {
	perf.cpu_speed = 0;
}
void PLAT_getGPUTemp() {
	perf.gpu_temp = 0;
}
void PLAT_getGPUSpeed() {
	perf.gpu_speed = 0;
}

void* PLAT_cpu_monitor(void* arg) {
	(void)arg;
	return NULL;
}

void PLAT_setCPUSpeed(int speed) {
	(void)speed;
}
void PLAT_setCPUSpeedAuto(void) {}
void PLAT_setCPUSpeedRange(int min_khz, int max_khz) {
	(void)min_khz;
	(void)max_khz;
}
void PLAT_pinToCoreSet(int set) {
	(void)set;
}
void PLAT_pinOtherThreadsToCoreSet(int set) {
	(void)set;
}
void PLAT_pinThreadsByCommToCoreSet(const char* comm_prefix, int set) {
	(void)comm_prefix;
	(void)set;
}

#ifdef PLATFORM_TG5050
bool PLAT_getCPUHwRangeKhz(int* min_khz, int* max_khz) {
	(void)min_khz;
	(void)max_khz;
	return false; // no cpufreq
}
void PLAT_getGPUUsage() {}
void PLAT_pinToCores(int core_type) {
	(void)core_type;
}
void PLAT_setBigCoreOnline(bool online) {
	(void)online;
}
void PLAT_setGPUShaderBoost(int on, const char* base_governor) {
	(void)on;
	(void)base_governor;
}
#endif

///////////////////////////////
// LEDs, turbo

int PLAT_getLedCount(void) {
	return 0;
}
void PLAT_initLeds(LightSettings* lights) {
	(void)lights;
}
void PLAT_setLedInbrightness(LightSettings* led) {
	(void)led;
}
void PLAT_setLedBrightness(LightSettings* led) {
	(void)led;
}
void PLAT_setLedEffect(LightSettings* led) {
	(void)led;
}
void PLAT_setLedEffectCycles(LightSettings* led) {
	(void)led;
}
void PLAT_setLedEffectSpeed(LightSettings* led) {
	(void)led;
}
void PLAT_setLedColor(LightSettings* led) {
	(void)led;
}

bool PLAT_canTurbo(void) {
	return false;
}
#ifdef PLATFORM_TG5040
bool PLAT_canDpadJoystick(void) {
	return false;
}
#endif
uint32_t PLAT_getTurboButtons(void) {
	return 0;
}
int PLAT_toggleTurbo(int btn_id) {
	(void)btn_id;
	return 0;
}
void PLAT_clearTurbo() {}

///////////////////////////////
// clock + time zone: the Mac's own, never changed from here

int PLAT_setDateTime(int y, int m, int d, int h, int i, int s) {
	LOG_info("[desktop] skipped: set date/time %04d-%02d-%02d %02d:%02d:%02d\n", y, m, d, h, i, s);
	return 0;
}
void PLAT_initTimezones() {}
void PLAT_getTimezones(char timezones[MAX_TIMEZONES][MAX_TZ_LENGTH], int* tz_count) {
	(void)timezones;
	*tz_count = 0;
}
char* PLAT_getCurrentTimezone() {
	return NULL; // GFX_init then leaves the zone alone
}
void PLAT_setCurrentTimezone(const char* tz) {
	(void)tz;
}
bool PLAT_getNetworkTimeSync(void) {
	return true;
}
void PLAT_setNetworkTimeSync(bool on) {
	(void)on;
}

///////////////////////////////
// network: the Mac's own network stands in for Wi-Fi: on, connected to one network
// (DESKTOP_SSID, strong signal, 127.0.0.1), so the network tools reach their fetches
// (curl/wget through desktop_shell). The radio toggle only lasts for the process (each
// tool and nextui start with it on); scans list just that network; connect, forget,
// disconnect and diagnostics change nothing (the device's wpa_cli/iw never run).
// Bluetooth stays absent.

#define DESKTOP_SSID "Desktop network"
static bool desktop_wifi_on = true;

void PLAT_getNetworkStatus(int* is_online) {
	if (is_online)
		*is_online = desktop_wifi_on ? 1 : 0;
}
ConnectionStrength PLAT_connectionStrength(void) {
	return desktop_wifi_on ? SIGNAL_STRENGTH_HIGH : SIGNAL_STRENGTH_OFF;
}

void PLAT_wifiInit() {}
bool PLAT_hasWifi() {
	return true;
}
bool PLAT_wifiEnabled() {
	return desktop_wifi_on;
}
void PLAT_wifiEnable(bool on) {
	desktop_wifi_on = on;
}
int PLAT_wifiScan(struct WIFI_network* networks, int max) {
	if (!desktop_wifi_on || !networks || max < 1)
		return 0;
	memset(&networks[0], 0, sizeof(networks[0]));
	snprintf(networks[0].bssid, sizeof(networks[0].bssid), "00:00:00:00:00:00");
	snprintf(networks[0].ssid, sizeof(networks[0].ssid), "%s", DESKTOP_SSID);
	networks[0].freq = 5180;
	networks[0].rssi = -40;
	networks[0].security = SECURITY_WPA2_PSK;
	return 1;
}
bool PLAT_wifiConnected() {
	return desktop_wifi_on;
}
int PLAT_wifiConnection(struct WIFI_connection* connection_info) {
	if (connection_info) {
		memset(connection_info, 0, sizeof(*connection_info));
		connection_info->freq = -1;
		connection_info->link_speed = -1;
		connection_info->noise = -1;
		connection_info->rssi = -1;
		if (desktop_wifi_on) {
			connection_info->valid = true;
			snprintf(connection_info->ssid, sizeof(connection_info->ssid), "%s", DESKTOP_SSID);
			snprintf(connection_info->ip, sizeof(connection_info->ip), "127.0.0.1");
			connection_info->freq = 5180;
			connection_info->rssi = -40;
			connection_info->link_speed = 866;
			connection_info->noise = -95;
		}
	}
	return 0;
}
bool PLAT_wifiHasCredentials(char* ssid, WifiSecurityType sec) {
	(void)sec;
	return ssid && strcmp(ssid, DESKTOP_SSID) == 0;
}
void PLAT_wifiForget(char* ssid, WifiSecurityType sec) {
	(void)sec;
	LOG_info("[desktop] skipped: forget Wi-Fi network %s\n", ssid ? ssid : "");
}
int PLAT_wifiConnect(char* ssid, WifiSecurityType sec) {
	(void)sec;
	return desktop_wifi_on && ssid && strcmp(ssid, DESKTOP_SSID) == 0 ? WIFI_CONNECT_OK : WIFI_CONNECT_ERROR;
}
int PLAT_wifiConnectPass(const char* ssid, WifiSecurityType sec, const char* pass) {
	(void)sec;
	(void)pass;
	return desktop_wifi_on && ssid && strcmp(ssid, DESKTOP_SSID) == 0 ? WIFI_CONNECT_OK : WIFI_CONNECT_ERROR;
}
void PLAT_wifiDisconnect() {
	LOG_info("[desktop] skipped: Wi-Fi disconnect\n");
}
bool PLAT_wifiDiagnosticsEnabled() {
	return false;
}
void PLAT_wifiDiagnosticsEnable(bool on) {
	(void)on;
}

bool PLAT_btIsConnected(void) {
	return false;
}
void PLAT_bluetoothInit() {}
void PLAT_bluetoothDeinit() {}
bool PLAT_hasBluetooth() {
	return false;
}
bool PLAT_bluetoothEnabled() {
	return false;
}
void PLAT_bluetoothEnable(bool on) {
	(void)on;
}
bool PLAT_bluetoothDiagnosticsEnabled() {
	return false;
}
void PLAT_bluetoothDiagnosticsEnable(bool on) {
	(void)on;
}
void PLAT_bluetoothDiscovery(int on) {
	(void)on;
}
bool PLAT_bluetoothDiscovering() {
	return false;
}
int PLAT_bluetoothScan(struct BT_device* devices, int max) {
	(void)devices;
	(void)max;
	return 0;
}
int PLAT_bluetoothPaired(struct BT_devicePaired* devices, int max) {
	(void)devices;
	(void)max;
	return 0;
}
void PLAT_bluetoothPair(char* addr) {
	(void)addr;
}
void PLAT_bluetoothUnpair(char* addr) {
	(void)addr;
}
void PLAT_bluetoothConnect(char* addr) {
	(void)addr;
}
void PLAT_bluetoothDisconnect(char* addr) {
	(void)addr;
}
bool PLAT_bluetoothConnected() {
	return false;
}
int PLAT_bluetoothVolume() {
	return 100;
}
void PLAT_bluetoothSetVolume(int vol) {
	(void)vol;
}
