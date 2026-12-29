#ifndef NX_DESKTOP
#define _GNU_SOURCE

/////////////////////////////////////////////////////////////////////////////////////////

// File: common/bt_linux.c
// Generic implementations of bluetooth functions, to be used by platforms that don't
// provide their own implementations.
// Used by: tg5040, tg5050
// Library dependencies: pthread
// Tool dependencies: alsa, amixer, bluealsa, bluetoothctl
// Script dependencies: $SYSTEM_PATH//etc/bluetooth/bt_init.sh

// \note This files does not have an acompanying header, as all functions are declared in api.h
// with minimal fallback implementations
// \sa FALLBACK_IMPLEMENTATION

/////////////////////////////////////////////////////////////////////////////////////////

#include "defines.h"
#include "api.h"
#include "config.h"
#include "bt_addr.h"
#include "proc_spawn.h"
#include "proc_util.h"
#include "str_trim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>

// Minimal HCI ioctl definitions (subset of <bluetooth/hci.h>, which the
// toolchains don't ship). Layout must match the kernel's struct hci_dev_info.
#define BT_AF_BLUETOOTH 31
#define BT_BTPROTO_HCI 1
#define BT_HCIGETDEVINFO _IOR('H', 211, int)
#define BT_HCI_UP (1U << 0)

struct bt_hci_dev_info {
	uint16_t dev_id;
	char name[8];
	uint8_t bdaddr[6];
	uint32_t flags;
	uint8_t type;
	uint8_t features[8];
	uint32_t pkt_type;
	uint32_t link_policy;
	uint32_t link_mode;
	uint16_t acl_mtu;
	uint16_t acl_pkts;
	uint16_t sco_mtu;
	uint16_t sco_pkts;
	uint32_t stat[10];
};

// Live adapter state: hci0 exists and is powered (HCI_UP). Asks the kernel
// directly — no bluetoothd/D-Bus involved, so it can't hang and it stays
// correct when BT is toggled outside this process (e.g. the OSD overlay).
static bool bt_adapter_powered(void) {
	int sock = socket(BT_AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, BT_BTPROTO_HCI);
	if (sock < 0)
		return false;
	struct bt_hci_dev_info di;
	memset(&di, 0, sizeof(di));
	di.dev_id = 0; // hci0
	bool powered = ioctl(sock, BT_HCIGETDEVINFO, &di) == 0 && (di.flags & BT_HCI_UP);
	close(sock);
	return powered;
}

static bool bt_enabled_cache_valid = false;
static bool bt_enabled_cache_val = false;
static uint32_t bt_enabled_cache_ms = 0;

bool PLAT_hasBluetooth() {
	return true;
}
bool PLAT_bluetoothEnabled() {
	uint32_t now = SDL_GetTicks();
	if (bt_enabled_cache_valid && (uint32_t)(now - bt_enabled_cache_ms) < 1000)
		return bt_enabled_cache_val;
	bt_enabled_cache_val = bt_adapter_powered();
	bt_enabled_cache_ms = now;
	bt_enabled_cache_valid = true;
	return bt_enabled_cache_val;
}

