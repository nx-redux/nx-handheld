/*
 * NXRedux GB Link Module
 * Implements GB/GBC Link Cable emulation over WiFi via gambatte core options
 *
 * This module manages gambatte's built-in network serial (HAVE_NETWORK=1)
 * by setting core options programmatically. Gambatte handles the actual
 * TCP connection internally - this module sets its link mode and IP options.
 *
 * Unlike GBA Link (which uses netpacket callbacks), GB Link:
 * - Gambatte manages TCP connection internally (port 56400)
 * - We set gambatte_gb_link_mode and IP digit options
 * - Each device runs its own save file
 */

#ifndef GBLINK_H
#define GBLINK_H

#include <stdint.h>
#include <stdbool.h>

#define GBLINK_DEFAULT_PORT 56400

// gambatte's link options: the mode, the port and the 12 digits of the address. They belong to a session: minarch
// neither saves them nor reads them from a cfg, where they would cut a session or start one in a plain launch.
#define GBLINK_OPTION_PREFIX "gambatte_gb_link_"

typedef enum {
	GBLINK_OFF = 0,
	GBLINK_HOST,
	GBLINK_CLIENT
} GBLinkMode;

typedef enum {
	GBLINK_STATE_IDLE = 0,
	GBLINK_STATE_WAITING,	 // Host waiting for client
	GBLINK_STATE_CONNECTING, // Client connecting to host
	GBLINK_STATE_CONNECTED,	 // Connected
	GBLINK_STATE_DISCONNECTED,
	GBLINK_STATE_ERROR
} GBLinkState;

// Initialize/cleanup
void GBLink_init(void);
void GBLink_quit(void);

// Check if a core supports GB Link (link cable via gambatte)
// core_name is derived from the .so filename (e.g., "gambatte" from "gambatte_libretro.so")
// Returns true if supported (gambatte)
bool GBLink_checkCoreSupport(const char* core_name);

// Host mode (sets gambatte_gb_link_mode = "Network Server")
// hotspot_ip: NULL in WiFi mode; otherwise GBLink_quit also stops the hotspot.
// peer_ip (the wizard's NETPLAY_PEER_IP) is the only address the core lets in; NULL or "" lets anyone in.
int GBLink_startHost(const char* hotspot_ip, const char* peer_ip);

// Client mode (sets gambatte_gb_link_mode = "Network Client" + IP options)
int GBLink_connectToHost(const char* ip, uint16_t port);

// Stop all GB Link activity
// Use this for clean shutdown before quit
void GBLink_stopAllFast(void);

// Whether gambatte's link socket is up, from the kernel socket table. Throttled, so
// it is safe to call every frame and from the menu/wait loops.
bool GBLink_isConnected(void);

#endif /* GBLINK_H */
