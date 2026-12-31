// The joiner's half of the wizard rendezvous: host list, connect, handshake and save pull.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "api.h"
#include "defines.h"
#include "network_common.h"
#include "ui_confirmdialog.h"
#include "ui_listview.h"
#include "ui_message.h"
#include "utils.h"
#include "wifi_direct.h"
#include "wiz_proto.h"
#include "wizard.h"
#include "wizard_net_internal.h"

#define WIZ_NET_CONNECT_TIMEOUT_MS 5000
// Hotspot only: the AP has just come up, so the first SYN can be dropped.
#define WIZ_NET_CONNECT_ATTEMPTS 3
#define WIZ_NET_RETRY_DELAY_MS 1500
#define WIZ_NET_DISCOVERY_POLL_MS 500
// Upper bound on a host list that never fills, mirroring wizard_wifi.c's
// pickers: the wizard sits between the launcher and the game and must never
// wait forever with nothing to pick.
#define WIZ_NET_LIST_TIMEOUT_MS 120000

#define WIZ_NET_MAX_HOSTS NET_MAX_DISCOVERED_HOSTS
#define WIZ_NET_LABEL_MAX 96

// Longest title the different-title prompt prints before eliding; the host
// list can marquee, a centred message cannot.
#define WIZ_NET_PROMPT_TITLE_MAX 40
// How long a hotspot joiner listens for the host's broadcast before
// connecting: the host sends one a second, so this catches at least two.
#define WIZ_NET_HOTSPOT_PEEK_MS 2500

//////////////////////////////////
// Screens
//////////////////////////////////

// Same frame as wizard_wifi.c's wiz_status; file-local to each stage of the wizard.
static void wiz_net_status(const char* message) {
	GFX_clear(wiz_screen);
	UI_renderCenteredMessage(wiz_screen, message);
	GFX_flip(wiz_screen);
}

// A title for the different-title prompt: elided past WIZ_NET_PROMPT_TITLE_MAX
// bytes, backed off to a UTF-8 boundary so a cut never lands mid-sequence.
static void wiz_net_short_title(const char* in, char* out, size_t out_size) {
	size_t n = strlen(in);
	if (n <= WIZ_NET_PROMPT_TITLE_MAX && n < out_size) {
		memcpy(out, in, n + 1);
		return;
	}
	n = WIZ_NET_PROMPT_TITLE_MAX;
	if (n >= out_size - 4)
		n = out_size - 4;
	while (n > 0 && ((unsigned char)in[n] & 0xC0) == 0x80)
		n--;
	memcpy(out, in, n);
	memcpy(out + n, "...", 4);
}

// The joiner's different-title prompt. The host list shows every wizard host,
// own game or not, so a player can knowingly pick one running a differently
// named copy of their game — the cross-version pairs (FireRed/LeafGreen,
// Ruby/Sapphire) that the hardware links happily but the name gate cannot
// tell from a wrong game. 1 = join anyway (the HELLO then carries
// WIZ_NET_ANY_GAME so the host skips its gate too), 0 = back, -2 = app quit.
// No wall-clock ceiling: this is a question, and B is live every frame.
static int wiz_client_confirm_other_game(const char* host_game, const char* own_game) {
	char host_short[WIZ_NET_PROMPT_TITLE_MAX + 4];
	char own_short[WIZ_NET_PROMPT_TITLE_MAX + 4];
	char message[192];

	wiz_net_short_title(host_game, host_short, sizeof(host_short));
	wiz_net_short_title(own_game, own_short, sizeof(own_short));
	snprintf(message, sizeof(message), "The host is running\n%s\n\nYou are running\n%s", host_short, own_short);

	bool join = UI_confirmModalHints(wiz_screen, "Join anyway?", message, (char*[]){"B", "BACK", "A", "JOIN", NULL},
									 &app_quit, true, true);
	if (app_quit)
		return -2;
	return join ? 1 : 0;
}

// The two sides run different game or BIOS files (wiz_game_check.h).
// 1 = go on anyway, 0 = back, -2 = app quit.
static int wiz_client_confirm_difference(bool game, bool bios) {
	bool join = UI_confirmModalHints(wiz_screen, "Continue?", wiz_difference_text(game, bios),
									 (char*[]){"B", "BACK", "A", "CONTINUE", NULL}, &app_quit, true, true);
	if (app_quit)
		return -2;
	return join ? 1 : 0;
}

