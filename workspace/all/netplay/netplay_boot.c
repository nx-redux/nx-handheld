// netplay_boot.c - boot-time netplay engine start for wizard-launched sessions.
//
// The pre-launch wizard (netplay.elf, run via netplay-prelaunch.sh from the
// pak's launch.sh) does all interactive setup: network (hotspot/WiFi), peer
// discovery, handshake. It hands the result to minarch as environment
// variables; this module turns them into a running link-engine session
// before the first frame, replacing the deleted in-game Host/Join menus.
// Env-based on purpose: /tmp/netplay_session can survive an OSD/power-quit,
// env vars cannot, so a stale session file never starts netplay.

#include "netplay_boot.h"
#include "netplay_helper.h"
#include "netplay.h"
#include "netplay_core_rules.h"
#include "gbalink.h"
#include "gbalink_mode.h"
#include "gblink.h"
#include "wifi_direct.h" // WIFI_DIRECT_HOTSPOT_IP macro only, no link dependency on wifi_direct.c
#include "api.h"
#include <SDL2/SDL.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "minarch.h"
#include "ma_menu.h"

// The host boots its core and binds its listen socket while the client does
// the same; whoever is slower decides the gap. A booting host refuses at once,
// so 20 x 500ms rides out even a slow-booting core (PS BIOS). A host that has
// left the network answers nothing and each attempt takes its full 5 s: the
// total stops those.
#define BOOT_CONNECT_ATTEMPTS 20
#define BOOT_CONNECT_DELAY_MS 500
#define BOOT_CONNECT_TOTAL_MS 25000

// Message for the caller's failure dialog; NULL = the generic one.
static const char* boot_error;

const char* NetplayBoot_lastError(void) {
	return boot_error;
}

static int boot_start_host(LinkType type, const char* core_name, const char* hotspot_ip, const char* peer_ip) {
	switch (type) {
	case LINK_TYPE_GBALINK: {
		// The host's link mode, synced to the client; NULL for cores without one
		const char* key = gbalink_link_mode_key(core_name);
		return GBALink_startHost(hotspot_ip, key ? minarch_getCoreOptionValue(key) : NULL, peer_ip);
	}
	case LINK_TYPE_GBLINK:
		return GBLink_startHost(hotspot_ip); // gambatte's own listener: no peer filter
	default:
		return Netplay_startHost(hotspot_ip, peer_ip);
	}
}

static int boot_connect_once(LinkType type, const char* peer_ip) {
	switch (type) {
	case LINK_TYPE_GBALINK:
		return GBALink_connectToHost(peer_ip, GBALINK_DEFAULT_PORT);
	case LINK_TYPE_GBLINK:
		return GBLink_connectToHost(peer_ip, GBLINK_DEFAULT_PORT);
	default:
		return Netplay_connectToHost(peer_ip, NETPLAY_DEFAULT_PORT);
	}
}

int NetplayBoot_startFromEnv(const char* core_name) {
	boot_error = NULL;
	const char* role = getenv("NETPLAY_ROLE");
	if (!role || !role[0])
		return 0; // plain launch

	const char* peer_ip = getenv("NETPLAY_PEER_IP");
	const char* mode = getenv("NETPLAY_MODE");
	bool hotspot = mode && strcmp(mode, "hotspot") == 0;

	CoreLinkSupport support = checkCoreLinkSupport(core_name);
	if (!support.show_netplay) {
		// Packaging bug: a netplay marker shipped in a pak whose core has no
		// link backend. Fail loudly rather than strand the peer.
		LOG_error("NetplayBoot: NETPLAY_ROLE=%s but core %s has no link support\n", role, core_name);
		return -1;
	}
	LinkType type = support.has_netpacket ? LINK_TYPE_GBALINK
					: support.has_gblink  ? LINK_TYPE_GBLINK
										  : LINK_TYPE_NETPLAY; // netpacket (GBA) > gblink > generic netplay

	// Off the USB Cable mGBA links only in one of the Wi-Fi modes, which not
	// every game has, and only with a peer that knows them. The wizard only
	// offers it then; this catches a stale or hand-made env.
	if (type == LINK_TYPE_GBALINK && !gbalink_transport_ok(core_name, mode, getenv("NETPLAY_CAPS"), getenv("NETPLAY_PEER_CAPS"))) {
		LOG_error("NetplayBoot: mGBA link needs the USB Cable for this game (NETPLAY_MODE=%s)\n", mode ? mode : "NULL");
		boot_error = "mGBA link needs the USB Cable for this game";
		return -1;
	}

	if (type == LINK_TYPE_NETPLAY)
		Netplay_setPresyncFrames(NetplayRules_presyncFrames(core_name));

	if (strcmp(role, "host") == 0)
		// the wizard's paired joiner; both engines are two-player, so it is the only one to accept
		return boot_start_host(type, core_name, hotspot ? WIFI_DIRECT_HOTSPOT_IP : NULL, peer_ip);

	if (!peer_ip || !peer_ip[0]) {
		LOG_error("NetplayBoot: client launch with no NETPLAY_PEER_IP\n");
		return -1;
	}
	Menu_notice("Connecting...", "Waiting for the other player.", 0);
	uint32_t start = SDL_GetTicks();
	for (int attempt = 0; attempt < BOOT_CONNECT_ATTEMPTS && SDL_GetTicks() - start < BOOT_CONNECT_TOTAL_MS; attempt++) {
		if (attempt)
			SDL_Delay(BOOT_CONNECT_DELAY_MS);
		int rc = boot_connect_once(type, peer_ip);
		if (rc == 0)
			return 0;
		if (type == LINK_TYPE_GBALINK && rc == GBALINK_CONNECT_NEEDS_RELOAD && gbalink_link_mode_key(core_name)) {
			// Host runs a different link mode: adopt it for this session
			// (the saved config keeps the joiner's own), reload the core with
			// the new mode, then reconnect. The engine getters/appliers live in
			// gbalink.c.
			GBALink_applyPendingLinkMode();
			GBALink_disconnect();
			minarch_reloadGame();
			start = SDL_GetTicks(); // the host is there: the reload's time doesn't count
		}
	}
	LOG_error("NetplayBoot: could not reach host %s in %u ms\n", peer_ip, (unsigned)(SDL_GetTicks() - start));
	return -1;
}
