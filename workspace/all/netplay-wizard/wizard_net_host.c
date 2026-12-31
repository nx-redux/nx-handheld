// The host's half of the wizard rendezvous: waiting screen, joiner handshake, save offer and start.

#include <dirent.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>

#include "api.h"
#include "defines.h"
#include "network_common.h"
#include "ui_waiting.h"
#include "utils.h"
#include "wifi_direct.h"
#include "wiz_modes.h"
#include "wiz_proto.h"
#include "wizard.h"
#include "wizard_net_internal.h"

// The client's pull runs outside this protocol (rsync, wizard_sync.c) and only reports
// back when it is done, so its window is much wider than a line's.
#define WIZ_NET_PULL_TIMEOUT_MS 30000

// How long the joiner's player may take to answer the wiz_difference_text()
// question before the seat is free again.
#define WIZ_NET_ANSWER_TIMEOUT_MS 60000

#define WIZ_NET_BROADCAST_INTERVAL_US 1000000

// The host's waiting screen: what the other player needs to type or know
// (hotspot code / local IP) above the instruction and the status line.
// can_start adds A=START, for the multi-join host (max_players > 2): it starts
// the session on its own A press once at least one joiner is in.
static void wiz_net_render_waiting(const char* big, const char* instruction, const char* status, bool can_start) {
	static char* wait_hints[] = {"B", "CANCEL", NULL};
	static char* start_hints[] = {"B", "CANCEL", "A", "START", NULL};
	UI_renderWaitingScreen(wiz_screen, NULL, big, instruction, status, can_start ? start_hints : wait_hints);
	GFX_flip(wiz_screen);
}

// Shorter than a joiner waits for its HELLO: another one may be connecting meanwhile
#define WIZ_NET_VERSION_MS 3000

//////////////////////////////////
// Host
//////////////////////////////////

// Entries of serve_dir that --fetch-files selects, as bare names. Returns the
// count (0 when there is nothing to offer, which skips the sync phase entirely).
static int wiz_collect_serve_files(const WizArgs* a, char names[][WIZ_NET_NAME_MAX]) {
	DIR* dir = opendir(a->serve_dir);
	int n = 0;

	if (!dir)
		return 0;

	struct dirent* entry;
	while (n < WIZ_NET_SYNC_MAX_FILES && (entry = readdir(dir)) != NULL) {
		char path[512];
		struct stat st;

		if (!wiz_name_is_safe(entry->d_name))
			continue;
		if (!wiz_name_matches(entry->d_name, a->patterns, a->pattern_count))
			continue;

		// Regular files only: the protocol offers one name per file and the
		// client pulls them individually, which a directory would not survive.
		snprintf(path, sizeof(path), "%s/%s", a->serve_dir, entry->d_name);
		if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
			continue;

		snprintf(names[n], WIZ_NET_NAME_MAX, "%s", entry->d_name);
		n++;
	}

	closedir(dir);
	return n;
}

// Offer n files and wait for the client to finish pulling them.
// 0 = pulled, 1 = give this client up and go back to waiting, -1 = fatal.
static int wiz_host_serve(const WizArgs* a, WizSession* s, int fd, WizLineReader* r,
						  char names[][WIZ_NET_NAME_MAX], int n) {
	char line[WIZ_NET_LINE_MAX];
	char escaped[WIZ_NET_TOKEN_MAX];
	bool ok;

	if (wiz_sync_serve_start(a->serve_dir, s->peer_ip) != 0) {
		// Tell the client why before dropping it; it has nothing else to go on.
		wiz_send_line(fd, "REJECT sync");
		wiz_net_error("Could not share saves.\n\nPlease try again.");
		return -1;
	}

	ok = (wiz_send_line(fd, "SYNC-READY %d", n) == 0);
	for (int i = 0; ok && i < n; i++) {
		wiz_esc_spaces(names[i], escaped, sizeof(escaped));
		ok = (wiz_send_line(fd, "FILE %s", escaped) == 0);
	}

	if (!ok) {
		wiz_sync_serve_stop();
		return 1;
	}

	// B is off for this window on purpose: the client is mid-pull and tearing
	// the server down under it would leave half a save directory. A client that
	// dropped shows up as the wait timing out.
	int rc = wiz_wait_line(r, line, sizeof(line), WIZ_NET_PULL_TIMEOUT_MS, false, "Sending saves...");
	wiz_sync_serve_stop();

	if (rc != 0 || strcmp(line, "SYNC-DONE") != 0) {
		wiz_net_notice("Save transfer failed.\n\nWaiting for another player...");
		return 1;
	}

	return 0;
}