// Host list, same shape as wizard_wifi.c's pickers: the ListView owns scroll
// and draws its own indicators, so the full label array goes in. The picker
// Resets the view whenever a poll changes match_count.
static ListView net_pick_view;

static void wiz_net_pick_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	const char** labels = ctx;
	out->label = labels[i];
	(void)selected;
}

// With no hosts yet (count 0) the page shows empty_title and B BACK instead.
static void wiz_net_render_list(const char** labels, int count, const char* empty_title) {
	GFX_clear(wiz_screen);
	ListView* v = &net_pick_view;
	v->title = "Netplay | Select Host";
	v->font = font.large;
	v->count = count;
	v->get_row = wiz_net_pick_get_row;
	v->ctx = (void*)labels;
	v->list_id = (const void*)labels;
	v->empty_title = empty_title;
	v->hint_pairs = (char*[]){"B", "BACK", "A", "SELECT", NULL};
	UI_listViewRender(v, wiz_screen);
	GFX_flip(wiz_screen);
}

//////////////////////////////////
// Client
//////////////////////////////////

// Live list of every wizard host in earshot. 0 = ip_out filled (and any_out
// says whether the player confirmed a differently-named host), -1 = error
// (message drawn), -2 = cancelled.
static int wiz_client_pick_host(const WizArgs* a, char* ip_out, size_t ip_size, bool* any_out) {
	NET_HostInfo hosts[WIZ_NET_MAX_HOSTS];
	char label_text[WIZ_NET_MAX_HOSTS][WIZ_NET_LABEL_MAX];
	const char* labels[WIZ_NET_MAX_HOSTS];
	int matches[WIZ_NET_MAX_HOSTS];
	int host_count = 0; // every host seen, our game or not
	int match_count = 0;
	bool dirty = true;
	uint32_t last_poll = 0;
	uint32_t start_time = SDL_GetTicks();

	int udp_fd = NET_createDiscoveryListenSocket(WIZ_UDP_PORT);
	if (udp_fd < 0) {
		wiz_net_error("Could not listen for hosts.\n\nPlease try again.");
		return -1;
	}

	// Fresh entry, fresh view: the static view may still hold a previous
	// invocation's count/cursor (a rejected client comes back through here),
	// and the labels array can land on the same stack address, so the
	// identity check alone would not catch it.
	UI_listViewReset(&net_pick_view, 0, NULL);

	while (1) {
		uint32_t now = SDL_GetTicks();

		// Only while there is nothing to pick, as in wizard_wifi.c's hotspot
		// picker: once a host is listed the choice is the user's to take.
		if (match_count == 0 && now - start_time > WIZ_NET_LIST_TIMEOUT_MS) {
			close(udp_fd);
			wiz_net_error("No host found.\n\nMake sure the host has\nstarted hosting first.");
			return -1;
		}

		if (now - last_poll >= WIZ_NET_DISCOVERY_POLL_MS) {
			int before = match_count;

			last_poll = now;
			NET_receiveDiscoveryResponses(udp_fd, WIZ_MAGIC, hosts, &host_count, WIZ_NET_MAX_HOSTS);

			// Rebuilt from scratch rather than appended to: the dedup lives in
			// NET_receiveDiscoveryResponses, and hosts only ever grows.
			//
			// EVERY wizard host is listed, own game or not — differently-named
			// copies of the same game (region tags, cleaned-up filenames) must
			// not make a host silently invisible. The label carries the host's
			// game title, so the join is the user's informed choice; picking a
			// genuinely different game gets the host's named REJECT at the
			// HELLO handshake and returns to this list. Two passes keep
			// same-named hosts at the top.
			match_count = 0;
			for (int pass = 0; pass < 2; pass++) {
				for (int i = 0; i < host_count; i++) {
					char title[NET_MAX_GAME_NAME];
					bool same_game = wiz_discovery_name_equivalent(hosts[i].game_name, a->game);

					if (strcmp(hosts[i].link_mode, WIZ_NET_LINK_MODE) != 0)
						continue;
					if (same_game != (pass == 0))
						continue;

					// The field is sent raw, but a peer that escaped anyway must
					// not put \x1f on screen.
					snprintf(title, sizeof(title), "%s", hosts[i].game_name);
					wiz_unesc_spaces(title);

					snprintf(label_text[match_count], WIZ_NET_LABEL_MAX, "%s (%s)",
							 title, hosts[i].host_ip);
					labels[match_count] = label_text[match_count];
					matches[match_count] = i;
					match_count++;
				}
			}

			// Reset only when the count changed: the labels pointer is stable,
			// so a quiet re-poll keeps the view's identity, cursor and glide
			// untouched. On a change, restore the cursor clamped to the new
			// count.
			if (match_count != before) {
				int keep = net_pick_view.selected;
				UI_listViewReset(&net_pick_view, match_count, labels);
				if (keep < match_count)
					net_pick_view.selected = keep;
				else if (match_count > 0)
					net_pick_view.selected = match_count - 1;
				dirty = true;
			}
		}

		GFX_startFrame();
		PAD_poll();

		ListViewAction act = UI_listViewHandleInput(&net_pick_view);
		if (act.type == LISTVIEW_BACK || app_quit) {
			close(udp_fd);
			return -2;
		}
		if (act.type == LISTVIEW_ACTIVATED) {
			const NET_HostInfo* pick = &hosts[matches[act.index]];
			bool same_game = wiz_discovery_name_equivalent(pick->game_name, a->game);

			// A long game title's marquee band (LAYER_SCROLLTEXT) must not
			// persist over the prompt or the join/handshake status screens.
			GFX_clearLayers(LAYER_SCROLLTEXT);

			if (!same_game) {
				char title[NET_MAX_GAME_NAME];
				snprintf(title, sizeof(title), "%s", pick->game_name);
				wiz_unesc_spaces(title);

				int rc = wiz_client_confirm_other_game(title, a->game);
				if (rc == -2) {
					close(udp_fd);
					return -2;
				}
				if (rc == 0) {
					dirty = true; // back to the list, cursor where it was
					continue;
				}
			}

			*any_out = !same_game;
			snprintf(ip_out, ip_size, "%s", pick->host_ip);
			close(udp_fd);
			return 0;
		}
		if (UI_listViewBusy(&net_pick_view))
			dirty = true;

		PWR_update(&dirty, NULL, NULL, NULL);

		if (dirty) {
			wiz_net_render_list(labels, match_count, "Searching for hosts...");
			dirty = false;
		} else {
			UI_listViewTickIdle(&net_pick_view);
			GFX_sync();
		}
	}
}

