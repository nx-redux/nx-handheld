/*
 * netplay.elf — netplay pre-launch wizard.
 *
 * A pak's launch.sh runs this before the emulator (netplay-prelaunch.sh, or
 * DC.pak's nx_dc_netplay.sh) when nextui left the /tmp/netplay_launch flag.
 * Role -> connection mode -> network set-up -> rendezvous, then a
 * shell-sourceable session file for launch.sh.
 *
 * Exit codes are the launch.sh contract:
 *   0 = session file written, start the game with netplay
 *   1 = user cancelled, start the game normally
 *   2 = usage/setup error, start the game normally
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdbool.h>
#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "ui_listview.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_splash.h"
#include "utils.h"
#include "gwl_mode.h"
#include "wizard.h"
#include "wizard_teardown.h"
#include "wiz_game_check.h"
#include "wiz_modes.h"

// How long a terminal message stays up before the process exits (ms).
#define WIZ_MESSAGE_MS 1000

typedef enum { ST_ROLE,
			   ST_MODE,
			   ST_NETSETUP,
			   ST_RENDEZVOUS,
			   ST_DONE } WizState;

SDL_Surface* wiz_screen = NULL;

//////////////////////////////////
// CLI
//////////////////////////////////

// Split --fetch-files on commas. The patterns are matched against basenames
// inside --fetch-to, so a '/' would let them escape that directory.
static int parse_patterns(const char* csv, WizArgs* a) {
	const char* p = csv;

	while (*p) {
		const char* comma = strchr(p, ',');
		size_t len = comma ? (size_t)(comma - p) : strlen(p);

		if (len > 0) {
			if (a->pattern_count >= WIZ_MAX_PATTERNS) {
				fprintf(stderr, "netplay: too many --fetch-files patterns (max %d)\n", WIZ_MAX_PATTERNS);
				return -1;
			}
			if (len >= sizeof(a->patterns[0])) {
				fprintf(stderr, "netplay: --fetch-files pattern too long\n");
				return -1;
			}
			if (memchr(p, '/', len)) {
				fprintf(stderr, "netplay: --fetch-files patterns must not contain '/'\n");
				return -1;
			}
			memcpy(a->patterns[a->pattern_count], p, len);
			a->patterns[a->pattern_count][len] = '\0';
			a->pattern_count++;
		}

		if (!comma)
			break;
		p = comma + 1;
	}

	return 0;
}

static int parse_args(int argc, char** argv, WizArgs* a) {
	memset(a, 0, sizeof(*a));
	a->session_path = WIZ_SESSION_PATH_DEFAULT;
	a->max_players = 2;
	a->modes = WIZ_MODES_ALL;

	for (int i = 1; i < argc; i++) {
		const char* arg = argv[i];
		bool has_value = (i + 1 < argc);

		if (strcmp(arg, "--cleanup") == 0) {
			a->cleanup = true;
		} else if (strcmp(arg, "--crashed") == 0) {
			a->crashed = true;
		} else if (strcmp(arg, "--game") == 0 && has_value) {
			a->game = argv[++i];
		} else if (strcmp(arg, "--serve-dir") == 0 && has_value) {
			a->serve_dir = argv[++i];
		} else if (strcmp(arg, "--fetch-to") == 0 && has_value) {
			a->fetch_to = argv[++i];
		} else if (strcmp(arg, "--session-file") == 0 && has_value) {
			a->session_path = argv[++i];
		} else if (strcmp(arg, "--caps") == 0 && has_value) {
			a->caps = argv[++i];
			if (!WizCaps_isValid(a->caps)) {
				fprintf(stderr, "netplay: --caps must be [A-Za-z0-9._=,-], under %d chars\n", WIZ_CAPS_MAX);
				return -1;
			}
		} else if (strcmp(arg, "--modes") == 0 && has_value) {
			a->modes = WizModes_parse(argv[++i]);
			if (!a->modes) {
				fprintf(stderr, "netplay: --modes must be a csv of usb,hotspot,wifi\n");
				return -1;
			}
		} else if (strcmp(arg, "--fetch-files") == 0 && has_value) {
			if (parse_patterns(argv[++i], a) != 0)
				return -1;
		} else if (strcmp(arg, "--max-players") == 0 && has_value) {
			a->max_players = atoi(argv[++i]);
			if (a->max_players < 2)
				a->max_players = 2;
			if (a->max_players > 4)
				a->max_players = 4;
		} else {
			fprintf(stderr, "netplay: unknown or incomplete argument '%s'\n", arg);
			return -1;
		}
	}

	if (!a->cleanup && (!a->game || !a->game[0])) {
		fprintf(stderr, "netplay: --game is required\n");
		return -1;
	}

	return 0;
}

//////////////////////////////////
// Screens
//////////////////////////////////

#define WIZ_ROLE_ITEMS 2

static const char* role_items[] = {"Host Game", "Join Game"};
static const char* mode_items[] = {"USB Cable", "Hotspot", "WiFi"};
// session.mode key per mode_items row; keep both arrays in the same order.
static const char* mode_keys[] = {"usb", "hotspot", "wifi"};
// The rows --modes allows (see wiz_modes.h), built once in main():
// shown_items[k] is the label and shown_rows[k] its mode_items/mode_keys index.
// A single allowed mode still gets a one-row menu.
static const char* shown_items[3];
static int shown_rows[3];
static int shown_count;

// One ListView serves both menus; list_id (role_items vs shown_items)
// tells the widget which one is on screen, so switching states snaps the pill
// instead of gliding between unrelated menus. The per-state cursor lives in
// main()'s role_selected/mode_selected and is saved/restored on every state
// transition.
static ListView wiz_menu_view;

static void wiz_menu_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	const char** items = ctx;
	out->label = items[i];
	(void)selected;
}

static void render_role_menu(const char* game) {
	GFX_clear(wiz_screen);
	ListView* v = &wiz_menu_view;
	v->title = game;
	v->font = font.large;
	v->count = WIZ_ROLE_ITEMS;
	v->get_row = wiz_menu_get_row;
	v->ctx = (void*)role_items;
	v->list_id = (const void*)role_items;
	v->hint_pairs = (char*[]){"B", "CANCEL", "A", "SELECT", NULL};
	UI_listViewRender(v, wiz_screen);
	GFX_flip(wiz_screen);
}

static void render_mode_menu(void) {
	GFX_clear(wiz_screen);
	ListView* v = &wiz_menu_view;
	v->title = "Netplay | Connection"; // a page inside the tool names it (LIST-LAYOUT §10.1)
	v->font = font.large;
	v->count = shown_count;
	v->get_row = wiz_menu_get_row;
	v->ctx = (void*)shown_items;
	v->list_id = (const void*)shown_items;
	v->hint_pairs = (char*[]){"B", "BACK", "A", "SELECT", NULL};
	UI_listViewRender(v, wiz_screen);
	GFX_flip(wiz_screen);
}

//////////////////////////////////
// Wizard
//////////////////////////////////

/*
 * The cancel/error teardown, and the only thing that clears `mode`.
 *
 * Clearing it is what keeps a -2 RETRY coherent. On a -2 the user lands back on
 * the mode menu and may pick the other mode; until they do, the struct would
 * otherwise still claim a hotspot that no longer exists, and anything that
 * dispatched on it (the sweep after the loop) would tear the same session down
 * a second time. ST_MODE always writes `mode` before ST_NETSETUP can read it,
 * so clearing it costs the retry nothing.
 *
 * What deliberately survives:
 *   role      the user is going back to the MODE menu, not the role menu;
 *             ST_ROLE overwrites it if they walk back further.
 *   prev_ssid a best-effort record, and after a teardown that reconnected it,
 *             it names the network the device is on RIGHT NOW. It is not stale
 *             either way: every entry into ST_NETSETUP re-reads the live SSID
 *             before touching the association (wiz_wifi_ensure_connected,
 *             wiz_hotspot_start and wiz_hotspot_join all call
 *             wiz_record_prev_ssid), so the retry captures the current
 *             value and overwrites this one.
 *   peer_ip   wizard_net_client.c's field; it clears it on its own failure paths.
 *
 * The message is drawn because the teardown blocks: a hotspot host teardown is a
 * whole wifi_init.sh restart plus an association, up to the 19 s ceiling in
 * wiz_teardown()'s budget, and without this the last screen would sit there
 * looking hung. That screen is also what pays for the interactive flag — the
 * extra wait it buys is the one a -2 retry benefits from.
 */