// The joiner has our HELLO and may be asking its player whether to go on.
// 0 = it stays, 1 = it left (keep waiting), -2 = cancelled.
static int wiz_host_wait_join(const WizArgs* a, WizLineReader* r, const char* joiner_caps) {
	char line[WIZ_NET_LINE_MAX];
	bool game = WizCaps_gameDiffers(a->caps, joiner_caps);
	bool differs = game || WizCaps_biosDiffers(a->caps, joiner_caps);

	// The long wait also without a difference of our own: the joiner decides,
	// and one that left closes the connection.
	int rc = wiz_wait_line(r, line, sizeof(line), WIZ_NET_ANSWER_TIMEOUT_MS, true,
						   !differs ? "Player connected"
						   : game	? "The game versions are different.\n\nWaiting for the other player..."
									: "The BIOS files are different.\n\nWaiting for the other player...");
	if (rc == -2)
		return -2;
	return rc == 0 && strcmp(line, WIZ_NET_JOIN) == 0 ? 0 : 1;
}

// The host half of one accepted connection, up to and INCLUDING the HELLO reply
// and (for --serve-dir) the save-sync phase — but NOT the START.
// The START is sent to every retained joiner at once from wiz_host_start(), so a
// handshaked joiner's reader and IP are handed back to the caller through
// reader_out / ip_out (ip_out must hold at least 16 bytes).
// fd stays owned by the caller.
// 0 = handshaked, 1 = not our peer / dropped (keep waiting),
// -1 = fatal (message drawn), -2 = cancelled.
static int wiz_host_handshake(const WizArgs* a, WizSession* s, int fd,
							  const struct sockaddr_in* peer, int player_num,
							  WizLineReader* reader_out, char* ip_out) {
	char line[WIZ_NET_LINE_MAX];
	char status[96];
	char peer_ip[16] = {0};
	char game[WIZ_NET_TOKEN_MAX];
	char escaped[WIZ_NET_TOKEN_MAX];
	char role[16];
	int version = 0;
	bool any_game = false;

	// Linux does not pass O_NONBLOCK from the listening fd to the accepted one,
	// but POSIX leaves that unspecified and the listener is now non-blocking, so
	// say it outright: wiz_write_all() has no EAGAIN path, and reads here want
	// the blocking + SO_RCVTIMEO pairing that WIZ_NET_TCP_CONFIG sets up.
	int peer_flags = fcntl(fd, F_GETFL, 0);
	if (peer_flags >= 0)
		fcntl(fd, F_SETFL, peer_flags & ~O_NONBLOCK);

	NET_configureTCPSocket(fd, &WIZ_NET_TCP_CONFIG);
	wiz_reader_init(reader_out, fd);

	if (!inet_ntop(AF_INET, &peer->sin_addr, peer_ip, sizeof(peer_ip)))
		return 1;

	snprintf(status, sizeof(status), "Player connected\n%s", peer_ip);

	int rc = wiz_wait_line(reader_out, line, sizeof(line), WIZ_NET_RECV_TIMEOUT_MS, true, status);
	if (rc == -2)
		return -2;
	if (rc != 0)
		return 1; // no HELLO in time: not worth a reply

	if (wiz_parse_hello(line, &version, game, sizeof(game), role, sizeof(role), NULL, &any_game) != 0)
		return 1; // not a wizard peer at all; closing says it better than REJECT

	wiz_unesc_spaces(game);

	const char* reason = wiz_hello_mismatch(version, game, role, a->game, "client", any_game);
	if (reason) {
		// Rejecting is not an error here — the host keeps waiting for the peer
		// it is actually paired with.
		wiz_send_line(fd, "REJECT %s", reason);
		// Said here too: the device to update may be this one.
		if (strcmp(reason, "version") == 0)
			wiz_wait_ms(WIZ_NET_VERSION_MS, false, WIZ_NET_VERSION_TEXT);
		return 1;
	}
	// A different emulator core never syncs (MD's PicoDrive vs GPGX, gpSP vs
	// mGBA on the real cable), so refuse here and say so on both screens; only
	// gpSP and mGBA in the same Wi-Fi link mode, on a transport that keeps it,
	// get through; mGBA off the cable also needs a peer that sent wl=, or it
	// would fall back to the real cable over Wi-Fi. The host keeps waiting on
	// every mode: on WiFi and the hotspot for the players who did pick the
	// same folder, over the cable for the same peer, since a phone whose
	// Emulator is Auto reconnects once with the core this REJECT names.
	char joiner_caps[WIZ_CAPS_MAX];
	WizCaps_find(line, joiner_caps, sizeof(joiner_caps));
	bool usb = strcmp(s->mode, "usb") == 0;
	if (WizCaps_linkMismatch(a->caps, joiner_caps, usb)) {
		char reject[32]; // the joiner parses it with %31s
		char core[WIZ_CAPS_MAX];
		char tag[WIZ_CAPS_MAX];
		char label[96];
		char message[192];

		char own_reason[32];
		bool link_modes = WizCaps_linkReason(a->caps, joiner_caps, usb, reject, sizeof(reject));
		if (!link_modes)
			WizCaps_coreReason(a->caps, reject, sizeof(reject));
		wiz_send_line(fd, "REJECT %s", reject);
		WizCaps_linkReason(joiner_caps, a->caps, usb, own_reason, sizeof(own_reason));
		WizCaps_value(joiner_caps, "core", core, sizeof(core));
		WizCaps_value(joiner_caps, "tag", tag, sizeof(tag));
		WizCaps_coreLabel(core, tag, label, sizeof(label));
		fprintf(stderr, "netplay: player %d at %s runs core '%s' (%s), we run '%s'; refused\n",
				player_num, peer_ip, core, tag, a->caps);
		if (WizCaps_mgbaNeedsWl(a->caps, joiner_caps, usb))
			snprintf(message, sizeof(message), "%s", WIZ_NET_MGBA_WL_TEXT);
		else if (link_modes && !WizModes_singlePeer(s->mode))
			snprintf(message, sizeof(message), "A player whose game links\nin another mode\nwas turned away.");
		else if (link_modes)
			snprintf(message, sizeof(message), "%s", wiz_reject_message(own_reason));
		else if (!WizModes_singlePeer(s->mode))
			snprintf(message, sizeof(message), "A player using\n%s\nwas turned away.", label);
		else
			snprintf(message, sizeof(message), "The other player is using\n%s.\n\n%s", label,
					 WizCaps_hasNetplay(core) ? WIZ_NET_CORE_HINT : WIZ_NET_NO_NETPLAY_TEXT);
		wiz_net_notice(message);
		return 1;
	}
	if (any_game && !wiz_names_equivalent(game, a->game))
		fprintf(stderr, "netplay: player %d at %s runs '%s' (we run '%s'); joined on request\n",
				player_num, peer_ip, game, a->game);

	snprintf(s->peer_caps, sizeof(s->peer_caps), "%s", joiner_caps);
	// pad= goes only to a joiner that sent its own (WizCaps_sessionPad)
	char reply_caps[WIZ_CAPS_MAX];
	const char* sent_caps = a->caps;
	char joiner_pad[8];
	WizCaps_value(joiner_caps, "pad", joiner_pad, sizeof(joiner_pad));
	if (!joiner_pad[0]) {
		WizCaps_without(a->caps, "pad", reply_caps, sizeof(reply_caps));
		sent_caps = reply_caps;
	}
	char caps_field[WIZ_CAPS_MAX + 8];
	WizCaps_field(sent_caps, caps_field, sizeof(caps_field));
	wiz_esc_spaces(a->game, escaped, sizeof(escaped));
	if (wiz_send_line(fd, "HELLO %d %s host %d%s", WIZ_PROTO_VERSION, escaped, player_num, caps_field) != 0)
		return 1;

	int joined = wiz_host_wait_join(a, reader_out, joiner_caps);
	if (joined != 0)
		return joined;

	snprintf(ip_out, 16, "%s", peer_ip);
	// wiz_host_serve() serves from this joiner's directory keyed on s->peer_ip;
	// set it per-joiner. With several joiners (--max-players > 2) the host's own
	// s->peer_ip is unused, so the last joiner's value left here is harmless.
	snprintf(s->peer_ip, sizeof(s->peer_ip), "%s", peer_ip);

	if (a->serve_dir) {
		char names[WIZ_NET_SYNC_MAX_FILES][WIZ_NET_NAME_MAX];
		int n = wiz_collect_serve_files(a, names);

		// Nothing to offer means no sync phase at all: the client reads the next
		// line either way, and starting a file server for zero files is waste.
		if (n > 0) {
			int src = wiz_host_serve(a, s, fd, reader_out, names, n);
			if (src != 0) {
				s->peer_ip[0] = '\0';
				return src;
			}
		}
	}

	return 0;
}