// Read the n FILE lines and, if we want them, pull them.
// 0 = the host may proceed, 1 = drop this host, -1 = fatal, -2 = cancelled.
static int wiz_client_sync(const WizArgs* a, WizSession* s, int fd, WizLineReader* r, int n) {
	char names[WIZ_NET_SYNC_MAX_FILES][WIZ_NET_NAME_MAX];
	char line[WIZ_NET_LINE_MAX];
	char token[WIZ_NET_TOKEN_MAX];

	// --fetch-files is the whitelist; without it, or without --fetch-to, we take
	// nothing. The FILE lines are still read to the end so both sides stay in
	// lockstep and the host reaches its START.
	bool fetching = (a->fetch_to != NULL && a->pattern_count > 0);

	if (n < 0 || n > WIZ_NET_SYNC_MAX_FILES) {
		wiz_send_line(fd, "SYNC-FAIL");
		wiz_net_error("The host offered more saves\nthan expected.");
		return -1;
	}

	for (int i = 0; i < n; i++) {
		int rc = wiz_wait_line(r, line, sizeof(line), WIZ_NET_RECV_TIMEOUT_MS, true, "Receiving saves...");
		if (rc == -2)
			return -2;
		if (rc != 0) {
			wiz_send_line(fd, "SYNC-FAIL");
			wiz_net_error("The host stopped responding.");
			return 1;
		}

		if (wiz_parse_file(line, token, sizeof(token)) != 0) {
			wiz_send_line(fd, "SYNC-FAIL");
			wiz_net_error("Unexpected reply from the host.");
			return -1;
		}

		wiz_unesc_spaces(token);

		// A name we would not have served ourselves is a version skew or worse;
		// either way it is not something to write into --fetch-to.
		if (!wiz_name_is_safe(token) ||
			(fetching && !wiz_name_matches(token, a->patterns, a->pattern_count))) {
			wiz_send_line(fd, "SYNC-FAIL");
			wiz_net_error("The host offered an\nunexpected file.");
			return -1;
		}

		snprintf(names[i], WIZ_NET_NAME_MAX, "%s", token);
	}

	if (!fetching) {
		// Offered and declined. SYNC-DONE, not SYNC-FAIL: nothing went wrong.
		wiz_send_line(fd, "SYNC-DONE");
		return 0;
	}

	mkdir_p(a->fetch_to);
	wiz_net_status("Receiving saves...");

	if (wiz_sync_pull(s->peer_ip, a->fetch_to, names, n) != 0) {
		wiz_send_line(fd, "SYNC-FAIL");
		wiz_net_error("Could not copy the host's saves.");
		return -1;
	}

	wiz_send_line(fd, "SYNC-DONE");
	return 0;
}

