/*
 * NXRedux GB Link Module
 * Implements GB/GBC Link Cable emulation over WiFi via gambatte core options
 *
 * This module manages gambatte's built-in network serial (HAVE_NETWORK=1)
 * by setting core options programmatically. Unlike GBA Link which handles
 * TCP directly, gambatte manages its own TCP connection - we just configure
 * the core options.
 *
 * Supported features:
 * - Pokemon trading (Red/Blue/Yellow/Gold/Silver/Crystal)
 * - Tetris 2-player
 * - Other link cable games
 */

#define _GNU_SOURCE // For strcasecmp, PTHREAD_MUTEX_RECURSIVE

#include "gblink.h"
#include "minarch.h"
#include "netplay_helper.h"
#include "api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <arpa/inet.h>

// Main GB Link state
static struct {
	GBLinkMode mode;
	GBLinkState state;

	uint16_t port;

	// Hotspot mode
	bool using_hotspot;

	pthread_mutex_t mutex;

	// Initialization flag (to prevent use-after-quit crashes)
	bool initialized;

	// Quitting flag (to skip core option setting during quit)
	bool quitting;
} gl = {0};

// Forward declarations
static void GBLink_disconnect(void);
static void poll_connection_state(void);

//////////////////////////////////////////////////////////////////////////////
// Initialization
//////////////////////////////////////////////////////////////////////////////

void GBLink_init(void) {
	if (gl.initialized) {
		return; // Already initialized
	}

	memset(&gl, 0, sizeof(gl));
	gl.mode = GBLINK_OFF;
	gl.state = GBLINK_STATE_IDLE;
	gl.port = GBLINK_DEFAULT_PORT;

	// Use recursive mutex to prevent deadlock if functions re-acquire lock
	pthread_mutexattr_t attr;
	pthread_mutexattr_init(&attr);
	pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&gl.mutex, &attr);
	pthread_mutexattr_destroy(&attr);

	gl.initialized = true;
}

void GBLink_quit(void) {
	if (!gl.initialized) {
		return; // Already quit or never initialized
	}

	// Set quitting flag to prevent core option changes during shutdown
	// (the core may already be in an invalid state)
	gl.quitting = true;

	// Stop all link activity using fast version
	GBLink_stopAllFast();

	// Handle hotspot cleanup asynchronously
	if (gl.using_hotspot) { // only a host sets it; the link itself may have ended before (sleep)
		stopHotspotAndRestoreWiFiAsync(true);
	}

	gl.initialized = false; // Mark as quit BEFORE destroying mutex
	pthread_mutex_destroy(&gl.mutex);
}

bool GBLink_checkCoreSupport(const char* core_name) {
	// Gambatte supports GB Link via core options (HAVE_NETWORK=1)
	// core_name is derived from the .so filename (e.g., "gambatte" from "gambatte_libretro.so")
	return strcasecmp(core_name, "gambatte") == 0;
}

//////////////////////////////////////////////////////////////////////////////
// Core Option Management
//////////////////////////////////////////////////////////////////////////////

// Set the port option for gambatte
static void GBLink_setCorePort(uint16_t port) {
	char port_str[8];
	snprintf(port_str, sizeof(port_str), "%d", port);
	minarch_setCoreOptionValue(GBLINK_OPTION_PREFIX "network_port", port_str);
}

// "192.168.1.100" is 12 options of one digit each: 1,9,2,1,6,8,0,0,1,1,0,0. All zeros when there is no address.
static void GBLink_setCoreAddress(const char* ip) {
	uint8_t octet[4] = {0};
	if (ip && ip[0] && inet_pton(AF_INET, ip, octet) != 1)
		LOG_warn("GBLink: not an address: %s\n", ip);
	for (int i = 0; i < 12; i++) {
		static const int place[3] = {100, 10, 1};
		char key[64];
		char val[2] = {(char)('0' + octet[i / 3] / place[i % 3] % 10), '\0'};
		snprintf(key, sizeof(key), GBLINK_OPTION_PREFIX "network_server_ip_%d", i + 1);
		minarch_setCoreOptionValue(key, val);
	}
}

// Starts gambatte's listener or its connection. The address goes in the same batch as the mode: the core compares it
// on every option update, and one that comes later would restart the link.
static void GBLink_setCoreLink(const char* mode, const char* ip) {
	minarch_beginOptionsBatch();
	GBLink_setCorePort(gl.port);
	minarch_setCoreOptionValue(GBLINK_OPTION_PREFIX "mode", mode);
	GBLink_setCoreAddress(ip);
	minarch_endOptionsBatch();
	minarch_forceCoreOptionUpdate(); // the core acts on it now
}

// Set gambatte_gb_link_mode to "Not Connected" and reset IP digits
static void GBLink_setCoreOptionsDisconnect(void) {
	// Skip if we're quitting - the core may be in an invalid state
	// and setting options could cause a segfault
	if (gl.quitting) {
		return;
	}

	minarch_beginOptionsBatch();

	minarch_setCoreOptionValue(GBLINK_OPTION_PREFIX "mode", "Not Connected");
	GBLink_setCoreAddress(NULL);

	minarch_endOptionsBatch();
}

//////////////////////////////////////////////////////////////////////////////
// Host Mode
//////////////////////////////////////////////////////////////////////////////

int GBLink_startHost(const char* hotspot_ip, const char* peer_ip) {
	GBLink_init(); // Lazy init
	if (gl.mode != GBLINK_OFF) {
		return -1;
	}

	if (hotspot_ip)
		gl.using_hotspot = true;

	gl.mode = GBLINK_HOST;
	gl.state = GBLINK_STATE_WAITING;

	GBLink_setCoreLink("Network Server", peer_ip);

	return 0;
}

