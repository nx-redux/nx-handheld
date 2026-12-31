// Teardown of a netplay session's network state, and the headless --cleanup run.

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "api.h"
#include "config.h"
#include "wifi_direct.h"
#include "wizard.h"
#include "wizard_teardown.h"

//////////////////////////////////
// Teardown
//////////////////////////////////
//
// Everything below undoes network state, and none of it draws: --cleanup runs
// headless (no GFX_init, no SDL), so SDL_Delay() is usleep() here and the
// callers that do have a screen draw their own message before calling in.

// WIFI_connectPass()'s own ceiling: its 10 s association wait (wifi_wpa.c,
// WIFI_CONNECT_WAIT_MS) plus the wpa_cli round trips around it. It cannot be
// interrupted once entered, so it is not started unless this much budget
// remains — otherwise the deadline would be a suggestion rather than a bound.
#define WIZ_CONNECT_WORST_MS 12000

// wpa_supplicant does not answer the instant wifi_init.sh returns, and every
// wpa_cli call in the reconnect would quietly fail until it does. Short,
// because in both arms the supplicant is already there: on the host arm
// wifi_init.sh start has just launched it (tg5050's script even verifies with
// pidof before returning), and on the client arm it never stopped. This covers
// the socket appearing after the process does, not a stack that is still coming
// up from cold.
#define WIZ_SUPPLICANT_TIMEOUT_MS 2000
#define WIZ_SUPPLICANT_POLL_US 250000

// How long the INTERACTIVE teardown waits for the reconnect's backgrounded
// udhcpc to land a lease, and how often it looks. Only ever spent when
// WIFI_connectPass() actually ran — see wiz_restore_prev_ssid().
#define WIZ_RESTORE_SETTLE_MS 2000
#define WIZ_RESTORE_POLL_MS 250

// The CHEAP "is there an IPv4 address on wlan0" test: one shell, three procs.
// Deliberately not WIFI_direct_getIP(), which goes through PLAT_wifiConnection
// (wifi_wpa.c) — a wpa_cli status, an ip/grep/cut pipeline and an
// iw call, ~8 processes per look. At 250 ms polling that difference is seconds
// of pure fork overhead inside a budget measured in seconds.
#define WIZ_HAVE_IP_CMD "ip -4 addr show wlan0 2>/dev/null | grep -q 'inet '"

// Monotonic milliseconds. NOT SDL_GetTicks(): --cleanup never initialises SDL.
uint32_t wiz_now_ms(void) {
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000);
}

// Everything from here to the end of wiz_restore_prev_ssid() exists to undo
// hotspot/WiFi-association state.

// Signed difference, so the comparison survives the uint32 wrap (same idiom as
// wizard_sync.c's wiz_pull_one()).
static bool wiz_past(uint32_t deadline) {
	return (int32_t)(wiz_now_ms() - deadline) >= 0;
}

// Presence test for the AP address WIFI_direct_startHotspot() puts on wlan0.
// Every byte is a compile-time constant (the address is wifi_direct.h's), and
// wlan0 is the interface wifi_direct.c hosts on, hardcoded there for the same
// single-radio reason. The trailing '/' is load-bearing: it is what stops
// "inet 10.0.0.10/24" — a CLIENT's lease from a host's udhcpd, which serves
// 10.0.0.10-50 — from reading as the host address 10.0.0.1.
#define WIZ_HOTSPOT_IP_CMD \
	"ip -4 addr show wlan0 2>/dev/null | grep -q 'inet " WIFI_DIRECT_HOTSPOT_IP "/'"

static bool wiz_hostapd_running(void) {
	return system("pidof hostapd > /dev/null 2>&1") == 0;
}

static bool wiz_hotspot_ip_present(void) {
	return system(WIZ_HOTSPOT_IP_CMD) == 0;
}