// One connected control channel, start to finish. fd stays owned by the caller.
// 0 = rendezvous complete, 1 = drop this host (message drawn; the WiFi client
// goes back to its list), 2 = the player went back at the difference question,
// -1 = fatal (message drawn), -2 = cancelled.
static int wiz_client_session(const WizArgs* a, WizSession* s, int fd, const char* host_ip,
							  bool any_game) {
	WizLineReader reader;
	char line[WIZ_NET_LINE_MAX];
	char escaped[WIZ_NET_TOKEN_MAX];
	char game[WIZ_NET_TOKEN_MAX];
	char reason[32];
	char role[16];
	int version = 0;
	int n = 0;

	wiz_reader_init(&reader, fd);
	wiz_esc_spaces(a->game, escaped, sizeof(escaped));

	char caps_field[WIZ_CAPS_MAX + 8];
	WizCaps_field(a->caps, caps_field, sizeof(caps_field));
	if (wiz_send_line(fd, any_game ? "HELLO %d %s client " WIZ_NET_ANY_GAME "%s" : "HELLO %d %s client%s",
					  WIZ_PROTO_VERSION, escaped, caps_field) != 0) {
		wiz_net_error("Connection failed.\n\nPlease try again.");
		return 1;
	}

	int rc = wiz_wait_line(&reader, line, sizeof(line), WIZ_NET_RECV_TIMEOUT_MS, true,
						   "Waiting for the host...");
	if (rc == -2)
		return -2;
	if (rc != 0) {
		wiz_net_error("The host did not answer.\n\nPlease try again.");
		return 1;
	}

	if (wiz_parse_reject(line, reason, sizeof(reason)) == 0) {
		wiz_net_error(wiz_reject_message(reason));
		return 1;
	}

	int assigned = 0;
	if (wiz_parse_hello(line, &version, game, sizeof(game), role, sizeof(role), &assigned, NULL) != 0) {
		wiz_net_error("That device is not waiting\nfor a netplay player.");
		return 1;
	}

	wiz_unesc_spaces(game);

	const char* mismatch = wiz_hello_mismatch(version, game, role, a->game, "host", any_game);
	if (mismatch) {
		wiz_net_error(wiz_reject_message(mismatch));
		return 1;
	}
	if (any_game && !wiz_names_equivalent(game, a->game))
		fprintf(stderr, "netplay: joining host %s on '%s' with our '%s' on request\n",
				host_ip, game, a->game);

	// The host checks this too; repeated so a peer that does not still gets a
	// clear message.
	char host_caps[WIZ_CAPS_MAX];
	WizCaps_find(line, host_caps, sizeof(host_caps));
	bool usb = strcmp(s->mode, "usb") == 0;
	if (WizCaps_linkMismatch(a->caps, host_caps, usb)) {
		char reject[32];
		if (!WizCaps_linkReason(host_caps, a->caps, usb, reject, sizeof(reject)))
			WizCaps_coreReason(host_caps, reject, sizeof(reject));
		fprintf(stderr, "netplay: host %s runs '%s', we run '%s'; not joining\n", host_ip, host_caps, a->caps);
		if (WizCaps_mgbaNeedsWl(a->caps, host_caps, usb))
			wiz_net_error(WIZ_NET_MGBA_WL_TEXT);
		else
			wiz_net_error(wiz_reject_message(reject));
		return 1;
	}

	// another game was the player's own choice (any_game)
	bool game_differs = !any_game && WizCaps_gameDiffers(a->caps, host_caps);
	bool bios_differs = WizCaps_biosDiffers(a->caps, host_caps);
	if (game_differs || bios_differs) {
		rc = wiz_client_confirm_difference(game_differs, bios_differs);
		if (rc != 1)
			return rc == 0 ? 2 : -2; // closing tells the host
	}
	if (wiz_send_line(fd, WIZ_NET_JOIN) != 0) {
		wiz_net_error("The host stopped waiting.\n\nPlease try again.");
		return 1;
	}

	s->player_num = (assigned >= 1) ? assigned : 2; // 2 when the host names no seat
	snprintf(s->peer_caps, sizeof(s->peer_caps), "%s", host_caps);

	snprintf(s->peer_ip, sizeof(s->peer_ip), "%s", host_ip);

	// Now that our number is known, tell the player which seat they hold while
	// they wait. The host may sit in a full lobby for a while before pressing
	// START, so the window here is far wider than a single line's — still
	// B-cancelable every frame.
	char waitmsg[48];
	snprintf(waitmsg, sizeof(waitmsg), "You are Player %d\nWaiting for host to start...", s->player_num);

	// Next line is SYNC-READY when the host serves saves, START when it does not.
	rc = wiz_wait_line(&reader, line, sizeof(line), WIZ_NET_RECV_TIMEOUT_MS * 12, true,
					   waitmsg);
	if (rc == -2) {
		s->peer_ip[0] = '\0';
		return -2;
	}
	if (rc != 0) {
		s->peer_ip[0] = '\0';
		wiz_net_error("The host did not answer.\n\nPlease try again.");
		return 1;
	}

	if (wiz_parse_reject(line, reason, sizeof(reason)) == 0) {
		s->peer_ip[0] = '\0';
		wiz_net_error(wiz_reject_message(reason));
		return 1;
	}

	if (wiz_parse_sync_ready(line, &n) == 0) {
		int src = wiz_client_sync(a, s, fd, &reader, n);
		if (src != 0) {
			s->peer_ip[0] = '\0';
			return src;
		}

		rc = wiz_wait_line(&reader, line, sizeof(line), WIZ_NET_RECV_TIMEOUT_MS, true, "Starting...");
		if (rc == -2) {
			s->peer_ip[0] = '\0';
			return -2;
		}
		if (rc != 0) {
			s->peer_ip[0] = '\0';
			wiz_net_error("The host did not answer.\n\nPlease try again.");
			return 1;
		}
	}

	{
		int n2 = 0;
		if (sscanf(line, "START %d", &n2) >= 1)
			s->num_players = (n2 >= 2) ? n2 : 2;
		else if (strcmp(line, "START") == 0)
			s->num_players = 2;
		else {
			s->peer_ip[0] = '\0';
			wiz_net_error("Unexpected reply from the host.");
			return 1;
		}
	}

	if (wiz_send_line(fd, "START") != 0) {
		s->peer_ip[0] = '\0';
		wiz_net_error("Connection lost.\n\nPlease try again.");
		return 1;
	}

	return 0;
}

