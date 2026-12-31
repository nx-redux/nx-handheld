#ifndef WIZARD_H
#define WIZARD_H

#include <stdbool.h>

#include "sdl.h"
#include "network_common.h"
#include "wifi_direct.h"

#define WIZ_TCP_PORT 55440
#define WIZ_UDP_PORT 55441
#define WIZ_MAGIC 0x4E58575Au /* "NXWZ" — NXRedux wizard */
#define WIZ_RSYNC_PORT 18731
#define WIZ_SESSION_PATH_DEFAULT "/tmp/netplay_session"
#define WIZ_RSYNC_CONF "/tmp/netplay_rsyncd.conf"
#define WIZ_RSYNC_PID "/tmp/netplay_rsyncd.pid"
#define WIZ_RSYNC_LOG "/tmp/netplay_rsyncd.log"
#define WIZ_MAX_PATTERNS 8

#include "wiz_caps.h"
#include "wiz_proto.h" // WIZ_PROTO_VERSION

typedef struct {
	const char* game;					 // --game (required in wizard mode)
	const char* serve_dir;				 // --serve-dir (optional; host offers sync)
	const char* fetch_to;				 // --fetch-to (optional; client accepts sync)
	char patterns[WIZ_MAX_PATTERNS][64]; // parsed --fetch-files
	int pattern_count;
	const char* session_path; // --session-file (default WIZ_SESSION_PATH_DEFAULT)
	bool cleanup;			  // --cleanup
	bool crashed;			  // --crashed (with --cleanup: a signal ended the wizard)
	int max_players;		  // --max-players (2..4, default 2). >2 enables multi-join.
	const char* caps;		  // --caps (optional; traded with the peer, see wiz_caps.h)
	unsigned modes;			  // --modes (default WIZ_MODES_ALL), see wiz_modes.h
} WizArgs;

typedef struct {
	char role[8]; // "host" | "client"
	char peer_ip[16];
	char mode[8];						  // "hotspot" | "wifi" | "usb"
	char prev_ssid[WIFI_DIRECT_SSID_MAX]; // SSID to restore on cleanup ("" = none)
	int player_num;						  // this device's player number (1..4); host = 1
	int num_players;					  // total players in the session (2..4)
	char peer_caps[WIZ_CAPS_MAX];		  // the peer's --caps token ("" = none), see wiz_caps.h
} WizSession;

// All int returns below: 0 = ok, -1 = error (message already drawn by the
// callee), -2 = user cancelled (B).

// wizard.c
// Owned by wizard.c's main(); the ported wifi/net/sync code draws on it.
extern SDL_Surface* wiz_screen;

// wizard_session.c
// caps: our --caps token (NULL = none), written as NETPLAY_CAPS beside the
// peer's NETPLAY_PEER_CAPS so minarch sees both.
int wizard_write_session(const char* path, const WizSession* s, const char* game, const char* caps);
int wizard_read_session(const char* path, WizSession* s);

// wizard_wifi.c
// The hotspot SSID minus LINK_HOTSPOT_SSID_PREFIX, filled by wiz_hotspot_start()
// and rendered on the host's waiting screen. Empty until then.
extern char wiz_hotspot_code[8];

int wiz_wifi_ensure_connected(WizSession* s); // WiFi mode, both roles
int wiz_hotspot_start(WizSession* s);		  // hotspot host
int wiz_hotspot_join(WizSession* s);		  // hotspot client
// wizard_net_host.c
int wiz_host_rendezvous(const WizArgs* a, WizSession* s); // wait+handshake(+sync serve)
// wizard_net_client.c
int wiz_client_rendezvous(const WizArgs* a, WizSession* s);
// wizard_usb.c
int wiz_usb_link_up(WizSession* s); // 0 linked (s->peer_ip set), -1 error (message drawn), -2 cancelled
void wiz_usb_link_stop(void);		// usblink.elf stop; idempotent, bounded (~2 s)
bool wiz_usb_link_may_be_up(void);	// /tmp/usblink.pid exists (live or stale)
// wizard_sync.c
int wiz_sync_serve_start(const char* serve_dir, const char* client_ip);
void wiz_sync_serve_stop(void);
int wiz_sync_pull(const char* host_ip, const char* fetch_to,
				  char names[][64], int name_count);
#endif