/*
 * A netplay AP that no session file accounts for — the STRICT test, BOTH marks.
 *
 * Used wherever nothing has said this device hosted: the two entry points
 * (--cleanup and the start-up heal) run it before they even look for a session
 * file, and the corrupt-session arm relies on that same call. Both marks are
 * required because a lone hostapd could belong to the stock AP vif some
 * firmware brings up at boot (see the wlan1 note in wiz_hotspot_join()), which
 * is not ours to kill; pairing it with an address test that is wlan0-specific
 * and 10.0.0.1-specific excludes that vif (it lives on wlan1, see
 * WIFI_direct_startHotspot()) and excludes a
 * client's 10.0.0.10-50 lease.
 *
 * WHAT THIS DELIBERATELY MISSES, stated because the loose test in
 * wiz_stop_hotspot() catches it and this one does not: an AP whose hostapd
 * CRASHED but whose address and udhcpd survive. Dropping the hostapd mark to
 * catch it would make the test "10.0.0.1 is on wlan0", which fires on a home
 * network that happened to lease this device 10.0.0.1 — a full WiFi-stack
 * restart on a device that never went near netplay. A crashed hostapd is not
 * broadcasting, so what it leaves behind is a stale address rather than a live
 * AP; the false positive is the worse of the two, so this sacrifices the catch.
 * wiz_stop_hotspot() can afford the loose test only because its caller already
 * knows from the session file that this device hosted.
 */
bool wiz_orphan_ap_present(void) {
	return wiz_hostapd_running() && wiz_hotspot_ip_present();
}

/*
 * Everything WIFI_direct_stopHotspot() does when its hotspot_active flag is
 * true, for the case where that flag is false because ANOTHER PROCESS started
 * the AP.
 *
 * The flag (wifi_direct.c's hotspot_active) is process-local, and the wizard's teardown is
 * usually not running in the process that hosted: `netplay.elf --cleanup` is a
 * fresh process launch.sh starts after the game exits, and the start-up heal is
 * the NEXT wizard. In both, WIFI_direct_stopHotspot() sees a false flag and
 * returns 0 without touching a hostapd that is very much alive — the AP would
 * outlive the session that created it, which is the one thing --cleanup exists
 * to prevent.
 *
 * Runs the same WIFI_direct_stopAP() as WIFI_direct_stopHotspot(). The alternative — teaching
 * WIFI_direct_stopHotspot() to treat a live hostapd as an active hotspot, which
 * would delete this function — also changes behaviour for minarch's netplay.c,
 * gblink.c and gbalink.c, which the wizard should not change.
 */
void wiz_stop_hotspot_orphan(void) {
	WIFI_direct_stopAP();

	// Hands wlan0 back to the client stack: wifi_init.sh start restarts
	// wpa_supplicant, which reassociates to a saved network on its own. Also
	// what makes the CFG_init() in run_cleanup() mandatory — see there.
	WIFI_enable(true);
	usleep(500000);
}

// The host's half of a hotspot teardown, wherever it runs.
static void wiz_stop_hotspot(void) {
	// Whether the library call is about to do the work — and, because that flag
	// is process-local, also the exact test for "this is the process that
	// hosted". Captured BEFORE the call, which resets it.
	bool was_ours = WIFI_direct_isHotspotActive();

	// Does the whole job when was_ours. A no-op in every other process.
	WIFI_direct_stopHotspot();

	// !was_ours is load-bearing, not defensive. WIFI_direct_stopHotspot() ends
	// in WIFI_enable(true), i.e. wifi_init.sh start — on a
	// platform whose wifi_init brings up its own AP vif with a hostapd, probing
	// afterwards would read state that call just CREATED, and the orphan stop
	// would then kill the stock AP, down the wlan0 wpa_supplicant had just been
	// given, and pay a second full stack restart. On the most-travelled path
	// (the in-wizard cancel). So the probe only ever runs in a process
	// that did not host.
	//
	// There, EITHER mark is enough, because the caller already knows from the
	// session file that this device hosted: a live hostapd is ours (startHotspot
	// kills any other first), and the AP address still on
	// wlan0 means the client stack never came back even if hostapd has since
	// died on its own — the case wiz_orphan_ap_present()'s strict test gives up.
	if (!was_ours && (wiz_hostapd_running() || wiz_hotspot_ip_present()))
		wiz_stop_hotspot_orphan();
}