// Hotspot and USB have no host list, but the host announces itself there
// exactly as it does on WiFi (broadcast on the AP subnet, unicast over the
// cable), so one short listen gives the joiner the host's title
// before it connects — enough to run the same different-title prompt as the
// list does. Silence (the host could not open its broadcast socket, a lossy
// first second) is not an error: the join proceeds under the plain name gate.
// 0 = proceed (any_out set), -2 = cancelled.
static int wiz_client_hotspot_peek(const WizArgs* a, bool* any_out) {
	NET_HostInfo hosts[WIZ_NET_MAX_HOSTS];
	int host_count = 0;
	int found = -1;

	*any_out = false;

	int udp_fd = NET_createDiscoveryListenSocket(WIZ_UDP_PORT);
	if (udp_fd < 0)
		return 0;

	uint32_t start = SDL_GetTicks();
	while (found < 0 && SDL_GetTicks() - start < WIZ_NET_HOTSPOT_PEEK_MS) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B) || app_quit) {
			close(udp_fd);
			return -2;
		}
		NET_receiveDiscoveryResponses(udp_fd, WIZ_MAGIC, hosts, &host_count, WIZ_NET_MAX_HOSTS);
		for (int i = 0; i < host_count && found < 0; i++)
			if (strcmp(hosts[i].link_mode, WIZ_NET_LINK_MODE) == 0)
				found = i;
		GFX_sync();
	}
	close(udp_fd);

	if (found < 0 || wiz_discovery_name_equivalent(hosts[found].game_name, a->game))
		return 0;

	char title[NET_MAX_GAME_NAME];
	snprintf(title, sizeof(title), "%s", hosts[found].game_name);
	wiz_unesc_spaces(title);

	// B here is the hotspot's cancel: there is no list to fall back to.
	if (wiz_client_confirm_other_game(title, a->game) != 1)
		return -2;
	*any_out = true;
	return 0;
}