#define btlog(fmt, ...) \
	LOG_note(PLAT_bluetoothDiagnosticsEnabled() ? LOG_INFO : LOG_DEBUG, fmt, ##__VA_ARGS__)

static int bt_list_paired(struct BT_devicePaired* paired, int max, bool* complete);

// Check if bluetoothd is running — prevents bluetoothctl from hanging
// when the daemon has crashed or wasn't restarted after sleep/wake.
static bool bt_daemon_alive(void) {
	return proc_running("bluetoothd");
}

// argv as one line for the log (cut when it doesn't fit). Returns buf.
#define BT_CMD_LOG_LEN 256
static const char* bt_join_argv(char* const argv[], char* buf, size_t len) {
	size_t off = 0;
	buf[0] = '\0';
	for (int i = 0; argv[i] && off < len; i++) {
		int n = snprintf(buf + off, len - off, "%s%s", i ? " " : "", argv[i]);
		if (n < 0)
			break;
		off += (size_t)n;
	}
	return buf;
}

static int bt_run_argv_deadline(char* const argv[], char* output, size_t output_len, int timeout_s) {
	char cmd[BT_CMD_LOG_LEN];
	bt_join_argv(argv, cmd, sizeof(cmd));
	btlog("Running command: %s\n", cmd); // the scan page runs several every few seconds: diagnostics only
	int ret = proc_run_deadline(argv, output, output_len, timeout_s);
	if (ret < 0 || ret == 127) // 127: the child could not run the program
		LOG_warn("command timed out or could not start: %s\n", cmd);
	return ret;
}

// Run a bluetoothctl argv for its effect, guarded by a bluetoothd liveness
// check. Its answer goes to the log: always when it failed, else as a diagnostic.
static int bt_system_argv(char* const argv[]) {
	if (!bt_daemon_alive()) {
		char cmd[BT_CMD_LOG_LEN];
		LOG_warn("bluetoothd not running, skipping command: %s\n", bt_join_argv(argv, cmd, sizeof(cmd)));
		return -1;
	}
	char output[1000]; // a log line holds 1024
	int ret = bt_run_argv_deadline(argv, output, sizeof(output), 30);
	if (strTrimRight(output, "\r\n\t ") > 0) {
		if (ret != 0)
			LOG_info("%s\n", output);
		else
			btlog("%s\n", output);
	}
	return ret;
}

static void bt_run_init_script(const char* action) {
	char* argv[] = {SYSTEM_PATH "/etc/bluetooth/bt_init.sh", (char*)action, NULL};
	// Its messages go to the app's log. No pipe or deadline: bluealsa stays
	// running with the script's output open, so a pipe would never close.
	(void)spawn_vp_status(argv, -1, -1, false);
}

// Stock firmware ships bluetoothctl 5.54 (paired-devices) until the BlueZ
// upgrade pak replaces it with 5.78 (devices Paired), so the version decides
// which listing command exists. Major stays 0 until a version was parsed:
// a guessed version would pick a command that doesn't exist.
static int bluetoothctl_major_version = 0;
static int bluetoothctl_minor_version = 0;

static bool bt_detect_version(void) {
	if (bluetoothctl_major_version)
		return true;

	// --version needs no bluetoothd, so this skips bt_run_argv's daemon check
	char output[256];
	int major = 0, minor = 0;
	char* argv[] = {"bluetoothctl", "--version", NULL};
	if (bt_run_argv_deadline(argv, output, sizeof(output), 5) != 0 ||
		(sscanf(output, "bluetoothctl: %d.%d", &major, &minor) != 2 &&
		 sscanf(output, "%d.%d", &major, &minor) != 2) ||
		major <= 0) {
		btlog("Failed to detect bluetoothctl version\n");
		return false;
	}
	bluetoothctl_minor_version = minor;
	bluetoothctl_major_version = major;
	btlog("Detected bluetoothctl version %d.%d\n", major, minor);
	return true;
}

static bool bt_version_gte(int major, int minor) {
	if (bluetoothctl_major_version > major)
		return true;
	if (bluetoothctl_major_version == major && bluetoothctl_minor_version >= minor)
		return true;
	return false;
}

// Device class definitions for parsing
#define COD_MAJOR_MASK 0x1F00
#define GET_MAJOR_CLASS(cod) ((cod & COD_MAJOR_MASK) >> 8)
#define BT_CLASS_AUDIO_VIDEO 0x04
#define BT_CLASS_PERIPHERAL 0x05

typedef struct bt_dev_node {
	char addr[18];
	char name[249];
	BluetoothDeviceType kind;
	struct bt_dev_node* next;
} bt_dev_node_t;

static bt_dev_node_t* discovered_devices = NULL;
static pthread_mutex_t discovered_devices_mtx = PTHREAD_MUTEX_INITIALIZER;
static volatile bool bt_discovering = false;
static volatile bool bt_initialized = false;
static pid_t bt_scan_pid = -1;

// Helper to run a bluetoothctl argv and capture output (5s deadline).
static int bt_run_argv(char* const argv[], char* output, size_t output_len) {
	if (!bt_daemon_alive()) {
		char cmd[BT_CMD_LOG_LEN];
		LOG_warn("bluetoothd not running, skipping command: %s\n", bt_join_argv(argv, cmd, sizeof(cmd)));
		if (output && output_len > 0)
			output[0] = '\0';
		return -1;
	}
	return bt_run_argv_deadline(argv, output, output_len, 5);
}

// One bluetoothctl command of a batch. *alive is the batch's daemon check,
// repeated only after a command timed out: a daemon killed mid-batch then costs
// one timeout, not one per remaining command.
static int bt_batch_argv(bool* alive, char* const argv[], char* output, size_t output_len) {
	if (!*alive) {
		char cmd[BT_CMD_LOG_LEN];
		LOG_warn("bluetoothd not running, skipping command: %s\n", bt_join_argv(argv, cmd, sizeof(cmd)));
		if (output && output_len > 0)
			output[0] = '\0';
		return -1;
	}
	int ret = bt_run_argv_deadline(argv, output, output_len, 5);
	if (ret < 0)
		*alive = bt_daemon_alive();
	return ret;
}

static void bt_add_discovered_device(const char* addr, const char* name, BluetoothDeviceType kind) {
	pthread_mutex_lock(&discovered_devices_mtx);

	bt_dev_node_t* node = discovered_devices;
	while (node) {
		if (strcmp(node->addr, addr) == 0) {
			if (name && name[0] && strcmp(node->name, name) != 0) {
				strncpy(node->name, name, sizeof(node->name) - 1);
				node->name[sizeof(node->name) - 1] = '\0';
			}
			// Update kind if we have better info
			if (kind != BLUETOOTH_NONE) {
				node->kind = kind;
			}
			pthread_mutex_unlock(&discovered_devices_mtx);
			return;
		}
		node = node->next;
	}

	bt_dev_node_t* new_node = (bt_dev_node_t*)malloc(sizeof(bt_dev_node_t));
	if (!new_node) {
		pthread_mutex_unlock(&discovered_devices_mtx);
		return;
	}

	strncpy(new_node->addr, addr, sizeof(new_node->addr) - 1);
	new_node->addr[sizeof(new_node->addr) - 1] = '\0';

	if (name && name[0]) {
		strncpy(new_node->name, name, sizeof(new_node->name) - 1);
		new_node->name[sizeof(new_node->name) - 1] = '\0';
	} else {
		strncpy(new_node->name, addr, sizeof(new_node->name) - 1);
		new_node->name[sizeof(new_node->name) - 1] = '\0';
	}

	new_node->kind = kind;
	new_node->next = discovered_devices;
	discovered_devices = new_node;

	btlog("Added discovered device: %s (%s) kind=%d\n", new_node->addr, new_node->name, kind);
	pthread_mutex_unlock(&discovered_devices_mtx);
}

// The type of a device already on the discovered list, else BLUETOOTH_NONE
static BluetoothDeviceType bt_discovered_kind(const char* addr) {
	BluetoothDeviceType kind = BLUETOOTH_NONE;
	pthread_mutex_lock(&discovered_devices_mtx);
	for (bt_dev_node_t* node = discovered_devices; node; node = node->next) {
		if (strcmp(node->addr, addr) == 0) {
			kind = node->kind;
			break;
		}
	}
	pthread_mutex_unlock(&discovered_devices_mtx);
	return kind;
}

static void bt_clear_discovered_devices(void) {
	pthread_mutex_lock(&discovered_devices_mtx);
	bt_dev_node_t* node = discovered_devices;
	while (node) {
		bt_dev_node_t* next = node->next;
		free(node);
		node = next;
	}
	discovered_devices = NULL;
	pthread_mutex_unlock(&discovered_devices_mtx);
}

static void bt_remove_discovered_device(const char* addr) {
	pthread_mutex_lock(&discovered_devices_mtx);
	bt_dev_node_t** pp = &discovered_devices;
	while (*pp) {
		if (strcmp((*pp)->addr, addr) == 0) {
			bt_dev_node_t* to_free = *pp;
			*pp = (*pp)->next;
			free(to_free);
			pthread_mutex_unlock(&discovered_devices_mtx);
			return;
		}
		pp = &(*pp)->next;
	}
	pthread_mutex_unlock(&discovered_devices_mtx);
}

static BluetoothDeviceType bt_parse_device_class(const char* info_output) {
	// Look for "Class:" line in bluetoothctl info output
	// Format: Class: 0x240404 (audio-card)
	const char* class_line = strstr(info_output, "Class:");
	if (class_line) {
		unsigned int class_val = 0;
		if (sscanf(class_line, "Class: 0x%x", &class_val) == 1) {
			int major = GET_MAJOR_CLASS(class_val);
			if (major == BT_CLASS_AUDIO_VIDEO) {
				return BLUETOOTH_AUDIO;
			} else if (major == BT_CLASS_PERIPHERAL) {
				return BLUETOOTH_CONTROLLER;
			}
		}
	}

	// Also check Icon field as fallback
	const char* icon_line = strstr(info_output, "Icon:");
	if (icon_line) {
		if (strstr(icon_line, "audio") || strstr(icon_line, "headset") || strstr(icon_line, "headphone")) {
			return BLUETOOTH_AUDIO;
		} else if (strstr(icon_line, "input-gaming") || strstr(icon_line, "input-keyboard") || strstr(icon_line, "input-mouse")) {
			return BLUETOOTH_CONTROLLER;
		}
	}

	return BLUETOOTH_NONE;
}

static BluetoothDeviceType bt_get_device_type(bool* alive, const char* addr) {
	char output[4096];

	if (!BtAddr_isValid(addr))
		return BLUETOOTH_NONE;
	char* argv[] = {"bluetoothctl", "info", (char*)addr, NULL};
	if (bt_batch_argv(alive, argv, output, sizeof(output)) == 0) {
		return bt_parse_device_class(output);
	}
	return BLUETOOTH_NONE;
}

/////////////////////////////////

void PLAT_bluetoothInit() {
	if (bt_initialized) // the Bluetooth page calls this each time it opens
		return;

	LOG_info("BT init (generic Linux)\n");
	bt_initialized = true;
	// If BT is on, ensure daemon is running and power on the adapter.
	if (CFG_getBluetooth()) {
		if (!bt_daemon_alive())
			bt_run_init_script("start");
		else
			bt_system_argv((char*[]){"bluetoothctl", "power", "on", NULL});
	}
}

void PLAT_bluetoothDeinit() {
	if (bt_initialized) {
		bt_clear_discovered_devices();
		bt_initialized = false;
	}
}

static pthread_mutex_t bt_scan_pid_lock = PTHREAD_MUTEX_INITIALIZER;

// Ends the background scan PLAT_bluetoothDiscovery starts. The scanner and the toggle thread both call it: the pid
// is taken under a lock, so neither signals a pid the other has just reset. bluetoothctl can ignore SIGTERM when
// bluetoothd has died, so it gets a second to exit and is then killed.
static void bt_kill_scan(void) {
	pthread_mutex_lock(&bt_scan_pid_lock);
	pid_t pid = bt_scan_pid;
	bt_scan_pid = -1;
	pthread_mutex_unlock(&bt_scan_pid_lock);
	if (pid <= 0)
		return;

	kill(-pid, SIGTERM); // its session, once the child has made one
	kill(pid, SIGTERM);	 // the child itself, if it has not yet
	int status = 0;
	for (int i = 0; i < 20; i++) { // up to 1 s
		pid_t r = waitpid(pid, &status, WNOHANG);
		if (r == pid || (r < 0 && errno != EINTR))
			return;
		usleep(50000);
	}
	kill(-pid, SIGKILL);
	kill(pid, SIGKILL);
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
}

void PLAT_bluetoothEnable(bool shouldBeOn) {
	if (shouldBeOn) {
		btlog("Turning BT on...\n");
		// Saved before the script's several seconds: the tg5050 boot and wake jobs power the adapter off when the
		// file still says off.
		CFG_setBluetooth(true);
		// Start the BT stack if not already running, then power on
		bt_run_init_script("start");
	} else {
		btlog("Turning BT off...\n");
		// Saved first: the wake job starts BT again while the file still says on.
		CFG_setBluetooth(false);
		// Stop discovery if active
		if (bt_discovering) {
			bt_system_argv((char*[]){"bluetoothctl", "scan", "off", NULL});
			bt_kill_scan();
			bt_discovering = false;
		}
		// On tg5040 (xradio combo chip), bluetoothd+hciattach must be fully
		// stopped or WiFi throughput drops from ~330 KB/s to ~2 KB/s.
		// On tg5050 (one aic8800 chip for both), keep bluetoothd running and
		// just power off the adapter so bluetoothctl commands don't hang.
		bt_system_argv((char*[]){"bluetoothctl", "power", "off", NULL});
		if (strcmp(PLATFORM, "tg5040") == 0)
			bt_run_init_script("stop");
	}
	bt_enabled_cache_valid = false;
}

bool PLAT_bluetoothDiagnosticsEnabled() {
	return CFG_getBluetoothDiagnostics();
}

void PLAT_bluetoothDiagnosticsEnable(bool on) {
	CFG_setBluetoothDiagnostics(on);
}

void PLAT_bluetoothDiscovery(int on) {
	if (on) {
		btlog("Starting BT discovery.\n");
		bt_clear_discovered_devices();

		// Remove stale devices from BlueZ cache (devices that are neither
		// paired nor connected). This prevents old cached entries from
		// showing up as "Available" when they're no longer in range.
		{
			// Paired+connected addresses to preserve. An incomplete listing
			// would read as "nothing paired" and remove real pairings.
			struct BT_devicePaired keep_list[32];
			bool keep_complete = false;
			int keep_count = bt_list_paired(keep_list, 32, &keep_complete);
			char rm_output[8192];
			if (keep_complete &&
				bt_run_argv((char*[]){"bluetoothctl", "devices", NULL}, rm_output, sizeof(rm_output)) == 0) {
				char* line = strtok(rm_output, "\n");
				while (line) {
					char addr[18] = {0};
					if (BtAddr_parseDeviceLine(line, addr, NULL, 0)) {
						int keep = 0;
						for (int i = 0; i < keep_count; i++) {
							if (strcmp(keep_list[i].remote_addr, addr) == 0) {
								keep = 1;
								break;
							}
						}
						if (!keep)
							bt_system_argv((char*[]){"bluetoothctl", "remove", addr, NULL});
					}
					line = strtok(NULL, "\n");
				}
			}
		}

		// Start scanning in background in its own session so bt_kill_scan can terminate it cleanly.
		bt_kill_scan();
		if (bt_daemon_alive()) {
			pid_t scan = spawn_quiet_vp((char*[]){"bluetoothctl", "--timeout", "60", "scan", "on", NULL}, -1, true);
			pthread_mutex_lock(&bt_scan_pid_lock);
			bt_scan_pid = scan;
			pthread_mutex_unlock(&bt_scan_pid_lock);
		}
		bt_discovering = true;
	} else {
		btlog("Stopping BT discovery.\n");
		bt_system_argv((char*[]){"bluetoothctl", "scan", "off", NULL});
		bt_kill_scan();
		bt_discovering = false;
	}
}

// Paired devices are included: the caller has the paired listing to filter by
int PLAT_bluetoothScan(struct BT_device* devices, int max) {
	if (!PLAT_bluetoothEnabled()) {
		return 0;
	}

	bool alive = bt_daemon_alive();
	char output[8192];
	if (bt_batch_argv(&alive, (char*[]){"bluetoothctl", "devices", NULL}, output, sizeof(output)) != 0) {
		btlog("Failed to get device list\n");
		return 0;
	}

	char* line = strtok(output, "\n");
	while (line) {
		char addr[18] = {0};
		char name[249] = {0};

		// Parse "Device XX:XX:XX:XX:XX:XX Name"
		if (BtAddr_parseDeviceLine(line, addr, name, sizeof(name))) {
			// Get device type — only show audio and controller devices. An
			// unknown type is asked again each scan: the class can arrive later.
			BluetoothDeviceType kind = bt_discovered_kind(addr);
			if (kind == BLUETOOTH_NONE)
				kind = bt_get_device_type(&alive, addr);
			if (kind == BLUETOOTH_AUDIO || kind == BLUETOOTH_CONTROLLER) {
				bt_add_discovered_device(addr, name, kind);
			}
		}
		line = strtok(NULL, "\n");
	}

	int count = 0;
	pthread_mutex_lock(&discovered_devices_mtx);
	bt_dev_node_t* node = discovered_devices;
	while (node && count < max) {
		struct BT_device* device = &devices[count];
		strncpy(device->addr, node->addr, sizeof(device->addr) - 1);
		device->addr[sizeof(device->addr) - 1] = '\0';
		strncpy(device->name, node->name, sizeof(device->name) - 1);
		device->name[sizeof(device->name) - 1] = '\0';
		device->kind = node->kind;

		btlog("Scan result: %s (%s) kind=%d\n", device->addr, device->name, device->kind);
		count++;
		node = node->next;
	}
	pthread_mutex_unlock(&discovered_devices_mtx);

	return count;
}

// Append more bluetoothctl output lines to out (out_size bytes), on a line of their own
static void bt_append_lines(char* out, size_t out_size, const char* more) {
	size_t len = strlen(out);
	if (len > 0 && out[len - 1] != '\n' && len + 1 < out_size) {
		out[len++] = '\n';
		out[len] = '\0';
	}
	strncat(out, more, out_size - len - 1);
}

// Returns -1 when the paired devices couldn't be listed, which is not "nothing paired". *complete also needs the
// connected listing to have run.
static int bt_list_paired(struct BT_devicePaired* paired, int max, bool* complete) {
	*complete = false;
	if (!PLAT_bluetoothEnabled()) {
		return -1;
	}

	// Get list of paired and connected devices. Some controllers (e.g. 8BitDo)
	// use different addresses for pairing vs connection, so a device can be
	// connected without being in the "Paired" list. Include both.
	char output[8192];
	char connected_output[4096];
	bool listed = bt_detect_version();
	bool alive = bt_daemon_alive();
	output[0] = '\0';

	if (listed) {
		char* paired_argv_new[] = {"bluetoothctl", "devices", "Paired", NULL};
		char* paired_argv_old[] = {"bluetoothctl", "paired-devices", NULL};
		char** argv = bt_version_gte(5, 70) ? paired_argv_new : paired_argv_old;
		if (bt_batch_argv(&alive, argv, output, sizeof(output)) != 0) {
			output[0] = '\0';
			listed = false;
		}
	}

	// Also include trusted devices. Our pair flow uses trust + pair, but some
	// devices (e.g. Galaxy Buds, 8BitDo LE) don't complete bonding properly,
	// so they show as Trusted but not Paired. From the user's perspective
	// these are "paired" devices they explicitly added.
	if (listed && bt_version_gte(5, 70)) {
		char trusted_output[4096];
		if (bt_batch_argv(&alive, (char*[]){"bluetoothctl", "devices", "Trusted", NULL}, trusted_output, sizeof(trusted_output)) != 0)
			listed = false;
		else if (trusted_output[0])
			bt_append_lines(output, sizeof(output), trusted_output);
	}
	if (!listed)
		return -1;

	// Also get connected devices and append any that aren't already listed
	if (bt_batch_argv(&alive, (char*[]){"bluetoothctl", "devices", "Connected", NULL}, connected_output, sizeof(connected_output)) != 0)
		listed = false;
	else if (connected_output[0])
		bt_append_lines(output, sizeof(output), connected_output);
	*complete = listed;

	int count = 0;
	char* line = strtok(output, "\n");
	while (line && count < max) {
		char addr[18] = {0};
		char name[249] = {0};

		// Parse "Device XX:XX:XX:XX:XX:XX Name"
		if (BtAddr_parseDeviceLine(line, addr, name, sizeof(name))) {
			// Skip if already in the list (device may be both paired and connected)
			int duplicate = 0;
			for (int i = 0; i < count; i++) {
				if (strcmp(paired[i].remote_addr, addr) == 0) {
					duplicate = 1;
					break;
				}
			}
			if (duplicate) {
				line = strtok(NULL, "\n");
				continue;
			}

			struct BT_devicePaired* device = &paired[count];
			strncpy(device->remote_addr, addr, sizeof(device->remote_addr) - 1);
			device->remote_addr[sizeof(device->remote_addr) - 1] = '\0';
			strncpy(device->remote_name, name, sizeof(device->remote_name) - 1);
			device->remote_name[sizeof(device->remote_name) - 1] = '\0';
			device->is_bonded = true;
			device->rssi = -50; // Default value, actual RSSI requires active connection

			char info_output[4096];
			device->is_connected = (bt_batch_argv(&alive, (char*[]){"bluetoothctl", "info", addr, NULL},
												  info_output, sizeof(info_output)) == 0 &&
									strstr(info_output, "Connected: yes") != NULL);

			btlog("Paired device: %s (%s) connected=%d\n", device->remote_addr, device->remote_name, device->is_connected);
			count++;
		}
		line = strtok(NULL, "\n");
	}

	return count;
}

int PLAT_bluetoothPaired(struct BT_devicePaired* paired, int max) {
	bool complete;
	return bt_list_paired(paired, max, &complete);
}

void PLAT_bluetoothPair(char* addr) {
	if (!BtAddr_isValid(addr))
		return;
	btlog("Pairing with %s\n", addr);

	// Trust first for automatic reconnection
	bt_system_argv((char*[]){"bluetoothctl", "trust", addr, NULL});

	// Pair with built-in NoInputNoOutput agent (auto-accepts confirmation)
	int ret = bt_system_argv((char*[]){"bluetoothctl", "--agent", "NoInputNoOutput", "pair", addr, NULL});
	if (ret != 0) {
		LOG_error("BT pair failed: %d\n", ret);
	}

	bt_system_argv((char*[]){"bluetoothctl", "connect", addr, NULL});

	// Remove from discovered list since it's now paired
	bt_remove_discovered_device(addr);
}

void PLAT_bluetoothUnpair(char* addr) {
	if (!BtAddr_isValid(addr))
		return;
	btlog("Unpairing %s\n", addr);

	bt_system_argv((char*[]){"bluetoothctl", "disconnect", addr, NULL});

	// Remove the device (this unpairs and removes from BlueZ cache)
	int ret = bt_system_argv((char*[]){"bluetoothctl", "remove", addr, NULL});
	if (ret != 0) {
		LOG_error("BT unpair failed\n");
	}

	// Also remove from our internal discovered list
	bt_remove_discovered_device(addr);
}

void PLAT_bluetoothConnect(char* addr) {
	if (!BtAddr_isValid(addr))
		return;
	btlog("Connecting to %s\n", addr);

	int ret = bt_system_argv((char*[]){"bluetoothctl", "connect", addr, NULL});
	if (ret != 0) {
		LOG_error("BT connect failed: %d\n", ret);
	}
	LOG_info("BT connect returned: %d\n", ret);
}

void PLAT_bluetoothDisconnect(char* addr) {
	if (!BtAddr_isValid(addr))
		return;
	btlog("Disconnecting from %s\n", addr);

	int ret = bt_system_argv((char*[]){"bluetoothctl", "disconnect", addr, NULL});
	if (ret != 0) {
		LOG_error("BT disconnect failed: %d\n", ret);
	}
}

bool PLAT_bluetoothConnected() {
	// Use bluetoothctl to detect both classic BT and BLE connections
	char output[2048];
	if (bt_run_argv((char*[]){"bluetoothctl", "devices", "Connected", NULL}, output, sizeof(output)) == 0) {
		// If output contains any "Device " line, something is connected
		return strstr(output, "Device ") != NULL;
	}
	return false;
}


#endif // !NX_DESKTOP