/*
 * Put the association back the way the wizard found it. "" = nothing to
 * restore; note that the radio's POWER state is deliberately never restored
 * (the ruling is recorded above wiz_wifi_ready() in wizard_wifi.c).
 *
 * WIFI_direct_connect() is NOT used here, and that is this function's whole
 * shape. It ends in wifi_acquire_dhcp() (wifi_direct.c), which runs
 * `udhcpc -i wlan0 -n -q -t 6` THREE times — with busybox's default -T 3 that
 * is ~18 s per round against a network that does not answer, i.e. ~55 s of
 * blocking DHCP on top of its own 10 s association poll. That is the right
 * trade when JOINING a host's AP (the session cannot proceed without a lease,
 * and someone is watching a progress screen), and the wrong one here: the
 * session is over, and on --cleanup this runs on launch.sh's exit path with no
 * screen at all, where it would read as a minute-long hang after the game quits.
 *
 * WIFI_connectPass() is the same association without the blocking DHCP: it
 * polls at most 20 x 500 ms for the link (wifi_wpa.c, WIFI_CONNECT_WAIT_MS;
 * a rejected key ends the wait early) and hands the lease to a BACKGROUNDED
 * udhcpc, which keeps working after this process exits. `interactive` then buys a bounded wait for that lease, and only where
 * there is a screen to justify it.
 */