static int stop_host(void) {
	if (gl.mode != GBLINK_HOST)
		return -1;

	// Reset core options and state
	GBLink_disconnect();
	return 0;
}

//////////////////////////////////////////////////////////////////////////////
// Client Mode
//////////////////////////////////////////////////////////////////////////////

int GBLink_connectToHost(const char* ip, uint16_t port) {
	GBLink_init(); // Lazy init
	if (gl.mode != GBLINK_OFF) {
		return -1;
	}

	gl.port = port;

	// Set mode BEFORE GBLink_setCoreLink so log messages during
	// minarch_forceCoreOptionUpdate() are processed correctly
	gl.mode = GBLINK_CLIENT;
	gl.state = GBLINK_STATE_CONNECTING;

	GBLink_setCoreLink("Network Client", ip);

	// If connection succeeded during the core.run(), state will be CONNECTED
	// Otherwise, it stays CONNECTING and we assume gambatte will connect on resume
	if (gl.state != GBLINK_STATE_CONNECTED) {
		gl.state = GBLINK_STATE_CONNECTED; // Assume success - gambatte handles TCP
	}

	return 0;
}

static int stop_client(void) {
	if (gl.mode != GBLINK_CLIENT)
		return -1;

	GBLink_disconnect();
	return 0;
}

//////////////////////////////////////////////////////////////////////////////
// Internal disconnect (resets core options and state)
//////////////////////////////////////////////////////////////////////////////

static void GBLink_disconnect(void) {
	if (!gl.initialized) {
		return; // Already quit - mutex is destroyed
	}

	pthread_mutex_lock(&gl.mutex);

	// Reset core options and force gambatte to process them
	GBLink_setCoreOptionsDisconnect();
	if (!gl.quitting) {
		minarch_forceCoreOptionUpdate();
	}

	// Reset state
	gl.mode = GBLINK_OFF;
	gl.state = GBLINK_STATE_DISCONNECTED;

	pthread_mutex_unlock(&gl.mutex);
}

void GBLink_stopAllFast(void) {
	if (gl.mode == GBLINK_OFF)
		return;

	if (gl.mode == GBLINK_HOST) {
		stop_host();
	} else if (gl.mode == GBLINK_CLIENT) {
		stop_client();
	}
}

//////////////////////////////////////////////////////////////////////////////
// Status Functions
//////////////////////////////////////////////////////////////////////////////

bool GBLink_isConnected(void) {
	if (!gl.initialized)
		return false;
	poll_connection_state(); // refresh from the socket table (throttled, self-locking)
	pthread_mutex_lock(&gl.mutex);
	bool connected = (gl.state == GBLINK_STATE_CONNECTED);
	pthread_mutex_unlock(&gl.mutex);
	return connected;
}

static void set_connected(bool connected) {
	if (!gl.initialized)
		return;

	pthread_mutex_lock(&gl.mutex);

	if (connected) {
		// Only update if we're in a mode that expects connection
		if (gl.mode == GBLINK_HOST && gl.state == GBLINK_STATE_WAITING) {
			gl.state = GBLINK_STATE_CONNECTED;
		} else if (gl.mode == GBLINK_CLIENT && gl.state != GBLINK_STATE_CONNECTED) {
			gl.state = GBLINK_STATE_CONNECTED;
		}
	} else {
		// Connection lost
		if (gl.state == GBLINK_STATE_CONNECTED) {
			if (gl.mode == GBLINK_HOST) {
				// Host goes back to waiting
				gl.state = GBLINK_STATE_WAITING;
			} else {
				// Client fully disconnects
				gl.state = GBLINK_STATE_DISCONNECTED;
			}
		}
	}

	pthread_mutex_unlock(&gl.mutex);
}

//////////////////////////////////////////////////////////////////////////////
// Connection State Polling
//////////////////////////////////////////////////////////////////////////////

// gambatte owns the GB Link TCP socket (we only set its mode/port via core
// options), so we observe the connection by inspecting the kernel socket table
// for an ESTABLISHED connection on `port`.
static bool gblink_tcp_established_on_port(uint16_t port) {
	const char* files[] = {"/proc/net/tcp", "/proc/net/tcp6"};
	for (int f = 0; f < 2; f++) {
		FILE* fp = fopen(files[f], "r");
		if (!fp)
			continue;
		char line[512];
		if (fgets(line, sizeof(line), fp)) { // skip header row
			unsigned local_port, rem_port, st;
			while (fgets(line, sizeof(line), fp)) {
				// Columns: sl local_addr:PORT rem_addr:PORT st ... (addr/port in hex)
				if (sscanf(line, "%*d: %*[0-9A-Fa-f]:%x %*[0-9A-Fa-f]:%x %x",
						   &local_port, &rem_port, &st) == 3) {
					// st 0x01 == TCP_ESTABLISHED. Host: local port == our port;
					// client: remote port == our port. LISTEN/TIME_WAIT won't match.
					if (st == 0x01 && (local_port == port || rem_port == port)) {
						fclose(fp);
						return true;
					}
				}
			}
		}
		fclose(fp);
	}
	return false;
}

// Poll gambatte's link socket and feed the state machine. Throttled (~0.5s) so
// it is cheap to call every frame and from the menu/wait loops.
static void poll_connection_state(void) {
	if (!gl.initialized || gl.mode == GBLINK_OFF)
		return;

	static uint64_t last_us = 0;
	struct timeval tv;
	gettimeofday(&tv, NULL);
	uint64_t now = (uint64_t)tv.tv_sec * 1000000ULL + tv.tv_usec;
	if (last_us && (now - last_us) < 500000ULL)
		return; // ~0.5s throttle
	last_us = now;

	set_connected(gblink_tcp_established_on_port(gl.port));
}
