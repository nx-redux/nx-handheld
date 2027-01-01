/*
 * NX Redux Netplay Helper Module
 *
 * What minarch needs beside the pre-launch wizard, which owns netplay setup
 * (workspace/all/netplay-wizard/): core link-support detection, session-active
 * checks, quit-time cleanup, and the async hotspot teardown the engine backends
 * (netplay.c / gbalink.c / gblink.c) call on quit.
 */

#ifndef NETPLAY_HELPER_H
#define NETPLAY_HELPER_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

// Link type enum for unified handling of all link types
typedef enum {
	LINK_TYPE_NETPLAY,
	LINK_TYPE_GBALINK,
	LINK_TYPE_GBLINK
} LinkType;

// Result of checking core link support capabilities
typedef struct {
	bool show_netplay;	// true if any link type is supported
	bool has_netpacket; // true if GBALink (netpacket interface) is supported
	bool has_gblink;	// true if GBLink (gambatte network) is supported
} CoreLinkSupport;

// Non-blocking async hotspot stop + WiFi restoration.
// Called by the engine backends on quit to avoid 5-10 second delays.
// is_host: true if we were hosting (need to stop hotspot), false if client (just restore WiFi)
void stopHotspotAndRestoreWiFiAsync(bool is_host);

/**
 * Check if any multiplayer session is active (Netplay, GBALink, or GBLink)
 * @return 1 if any link type is connected, 0 otherwise
 */
int Multiplayer_isActive(void);

/**
 * Check which link types a core supports
 * @param core_name Core name (e.g., "gpsp", "gambatte", "fbneo")
 * @return CoreLinkSupport struct with support flags
 */
CoreLinkSupport checkCoreLinkSupport(const char* core_name);

/**
 * End a link cable session (GBA, Game Boy) and tell the other player; the game goes on alone.
 * Lockstep and core-run sessions are left alone.
 * @return true if there was one
 */
bool Netplay_closeLink(void);

/**
 * Clean up all link sessions (GBLink, GBALink, Netplay)
 * Call before quit to ensure clean shutdown
 */
void Netplay_quitAll(void);

#endif /* NETPLAY_HELPER_H */