static void wiz_restore_prev_ssid(const char* ssid, bool interactive, uint32_t deadline) {
	char current[WIFI_DIRECT_SSID_MAX];
	bool connected = false;

	if (!ssid || !ssid[0])
		return;

	// Bounded twice: by its own short timeout and by the episode's deadline.
	for (uint32_t waited = 0; waited < WIZ_SUPPLICANT_TIMEOUT_MS && !wiz_past(deadline);
		 waited += WIZ_SUPPLICANT_POLL_US / 1000) {
		if (system("pidof wpa_supplicant > /dev/null 2>&1") == 0)
			break;
		usleep(WIZ_SUPPLICANT_POLL_US);
	}

	// Already there, and on the host arm this is the COMMON case rather than the
	// lucky one: the AP teardown's wifi_init.sh spends ~9 s in a foreground
	// udhcpc, and a wpa_supplicant with every saved network enabled reassociates
	// during it. Otherwise: WiFi mode never left this network, or
	// wizard_wifi.c's own failure paths (wiz_restore_connection(), the two
	// WIFI_direct_restorePreviousConnection calls in wiz_hotspot_join()) already put it
	// back. Reassociating to reach a state we are in already would only cost the
	// game the wait.
	if (WIFI_direct_getCurrentSSID(current, sizeof(current)) != 0 ||
		strcmp(current, ssid) != 0) {
		// Only with room for the whole call: WIFI_connectPass() cannot be
		// interrupted once entered, so starting it with less than its own worst
		// case left would let the episode overrun the deadline by up to 12 s.
		// Skipping it is a graceful degradation rather than a failure — the
		// supplicant this teardown restarted has every saved network enabled
		// (select_network's disable is runtime-only and unsaved,
		// PLAT_wifiConnectPass() in wifi_wpa.c), so it reassociates on its own; what is lost
		// is determinism about WHICH saved network, not connectivity.
		if (!wiz_past(deadline - WIZ_CONNECT_WORST_MS)) {
			// NULL password = "use the saved network". VERIFIED, not assumed:
			// PLAT_wifiConnectPass() (wifi_wpa.c) finds the EXISTING network id
			// for this SSID via wifi_find_network_id() and takes the "using
			// existing network configuration" arm — the
			// stored psk is left alone and the security argument is not read at
			// all on that arm. prev_ssid is by construction a network this
			// device was associated to (wizard_wifi.c's wiz_record_prev_ssid()
			// reads it from the connection info), so that entry exists. This is
			// the same call WIFI_direct_connect() makes, minus its DHCP.
			//
			// SECURITY_WPA2_PSK, not SECURITY_NONE, and only the FALLBACK arm
			// can tell the difference: if wifi_find_network_id() returns -1 —
			// the entry genuinely absent, or one transient `wpa_cli
			// list_networks` failure — control reaches the add-branch, and there
			// SECURITY_NONE would set key_mgmt NONE and save_config
			// it, leaving a PERMANENT open twin of the user's home SSID that
			// wpa_supplicant could then associate to on any open AP announcing
			// that name. With WPA2_PSK neither sub-branch runs: the entry is
			// added with no key material, cannot associate, and is inert. Same
			// argument, same constant, as WIFI_direct_restorePreviousConnection().
			//
			// The saved-network alternative,
			// WIFI_direct_restorePreviousConnection(), cannot be used at all:
			// the SSID it restores is process-local state (wifi_direct.c's
			// hotspot_previous_ssid)
			// that a cleanup process never wrote.
			WIFI_connectPass(ssid, SECURITY_WPA2_PSK, NULL);
			connected = true;
		}
	}

	// WIFI_connectPass() runs select_network, which disables every OTHER saved
	// network for as long as the supplicant lives. It re-enables them itself on
	// both its success and failure paths, but not when the call was skipped
	// above after this session's own hotspot select_network. Cheap, so
	// unconditional.
	WIFI_enableAll();

	// Interactive, and only when the call above actually ran. That gate is the
	// point: WIFI_connectPass()'s backgrounded udhcpc is the ONLY lease-fetcher
	// this function starts, so on the short-circuit path there is nothing to
	// wait for — wifi_init.sh's own udhcpc has already either landed a lease or
	// gone to the background to keep trying, and neither outcome is ours to
	// block on.
	//
	// What the wait buys when it does run: a -2 sends the user back to the mode
	// menu, and a retry that picks WiFi tests
	// `WIFI_direct_isConnected() && wiz_have_ip()` (wiz_wifi_ensure_connected())
	// to skip the picker. It is the difference between that
	// retry being instant and it showing a network list the user did not ask for
	// — which is also why it is not spent headless, where nobody is retrying.
	//
	// A stale 10.0.0.x left over from a hotspot (see wiz_teardown()'s client
	// arm) satisfies this probe and ends the wait early. Harmless: the wait is
	// best-effort, so forfeiting it costs nothing and cannot hang anything.
	if (interactive && connected) {
		for (uint32_t waited = 0; waited < WIZ_RESTORE_SETTLE_MS && !wiz_past(deadline);
			 waited += WIZ_RESTORE_POLL_MS) {
			if (system(WIZ_HAVE_IP_CMD) == 0)
				break;
			usleep(WIZ_RESTORE_POLL_MS * 1000);
		}
	}
}