static void wiz_cancel(WizSession* s) {
	UI_showMessage(wiz_screen, "Cleaning up...", 0);
	wiz_teardown(s, true, wiz_now_ms() + WIZ_TEARDOWN_BUDGET_MS);
	s->mode[0] = '\0';
}

int main(int argc, char* argv[]) {
	// netplay-prelaunch.sh's probe for the wl= caps value: answered before any
	// screen, input or network set-up, since the wizard proper runs after it.
	if (argc == 3 && strcmp(argv[1], "--gba-link-mode") == 0) {
		printf("%s\n", gwl_mode_token(gwl_probe_file(argv[2])));
		return 0;
	}

	// The launch scripts' probe for the rc= and bc= caps values, one per line:
	// --game-checks <core> <rom> <bios dir>.
	if (argc == 5 && strcmp(argv[1], "--game-checks") == 0) {
		char rom[WIZ_ROM_CHECK_SIZE];
		char bios[WIZ_BIOS_CHECK_SIZE];
		if (WizCheck_rom(argv[2], argv[3], rom, sizeof(rom)))
			printf("rc=%s\n", rom);
		if (WizCheck_bios(argv[2], argv[3], argv[4], bios, sizeof(bios)))
			printf("bc=%s\n", bios);
		return 0;
	}

	WizArgs args;
	if (parse_args(argc, argv, &args) != 0)
		return 2;

	if (args.cleanup)
		return run_cleanup(&args);

	shown_count = WizModes_rows(args.modes, shown_rows);
	for (int k = 0; k < shown_count; k++)
		shown_items[k] = mode_items[shown_rows[k]];

	wiz_screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(wiz_screen, "Netplay");

	PWR_pinToCores(CPU_CORE_EFFICIENCY);
	InitSettings();
	PAD_init();
	PWR_init();
	setup_signal_handlers();

	// Discovery and save sync run unattended for minutes; keep the device up
	// for the whole run (the process exits before the game starts).
	PWR_disableSleep();
	PWR_disableAutosleep();
	PWR_disablePowerOff();

	// A previous run that never reached --cleanup: an OSD kill or a flat battery
	// takes launch.sh's exit path with it, and that run's AP (or its rsyncd) is
	// still up. Undo it BEFORE this run sets anything up — wiz_hotspot_start()
	// would otherwise stack an AP on an AP, and wiz_record_prev_ssid() would
	// file the dead session's hotspot as the network to restore afterwards.
	//
	// Two independent pieces of evidence, and the AP probe is NOT gated on the
	// session file for the reason spelled out in run_cleanup(): the AP outlives
	// wiz_hotspot_start() while the file only appears at ST_DONE, so the window
	// between them leaves an AP that nothing names. CFG_init() has already run
	// here, inside GFX_init(), which is why this needs no equivalent of
	// run_cleanup()'s.
	bool stale_session = (access(args.session_path, F_OK) == 0);
	bool orphan_ap = wiz_orphan_ap_present();
	bool orphan_usb = wiz_usb_link_may_be_up();

	if (stale_session || orphan_ap || orphan_usb) {
		uint32_t deadline = wiz_now_ms() + WIZ_TEARDOWN_BUDGET_MS;

		UI_showMessage(wiz_screen, "Cleaning up previous session...", 0);
		if (orphan_ap)
			wiz_stop_hotspot_orphan();
		if (orphan_usb)
			wiz_usb_link_stop();
		if (stale_session)
			wiz_reclaim_session(args.session_path, deadline);
	}

	WizSession session;
	memset(&session, 0, sizeof(session));

	WizState state = ST_ROLE;
	int role_selected = 0;
	int mode_selected = 0;
	// Anything that is not a completed session (including a signal) means
	// "launch the game without netplay"; only ST_DONE clears this to 0.
	int exit_code = 1;
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	// Initial ST_ROLE entry. Every later entry into ST_ROLE/ST_MODE resets the
	// shared view the same way (in the transition arms below) and restores that
	// state's saved cursor.
	UI_listViewReset(&wiz_menu_view, WIZ_ROLE_ITEMS, role_items);
	wiz_menu_view.selected = role_selected;

	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();
		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		switch (state) {
		case ST_ROLE: {
			ListViewAction act = UI_listViewHandleInput(&wiz_menu_view);
			if (act.type == LISTVIEW_ACTIVATED) {
				role_selected = wiz_menu_view.selected;
				strcpy(session.role, act.index == 0 ? "host" : "client");
				if (act.index == 0) {
					session.player_num = 1;
					session.num_players = 2;
				}
				state = ST_MODE;
				UI_listViewReset(&wiz_menu_view, shown_count, shown_items);
				wiz_menu_view.selected = mode_selected;
				dirty = true;
			} else if (act.type == LISTVIEW_BACK) {
				role_selected = wiz_menu_view.selected;
				exit_code = 1;
				app_quit = true;
			}
			if (UI_listViewBusy(&wiz_menu_view))
				dirty = true;
			break;
		}

		case ST_MODE: {
			ListViewAction act = UI_listViewHandleInput(&wiz_menu_view);
			if (act.type == LISTVIEW_ACTIVATED) {
				mode_selected = wiz_menu_view.selected;
				strcpy(session.mode, mode_keys[shown_rows[act.index]]);
				state = ST_NETSETUP;
				dirty = true;
			} else if (act.type == LISTVIEW_BACK) {
				mode_selected = wiz_menu_view.selected;
				state = ST_ROLE;
				UI_listViewReset(&wiz_menu_view, WIZ_ROLE_ITEMS, role_items);
				wiz_menu_view.selected = role_selected;
				dirty = true;
			}
			if (UI_listViewBusy(&wiz_menu_view))
				dirty = true;
			break;
		}

		case ST_NETSETUP: {
			int rc;

			bool is_host = (strcmp(session.role, "host") == 0);
			if (strcmp(session.mode, "hotspot") == 0)
				rc = is_host ? wiz_hotspot_start(&session) : wiz_hotspot_join(&session);
			else if (strcmp(session.mode, "usb") == 0)
				rc = wiz_usb_link_up(&session);
			else
				rc = wiz_wifi_ensure_connected(&session);

			// Both non-zero arms undo whatever got as far as being set up. A -2
			// from the WiFi picker or the hotspot list has usually left nothing
			// behind (each screen unwinds its own attempt before returning), but
			// a -1 from wiz_hotspot_join() after it associated has: the NXRedux-*
			// network is saved by then.
			if (rc == -2) {
				wiz_cancel(&session);
				state = ST_MODE;
				UI_listViewReset(&wiz_menu_view, shown_count, shown_items);
				wiz_menu_view.selected = mode_selected;
			} else if (rc != 0) {
				wiz_cancel(&session);
				exit_code = 2;
				app_quit = true;
			} else {
				state = ST_RENDEZVOUS;
			}
			dirty = true;
			break;
		}

		case ST_RENDEZVOUS: {
			int rc = (strcmp(session.role, "host") == 0)
						 ? wiz_host_rendezvous(&args, &session)
						 : wiz_client_rendezvous(&args, &session);

			// Both failure arms undo the ST_NETSETUP work first — by here a
			// hotspot host has an AP up and both roles may have an rsyncd.
			if (rc == -2) {
				wiz_cancel(&session);
				state = ST_MODE;
				UI_listViewReset(&wiz_menu_view, shown_count, shown_items);
				wiz_menu_view.selected = mode_selected;
			} else if (rc != 0) {
				wiz_cancel(&session);
				exit_code = 2;
				app_quit = true;
			} else {
				state = ST_DONE;
			}
			dirty = true;
			break;
		}

		case ST_DONE:
			if (wizard_write_session(args.session_path, &session, args.game, args.caps) != 0) {
				UI_showMessage(wiz_screen, "Failed to write session file", WIZ_MESSAGE_MS);
				// wizard_write_session() unlinks what it half-wrote, so
				// launch.sh's --cleanup would find no session file and undo
				// nothing (run_cleanup's first test) — the AP and the rsyncd
				// would outlive a game that is about to start WITHOUT netplay.
				// This is the last process that can take them down.
				wiz_cancel(&session);
				exit_code = 2;
			} else {
				UI_showMessage(wiz_screen, "Connected - starting game...", WIZ_MESSAGE_MS);
				exit_code = 0;
			}
			app_quit = true;
			break;
		}

		// UI_listViewBusy (checked in the menu states above) keeps dirty set
		// while the selection pill is travelling, so the pill animation ticks.
		if (dirty) {
			switch (state) {
			case ST_ROLE:
				render_role_menu(args.game);
				break;
			case ST_MODE:
				render_mode_menu();
				break;
			default:
				break; // the network states draw their own screens
			}
			dirty = false;
		} else {
			UI_listViewTickIdle(&wiz_menu_view);
			GFX_sync();
		}
	}

	// Anything that left the loop without going through wiz_cancel() still has
	// whatever ST_NETSETUP set up: app_quit is what a caught signal sets, and
	// the wizard_net_*.c wait screens turn it into a -2 that returns here with the
	// loop condition already false. Only mode[0] can be true at this point,
	// because wiz_cancel() is the one thing that clears it.
	//
	// exit_code 0 is the case that must be left alone: there the session file
	// exists, the game is about to use it, and launch.sh's --cleanup is what
	// takes it down afterwards. Still inside the PWR_disableSleep window, on
	// purpose — the teardown blocks for as long as a reassociation takes.
	if (exit_code != 0 && session.mode[0])
		wiz_cancel(&session);

	PWR_enableSleep();
	PWR_enableAutosleep();

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();

	return exit_code;
}