// Known-address arm: hotspot or USB cable — one address, no list to go back to.
static int wiz_client_known_host(const WizArgs* a, WizSession* s, const char* host_ip) {
	bool any_game = false;
	char cmd[64];
	// A copy, not the pointer: in USB mode host_ip IS s->peer_ip, and
	// wiz_client_session() writes s->peer_ip (and clears it on failure).
	char ip[16];
	snprintf(ip, sizeof(ip), "%s", host_ip);

	// Validated here, not only by the caller: in USB mode the address came from
	// a state file, and it is about to be pasted into a shell command.
	struct in_addr addr;
	if (inet_pton(AF_INET, ip, &addr) != 1) {
		wiz_net_error("Could not reach the host.\n\nInvalid host address.");
		return -1;
	}

	// The association is seconds old — ARP and the default route may not be in
	// place yet, and the first SYN into that gap reads to the user as a refused
	// connection. One ping settles it. It blocks for up to 2 s, so put the
	// screen up first rather than leaving wizard_wifi.c's last frame on show.
	wiz_net_status("Connecting to host...");
	if (wiz_client_hotspot_peek(a, &any_game) == -2)
		return -2;
	// Safe to hand to the shell: ip passed inet_pton above.
	snprintf(cmd, sizeof(cmd), "ping -c 1 -W 2 %s >/dev/null 2>&1", ip);
	system(cmd);

	for (int attempt = 1; attempt <= WIZ_NET_CONNECT_ATTEMPTS; attempt++) {
		char status[64];
		int fd = -1;

		if (attempt == 1)
			snprintf(status, sizeof(status), "Connecting to host...");
		else
			snprintf(status, sizeof(status), "Retrying connection... (%d/%d)",
					 attempt, WIZ_NET_CONNECT_ATTEMPTS);

		int rc = wiz_connect(ip, WIZ_TCP_PORT,
							 WIZ_NET_CONNECT_TIMEOUT_MS, status, &fd);
		if (rc == -2)
			return -2;

		if (rc == 0) {
			int src = wiz_client_session(a, s, fd, ip, any_game);
			close(fd);

			if (src == 0)
				return 0;
			// No list to go back to: B at the question is the cancel, as in
			// wiz_client_hotspot_peek().
			if (src == -2 || src == 2)
				return -2;
			// Nothing to fall back to here: the message is already up.
			return -1;
		}

		if (attempt < WIZ_NET_CONNECT_ATTEMPTS && wiz_wait_ms(WIZ_NET_RETRY_DELAY_MS, true, status) == -2)
			return -2;
	}

	wiz_net_error("Could not reach the host.\n\nMake sure the host is\nwaiting for a player.");
	return -1;
}

int wiz_client_rendezvous(const WizArgs* a, WizSession* s) {
	if (strcmp(s->mode, "hotspot") == 0)
		return wiz_client_known_host(a, s, WIFI_DIRECT_HOTSPOT_IP);
	if (strcmp(s->mode, "usb") == 0)
		return wiz_client_known_host(a, s, s->peer_ip);

	// WiFi: anything short of a fatal error goes back to the list, because the
	// host that refused us may not be the only one broadcasting.
	while (1) {
		char host_ip[16] = {0};
		char status[64];
		bool any_game = false;
		int fd = -1;

		int rc = wiz_client_pick_host(a, host_ip, sizeof(host_ip), &any_game);
		if (rc != 0)
			return rc;

		snprintf(status, sizeof(status), "Connecting to %s...", host_ip);

		rc = wiz_connect(host_ip, WIZ_TCP_PORT, WIZ_NET_CONNECT_TIMEOUT_MS, status, &fd);
		if (rc == -2)
			continue; // B during the connect: back to the list, not out
		if (rc != 0) {
			wiz_net_error("Connection failed.\n\nThe host may have stopped\nwaiting.");
			continue;
		}

		int src = wiz_client_session(a, s, fd, host_ip, any_game);
		close(fd);

		if (src == 0)
			return 0;
		if (src == -1 || src == -2)
			return src;
		// src == 1 or 2: refused, dropped or the player's choice — pick again.
	}
}