/*
 * Undo the network state a session set up, as the session file describes it.
 *
 * Safe in a process that set none of it up and safe to call twice: every step
 * either probes the device for what it is about to undo or is idempotent by
 * construction.
 *
 * `interactive` = there is a screen in front of the user (the in-wizard cancel
 * paths). False on --cleanup and on the start-up heal's own reclaim, where the
 * only thing waiting is launch.sh.
 *
 * `deadline` is the episode's hard stop (WIZ_TEARDOWN_BUDGET_MS from the entry
 * point, so an orphan AP stop the caller ran first is inside it too).
 *
 * LATENCY BUDGET. This blocks launch.sh's exit path with no UI when interactive
 * is false, so the cost is stated rather than called "bounded". The dominant
 * term is NOT in this file:
 *
 *   wiz_sync_serve_stop              ~0.1 s  3 forks, no waits
 *   AP down + client stack back     ~10.0 s  200 ms + 500 ms of usleep, and
 *   (host arm)                              between them WIFI_enable(true) =
 *                                           wifi_init.sh start, which is
 *                                           SYNCHRONOUS and ends in a
 *                                           FOREGROUND `udhcpc -i wlan0 -b`
 *                                           (tg5040 :27, tg5050 :79). wlan0 is
 *                                           unassociated at that instant, so
 *                                           that udhcpc only returns when
 *                                           busybox backgrounds it ON LEASEFAIL
 *                                           — ~9 s at the defaults (-t 3
 *                                           discovers, -T 3 s apart). tg5050
 *                                           adds ~0.5 s verifying its
 *                                           wpa_supplicant start, up to 5 s if
 *                                           that retries.
 *     OR forgetAllHotspots (client)  ~0.5 s  4 wpa_cli round trips, no script
 *   supplicant poll                 <=2.0 s  ~1 fork in practice; see the macro
 *   WIFI_connectPass               <=12.0 s  20 x 500 ms assoc poll plus its
 *                                           wpa_cli calls (a rejected key ends
 *                                           it early). DHCP is handed to a
 *                                           BACKGROUNDED udhcpc, not waited on.
 *                                           Skipped entirely with < 12 s left,
 *                                           and skipped on the common host path
 *                                           anyway (the supplicant reassociates
 *                                           during that 9 s above).
 *   WIFI_enableAll                  ~0.1 s
 *   + IP settle                     <=2.3 s  interactive AND connectPass ran
 *   -----------------------------------------------------------------------
 *   headless client                 <=14.7 s
 *   headless host, short-circuited  <=12.8 s
 *   headless host, reconnecting     <=24.3 s  -> CLAMPED to 19 s by `deadline`
 *   interactive host, reconnecting  <=26.6 s  -> CLAMPED to 19 s by `deadline`
 *
 * That last row is why the deadline exists rather than the arithmetic alone.
 * THE ASSUMPTION THE WHOLE TABLE RESTS ON is that busybox `udhcpc -b`
 * backgrounds itself on leasefail instead of retrying in the foreground; if a
 * platform ever ships a udhcpc that does not, wifi_init.sh start never returns and no deadline in
 * this file can help, because the block is inside system(). That is the one
 * thing to check on device.
 *
 * WIFI_direct_connect()'s three blocking udhcpc rounds would make this ~70 s —
 * see wiz_restore_prev_ssid(). Nothing here may add an unbounded wait: the
 * wizard holds PWR_disablePowerOff, so a hang is one the user cannot even
 * switch the device off out of.
 */
void wiz_teardown(const WizSession* s, bool interactive, uint32_t deadline) {
	// Unconditional, and the one part of this that is mandatory for --cleanup:
	// the host's rsyncd is the only piece of the session that can outlive the
	// wizard process. wizard_net_host.c stops it as soon as the client reports back,
	// but a run killed mid-sync leaves it holding port 18731 and serving
	// serve_dir to whoever asks. Idempotent when no daemon was ever started.
	wiz_sync_serve_stop();

	// USB Cable mode: the link daemon is the only thing it set up. Its `stop`
	// also repairs a gadget left linked by a daemon that was killed.
	if (strcmp(s->mode, "usb") == 0) {
		wiz_usb_link_stop();
		return;
	}

	// WiFi mode set nothing up to undo: the picker left the device associated to
	// a real network, which is exactly where it should stay.
	if (strcmp(s->mode, "hotspot") != 0)
		return;

	if (strcmp(s->role, "host") == 0) {
		wiz_stop_hotspot();
	} else {
		// Drops this session's NXRedux-* entry (and any older one) and re-enables
		// the saved networks the join's select_network left disabled.
		//
		// NOTE, so that nobody "fixes" the wrong end of it: this arm can leave a
		// stale 10.0.0.x on wlan0. Nothing here flushes the interface, and the
		// reconnect's lease comes from WIFI_connectPass()'s backgrounded udhcpc
		// (PLAT_wifiConnectPass() in wifi_wpa.c), which — unlike
		// wifi_acquire_dhcp() in wifi_direct.c — does not flush the old address and routes
		// first. Harmless, and deliberately left alone: the AP probes match
		// "10.0.0.1/" exactly, so a client's 10.0.0.10-50 leftover cannot be
		// read as a host AP. Widening those probes to the 10.0.0.x SUBNET to
		// "catch" this would make every client teardown look like an orphaned
		// AP and trigger a full WiFi-stack restart that nothing asked for.
		WIFI_direct_forgetAllHotspots();
	}

	wiz_restore_prev_ssid(s->prev_ssid, interactive, deadline);
}

