/*
 * NX Redux Netplay Helper Module Implementation
 *
 * The interactive host/join UI is the pre-launch wizard's
 * (workspace/all/netplay-wizard/). This is the in-game support surface:
 * link-support detection, session-active checks, quit-time cleanup, and the
 * async hotspot teardown used by the engine backends.
 */

#include "netplay_helper.h"
#include "netplay.h"
#include "gbalink.h"
#include "gblink.h"
#include "api.h"
#ifdef HAS_WIFIMG
#include "wifi_direct.h"
#endif
#include <string.h>
#include <stdlib.h>
#include <pthread.h>

#include "core_netplay.h"

//////////////////////////////////////////////////////////////////////////////
// Async Hotspot Stop + WiFi Restore
//////////////////////////////////////////////////////////////////////////////

// Structure for async hotspot stop + WiFi restore
typedef struct {
	bool stop_hotspot; // true if host (need to call WIFI_direct_stopHotspot)
} HotspotStopArgs;

static void* hotspot_stop_thread(void* arg) {
	HotspotStopArgs* args = (HotspotStopArgs*)arg;

#ifdef HAS_WIFIMG
	if (args->stop_hotspot) {
		WIFI_direct_stopHotspot();
	}

	// Forget every saved hotspot network (this session's plus any left behind by
	// earlier sessions that didn't tear down cleanly), and re-enable other networks
	// so wpa_supplicant.conf doesn't accumulate stale NXRedux-* entries over time.
	WIFI_direct_forgetAllHotspots();

	WIFI_direct_restorePreviousConnection();
#endif

	free(args);
	return NULL;
}

void stopHotspotAndRestoreWiFiAsync(bool is_host) {
	HotspotStopArgs* args = malloc(sizeof(HotspotStopArgs));
	if (!args) {
		LOG_error("stopHotspotAndRestoreWiFiAsync: failed to allocate args\n");
		return;
	}

	args->stop_hotspot = is_host;

	// Spawn detached thread
	pthread_t thread;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

	if (pthread_create(&thread, &attr, hotspot_stop_thread, args) != 0) {
		LOG_error("stopHotspotAndRestoreWiFiAsync: failed to create thread\n");
		free(args);
	}

	pthread_attr_destroy(&attr);
}

//////////////////////////////////////////////////////////////////////////////
// Link Support / Session State
//////////////////////////////////////////////////////////////////////////////

int Multiplayer_isActive(void) {
	// CoreNetplay: a session the core runs itself (flycast GGPO); see core_netplay.h
	return GBALink_isConnected() || GBLink_isConnected() || Netplay_isConnected() || CoreNetplay_isActive();
}

CoreLinkSupport checkCoreLinkSupport(const char* core_name) {
	CoreLinkSupport support = {false, false, false};

	if (Netplay_checkCoreSupport(core_name)) {
		support.show_netplay = true;
	}
	if (GBALink_checkCoreSupport(core_name)) {
		support.has_netpacket = true;
		support.show_netplay = true;
	}
	if (GBLink_checkCoreSupport(core_name)) {
		support.has_gblink = true;
		support.show_netplay = true;
	}

	return support;
}

//////////////////////////////////////////////////////////////////////////////
// Link Cleanup
//////////////////////////////////////////////////////////////////////////////

bool Netplay_closeLink(void) {
	if (GBALink_isConnected())
		GBALink_disconnect();
	else if (GBLink_isConnected())
		GBLink_stopAllFast();
	else
		return false;
	return true;
}

void Netplay_quitAll(void) {
	GBLink_quit();
	GBALink_quit();
	Netplay_quit();
}