// The joiner table: each handshaked joiner's fd, reader and IP are retained so
// the host can send START to all of them at once. Host is player 1; joiners take
// 2..N by join order.
typedef struct {
	int fd;
	WizLineReader reader;
	char ip[16];
} WizJoiner;

// Hand every joiner the final player count and collect its plain START echo (an
// N-way barrier). 0 = all in, 1 = one of them is gone, -2 = cancelled.
static int wiz_host_start(WizJoiner* joiners, int njoin, int num_players) {
	for (int i = 0; i < njoin; i++)
		if (wiz_send_line(joiners[i].fd, "START %d", num_players) != 0)
			return 1;
	for (int i = 0; i < njoin; i++) {
		char line[WIZ_NET_LINE_MAX];
		int rc = wiz_wait_line(&joiners[i].reader, line, sizeof(line), WIZ_NET_RECV_TIMEOUT_MS, true, "Starting...");
		if (rc == -2)
			return -2;
		if (rc != 0 || strcmp(line, "START") != 0)
			return 1;
	}
	return 0;
}

int wiz_host_rendezvous(const WizArgs* a, WizSession* s) {
	NET_BroadcastTimer broadcast_timer;
	char error_text[128] = {0};
	char big[64];
	bool hotspot = (strcmp(s->mode, "hotspot") == 0);
	bool usb = (strcmp(s->mode, "usb") == 0);
	// One cable joins exactly two devices, whatever --max-players asked for.
	int max_players = usb ? 2 : a->max_players;
	// A copy, not s->peer_ip: wiz_host_handshake() overwrites that per joiner
	// and clears it on failure, and discovery must keep reaching the cable's
	// one peer after a rejected or dropped joiner.
	char usb_peer[16];
	snprintf(usb_peer, sizeof(usb_peer), "%s", s->peer_ip);
	bool dirty = true;
	int result = -1;

	WizJoiner joiners[4];
	int njoin = 0;
	int max_join = max_players - 1;
	int start_now = 0;
	bool break_all = false;

	int listen_fd = NET_createListenSocket(WIZ_TCP_PORT, error_text, sizeof(error_text));
	if (listen_fd < 0) {
		char message[192];
		snprintf(message, sizeof(message), "Could not host.\n\n%s", error_text);
		wiz_net_error(message);
		return -1;
	}

	// NET_createListenSocket leaves the fd blocking, and select() reporting it
	// readable is NOT a promise that accept() will not block: if the peer resets
	// the connection in the gap between the two, Linux drops it from the queue
	// and a blocking accept() waits for the *next* one, which may never come.
	// That hangs this thread — no PAD_poll, no timeout — while wizard.c holds
	// PWR_disableSleep/Autosleep/PowerOff, i.e. a device the user can neither
	// cancel nor switch off. Non-blocking turns that case into an EAGAIN the
	// accept loop below already ignores.
	int listen_flags = fcntl(listen_fd, F_GETFL, 0);
	if (listen_flags >= 0)
		fcntl(listen_fd, F_SETFL, listen_flags | O_NONBLOCK);

	// Discovery is how the WiFi client finds us. The hotspot and USB clients
	// already know the address but still listen for one packet to learn our
	// title (wiz_client_hotspot_peek); a socket we could not create is
	// therefore not fatal there — it only costs that peek — and only costs the
	// list entry in WiFi mode.
	int udp_fd = NET_createBroadcastSocket();
	NET_initBroadcastTimer(&broadcast_timer, WIZ_NET_BROADCAST_INTERVAL_US);

	if (usb) {
		snprintf(big, sizeof(big), "USB");
	} else if (hotspot) {
		snprintf(big, sizeof(big), "%s", wiz_hotspot_code[0] ? wiz_hotspot_code : "????");
	} else {
		char ip[16] = {0};
		if (WIFI_direct_getIP(ip, sizeof(ip)) != 0 || !ip[0])
			NET_getLocalIP(ip, sizeof(ip));
		snprintf(big, sizeof(big), "%s", ip[0] ? ip : "0.0.0.0");
	}

	const char* instruction = usb		? "Connected by USB cable"
							  : hotspot ? "Select this code on the other device"
										: "Other device must be on the same WiFi";

	// No wall-clock ceiling: this screen exists to wait for a person, and B is
	// live every frame. wizard.c holds sleep/power-off off for the whole run,
	// so an abandoned host waits until the battery decides otherwise.
	while (1) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justPressed(BTN_B) || app_quit) {
			result = -2;
			break;
		}

		if (udp_fd >= 0 && NET_shouldBroadcast(&broadcast_timer)) {
			// The cable is a point-to-point link with no broadcast route worth
			// relying on, and the one listener's address is already known.
			if (usb)
				NET_sendDiscoveryTo(udp_fd, usb_peer, WIZ_MAGIC, WIZ_DISCOVERY_VERSION, 0 /* crc unused */,
									WIZ_TCP_PORT, WIZ_UDP_PORT, a->game, WIZ_NET_LINK_MODE);
			else
				NET_sendDiscoveryBroadcast(udp_fd, WIZ_MAGIC, WIZ_DISCOVERY_VERSION, 0 /* crc unused */,
										   WIZ_TCP_PORT, WIZ_UDP_PORT, a->game, WIZ_NET_LINK_MODE);
		}

		// Accept only while there is still a seat: past max_join, extra callers
		// are refused in the accept branch (their fd closed immediately).
		if (njoin < max_join && wiz_fd_readable(listen_fd, 0)) {
			struct sockaddr_in peer = {0};
			socklen_t peer_len = sizeof(peer);

			// A failure here is EAGAIN/EWOULDBLOCK (the reset-in-the-gap case the
			// O_NONBLOCK above exists for) or a transient errno; either way it
			// just means no client this frame.
			int peer_fd = accept(listen_fd, (struct sockaddr*)&peer, &peer_len);
			if (peer_fd >= 0) {
				fcntl(peer_fd, F_SETFD, FD_CLOEXEC);
				int assigned = njoin + 2; // players 2..N by join order
				int rc = wiz_host_handshake(a, s, peer_fd, &peer, assigned,
											&joiners[njoin].reader, joiners[njoin].ip);
				if (rc == -2) {
					close(peer_fd); // cancelled mid-handshake: never joined
					result = -2;
					break_all = true;
				} else if (rc == -1) {
					// Fatal (e.g. --serve-dir could not start; message already
					// drawn): abort the wizard.
					close(peer_fd);
					result = -1;
					break_all = true;
				} else if (rc == 0) {
					joiners[njoin].fd = peer_fd;
					njoin++;
					dirty = true;
				} else {
					close(peer_fd); // rejected or dropped: keep waiting
					dirty = true;
				}
			}
		}

		if (break_all)
			break;

		// Start trigger. With max_players == 2 the first joiner auto-starts, no
		// A press. With room for more,
		// the host presses A once at least one joiner is in.
		if (max_players == 2 && njoin == 1)
			start_now = 1;
		if (njoin >= 1 && PAD_justPressed(BTN_A))
			start_now = 1;
		if (start_now) {
			s->num_players = njoin + 1;
			result = wiz_host_start(joiners, njoin, s->num_players);
			if (result == 1 && max_players == 2) {
				// The one joiner is gone, as when it drops before the start:
				// free its seat and wait for the next player.
				close(joiners[0].fd);
				njoin = 0;
				start_now = 0;
				s->num_players = 0;
				s->peer_ip[0] = '\0';
				s->peer_caps[0] = '\0';
				wiz_net_notice("The other player left.\n\nWaiting for another player...");
				dirty = true;
				continue;
			}
			if (result == 1) { // a partial start is out of scope
				wiz_net_error("Could not start the game.\n\nPlease try again.");
				result = -1;
			}
			break;
		}

		PWR_update(&dirty, NULL, NULL, NULL);

		if (dirty) {
			char status[64];
			if (max_players > 2)
				// +1 for the host, who is player 1: with one joiner the lobby
				// has 2 players, not 1.
				snprintf(status, sizeof(status), "Players connected: %d / up to %d",
						 njoin + 1, max_players);
			else
				snprintf(status, sizeof(status), "%s",
						 njoin ? "Player connected" : "Waiting for player...");

			// The A=START affordance is a multi-join concept: only the >2 lobby
			// shows it. The 2-player screen keeps the plain B-only hint.
			wiz_net_render_waiting(big, instruction, status, max_players > 2 && njoin >= 1);
			dirty = false;
		} else {
			GFX_sync();
		}
	}

	for (int i = 0; i < njoin; i++)
		close(joiners[i].fd);

	if (udp_fd >= 0)
		close(udp_fd);
	close(listen_fd);
	return result;
}