//////////////////////////////////
// Cleanup mode (headless, no SDL)
//////////////////////////////////

// Leaves a hotspot, joined or half joined, when no session says which network to
// go back to. The join begins by disconnecting and dropping the address, before
// any hotspot is saved, so having no address counts as well. The supplicant picks
// a saved network by itself; the address needs a new DHCP client.
static void wiz_leave_unknown_hotspot(void) {
	bool joined = WIFI_direct_forgetAllHotspots() > 0;

	if (!WIFI_enabled() || (!joined && system(WIZ_HAVE_IP_CMD) == 0))
		return;
	// ended while a hotspot was starting: that begins by stopping the supplicant
	if (system("pidof wpa_supplicant >/dev/null 2>&1") != 0) {
		WIFI_enable(true);
		return;
	}
	WIFI_reconnect();
	system("killall udhcpc 2>/dev/null; ip addr flush dev wlan0; ip route flush dev wlan0; "
		   "udhcpc -i wlan0 -b >/dev/null 2>&1 &");
}

// The teardown for a session file that is no longer live, shared by --cleanup
// and by the start-up heal. Always leaves the file gone.
//
// BOTH callers run wiz_orphan_ap_present()/wiz_stop_hotspot_orphan() before
// calling this, unconditionally, so an AP is already down by the time either
// arm below runs — that hoist is what covers the session-less orphan, and it is
// also what the corrupt arm here leans on instead of probing again.
void wiz_reclaim_session(const char* path, uint32_t deadline) {
	// wizard_read_session only memsets after a successful fopen, so a failed
	// read must not leave the caller looking at stack garbage.
	WizSession session = {0};

	if (wizard_read_session(path, &session) == 0) {
		wiz_teardown(&session, false, deadline);
	} else {
		// No role and no mode to dispatch on: a write cut short by the same
		// power loss that skipped the cleanup, or a file written by hand.
		// Nothing here can know which network to restore, so what is left is
		// the state that needs no session to justify undoing.
		fprintf(stderr, "netplay: session file '%s' is unreadable; "
						"undoing what the device still shows\n",
				path);
		wiz_sync_serve_stop();
		// Cheap and never wrong: it only ever removes NXRedux-*/GBLink-*/GBALink-*
		// entries, which are single-session by construction, and re-enables the
		// saved networks. There is no prev_ssid to restore, so the supplicant's
		// own reassociation is what brings WiFi back.
		wiz_leave_unknown_hotspot();
		// The session may have been a USB Cable one; a stop with no daemon
		// running is a no-op, and with a killed one it is the gadget repair.
		wiz_usb_link_stop();
	}

	// Unconditional: a file that failed to parse has nothing to act on but must
	// still not survive into the next launch.
	if (unlink(path) != 0 && errno != ENOENT)
		fprintf(stderr, "netplay: could not remove session file '%s': %s\n",
				path, strerror(errno));
}

