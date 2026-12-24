// Desktop build: host stand-in for workspace/<plat>/platform/platform.c and common/'s
// platform_common.c, wifi_wpa.c and bt_linux.c (common/video/ is compiled as it is).
// Only what plat_fallbacks.c has no identical weak fallback for: battery full and not charging,
// Wi-Fi on and connected (the Mac's network), power off leaves the same /tmp marker the
// device does. LEDs, turbo, temperatures, core pinning, deep sleep and Bluetooth are
// absent through plat_fallbacks.c.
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

void PLAT_setRumble(int strength) {
	(void)strength;
}

///////////////////////////////
// CPU / GPU

void PLAT_setCPUSpeed(int speed) {
	(void)speed;
}
void PLAT_setCPUSpeedAuto(void) {}

#ifdef PLATFORM_TG5050
bool PLAT_getCPUHwRangeKhz(int* min_khz, int* max_khz) {
	(void)min_khz;
	(void)max_khz;
	return false; // no cpufreq
}
void PLAT_getGPUUsage() {}
#endif

///////////////////////////////
// clock + time zone: the Mac's own, never changed from here

int PLAT_setDateTime(int y, int m, int d, int h, int i, int s) {
	LOG_info("[desktop] skipped: set date/time %04d-%02d-%02d %02d:%02d:%02d\n", y, m, d, h, i, s);
	return 0;
}
void PLAT_getTimezones(char timezones[MAX_TIMEZONES][MAX_TZ_LENGTH], int* tz_count) {
	(void)timezones;
	*tz_count = 0;
}
char* PLAT_getCurrentTimezone() {
	return NULL; // GFX_init then leaves the zone alone
}

///////////////////////////////
// network: the Mac's own network stands in for Wi-Fi: on, connected to one network
// (DESKTOP_SSID, strong signal, 127.0.0.1), so the network tools reach their fetches
// (curl/wget through desktop_shell). The radio toggle only lasts for the process (each
// tool and nextui start with it on); scans list just that network; connect, forget
// and disconnect change nothing (the device's wpa_cli/iw never run).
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

bool PLAT_btIsConnected(void) {
	return false;
}