// ALWAYS returns 0. launch.sh runs this on its exit path, and a device that
// could not be tidied up is no reason to fail the exit path of a game that has
// already finished; problems go to stderr instead.
int run_cleanup(const WizArgs* a) {
	bool have_session;
	bool orphan_ap;
	bool orphan_usb;
	uint32_t deadline;

	// BEFORE the session-file test, deliberately: a host killed mid-sync leaves
	// an rsyncd holding port 18731 and serving serve_dir, and it leaves NO
	// session file to find it by — wizard_net_host.c stops the daemon on every path
	// it returns from, so only a kill escapes that, and the session file is
	// written after the rendezvous rather than before it. Shell and files only,
	// so unlike everything below it this is safe ahead of CFG_init(), and it is
	// a no-op when no daemon was ever started.
	wiz_sync_serve_stop();

	have_session = (access(a->session_path, F_OK) == 0);

	// The SAME argument, applied to the higher-stakes leak. The AP exists from
	// wiz_hotspot_start() onwards, the session file only from ST_DONE, and the
	// host's wait screen between them has no wall-clock ceiling by design
	// (the waiting loop in wizard_net_host.c's wiz_host_rendezvous()). A host SIGKILLed in that window leaves hostapd,
	// udhcpd, 10.0.0.1 on wlan0, a dead wpa_supplicant — and nothing naming any
	// of it. The device cannot recover on its own either: hostapd holds wlan0
	// IFF_UP, so the next run's WIFI_direct_ensureReady() (PLAT_wifiEnabled()'s
	// IFF_UP test in wifi_wpa.c, via wiz_wifi_ready()) believes the stack is fine and never restarts
	// it. So this probe is NOT behind the session-file gate.
	orphan_ap = wiz_orphan_ap_present();

	// Same window for USB Cable mode: usblink.elf runs from ST_NETSETUP, the
	// session file only appears at ST_DONE. A pidfile test, no system(); a stale
	// pidfile counts too, since a SIGKILLed daemon can leave the gadget linked.
	orphan_usb = wiz_usb_link_may_be_up();

	// Two cheap system() probes, a pidfile and a missing file: the normal ending of every
	// launch that did not use netplay, and of one that did and was cleaned up
	// already. Nothing was left behind, so nothing below needs to run — not even
	// CFG_init.
	// After a crash a joined hotspot leaves no such trace, only its saved network
	// with every other one switched off, so --crashed always goes on.
	if (!have_session && !orphan_ap && !orphan_usb && !a->crashed)
		return 0;

	// MANDATORY before any WIFI_* call below, and therefore above both of them.
	// Both hotspot teardowns end in WIFI_enable(true) -> CFG_setWifi() ->
	// CFG_sync(), which serialises config.c's in-memory settings over
	// minuisettings.txt, merging every key it knows. In wizard mode GFX_init() ->
	// CFG_init() (gfx_core.c) has loaded that struct from disk first; here nothing
	// has, and syncing the all-zero definition (config.c's `settings`) would
	// silently reset every setting on the device. CFG_init() is the headless
	// load — nextval.c and poweroff_next.c main() use it exactly this way.
	CFG_init(NULL, NULL);

	// One budget for the whole episode, started before the orphan stop because
	// that is where most of it goes (wifi_init.sh start, ~10 s).
	deadline = wiz_now_ms() + WIZ_TEARDOWN_BUDGET_MS;

	// Before the session teardown, not after: with the AP down, wlan0 is back
	// with the client stack, which is what the reconnect inside
	// wiz_reclaim_session() needs. A valid host session runs this arm too — its
	// own wiz_stop_hotspot() then finds nothing left to do and goes straight on
	// to restoring prev_ssid.
	if (orphan_ap)
		wiz_stop_hotspot_orphan();
	// Unconditional: the session file may name a different mode than the
	// daemon was started for. A usb session's teardown stops it again, which
	// is idempotent and costs at most one more gadget rebind.
	if (orphan_usb)
		wiz_usb_link_stop();

	if (have_session)
		wiz_reclaim_session(a->session_path, deadline);
	else if (a->crashed)
		wiz_leave_unknown_hotspot();

	return 0;
}
