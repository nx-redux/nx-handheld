// Device Sync: the screens and the main loop.
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "ui_buttonhintbar.h"
#include "ui_list.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_splash.h"
#include "ui_quitrequest.h"
#include "utils.h"
#include "usblink_state.h"
#include "sync_internal.h"

static SDL_Surface* screen;
enum SyncState state = STATE_READY;

// Sync options
bool roms_toggle = false;
volatile bool via_cable = true;

// Animation state
static int dot_count = 0;
static uint32_t last_dot_time = 0;

static void render_log(int top_y, int bottom_y) {
	pthread_mutex_lock(&log_mutex);

	int line_h = SCALE1(FONT_SMALL + 2);
	int x = UI_listTextX(); // the side margin, both sides
	int max_w = screen->w - 2 * x;
	int avail_h = bottom_y - top_y;
	int max_visible = avail_h / line_h;

	// Clip to padded area so long lines are truncated
	SDL_Rect clip = {x, top_y, max_w, avail_h};
	SDL_SetClipRect(screen, &clip);

	// Show the most recent lines that fit
	int start_idx = 0;
	if (log_count > max_visible)
		start_idx = log_count - max_visible;

	int y = top_y;
	for (int i = start_idx; i < log_count; i++) {
		GFX_blitText(font.small, log_lines[i], 0, COLOR_WHITE, screen,
					 &(SDL_Rect){x, y, max_w, line_h});
		y += line_h;
	}

	SDL_SetClipRect(screen, NULL);

	pthread_mutex_unlock(&log_mutex);
}

// True when the sync thread changed something the syncing screen shows since the
// last call. Read before drawing, so a change made meanwhile shows next frame.
static bool sync_view_changed(void) {
	static int shown[5];
	int now[5] = {sync_phase, phase_files_done, phase_files_total, phase_files_transferred, (int)log_changes};
	if (memcmp(now, shown, sizeof(now)) == 0)
		return false;
	memcpy(shown, now, sizeof(now));
	return true;
}

static void render_screen(void) {
	GFX_clear(screen);
	int menu_h = UI_renderMenuBar(screen, "Device Sync");

	switch (state) {
	case STATE_NO_WIFI:
		UI_renderCenteredMessage(screen, "Wi-Fi not connected.\nTurn on Wi-Fi, or sync via cable.");
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		break;

	case STATE_READY: {
		UI_renderButtonHintBar(screen, (char*[]){"B", "EXIT", "X", roms_toggle ? "ROMS: ON" : "ROMS: OFF", "A", "START", NULL});
		int max_w = screen->w - 2 * UI_listTextX();
		int ll = TTF_FontLineSkip(font.large);
		int sl = TTF_FontLineSkip(font.small);
		int gap = SCALE1(PADDING * 2);
		int pill_h = SCALE1(PILL_SIZE);

		int total_h = ll * 2	   // title (2 lines)
					  + gap		   // gap
					  + pill_h * 2 // the two link options
					  + gap		   // gap
					  + sl * 2;	   // instructions (2 lines)

		int y = (screen->h - total_h) / 2;

		GFX_blitText(font.large, roms_toggle ? "Sync saves, states and ROMs\nbetween two devices." : "Sync saves and states\nbetween two devices.",
					 ll,
					 COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), y, max_w, ll * 2});
		y += ll * 2 + gap;


		// The two links, one pill each, the picked one highlighted.
		const char* options[] = {"Sync via cable", "Sync via Wi-Fi"};
		for (int i = 0; i < 2; i++) {
			bool selected = (i == 0) == via_cable;
			int tw = 0;
			TTF_SizeUTF8(font.large, options[i], &tw, NULL);
			int pw = tw + SCALE1(BUTTON_PADDING * 2);
			SDL_Rect pill = {(screen->w - pw) / 2, y, pw, pill_h};
			UI_drawListItemBg(screen, &pill, selected);
			GFX_blitText(font.large, options[i], 0, UI_getListTextColor(selected), screen,
						 &(SDL_Rect){pill.x, y + (pill_h - TTF_FontHeight(font.large)) / 2, pw, pill_h});
			y += pill_h;
		}
		y += gap;

		GFX_blitText(font.small, via_cable ? "Connect one device's top port to the\nother's bottom port, then pick cable on both." : "Put both devices on the same Wi-Fi,\nthen pick Wi-Fi on both.",
					 sl, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), y, max_w, sl * 2});
	} break;

	case STATE_WAITING: {
		int large_leading = TTF_FontLineSkip(font.large);
		char msg[160];
		const char* link_error = via_cable ? cable_link_error() : NULL;
		if (link_error)
			snprintf(msg, sizeof(msg), "%s", link_error);
		else if (via_cable && !own_ip[0])
			snprintf(msg, sizeof(msg), "Waiting for the cable%.*s\n\nConnect one device's top port\nto the other's bottom port.",
					 dot_count + 1, "...");
		else
			snprintf(msg, sizeof(msg), "Searching for device%.*s\n\nOpen Sync on the other device.\nIP: %s (%s)",
					 dot_count + 1, "...", own_ip, via_cable ? "cable" : "Wi-Fi");

		int y = screen->h / 2 - large_leading * 2;
		GFX_blitText(font.large, msg, large_leading, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), y, screen->w - 2 * UI_listTextX(), screen->h});
	}
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		break;

	case STATE_CONFIRM: {
		int large_leading = TTF_FontLineSkip(font.large);
		char msg[160];
		if (sync_confirm_text(msg, sizeof(msg), peer_ip, own_ip) < 0)
			msg[0] = '\0';
		int y = screen->h / 2 - large_leading * 2;
		GFX_blitText(font.large, msg, large_leading, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), y, screen->w - 2 * UI_listTextX(), screen->h});
	}
		UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", "A", "SYNC", NULL});
		break;

	case STATE_PEER_CANCELLED:
		UI_renderCenteredMessage(screen, SYNC_PEER_CANCELLED_TEXT);
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		break;

	case STATE_SYNCING: {
		UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", NULL});

		int top_y = menu_h + SCALE1(PADDING);
		int bottom_y = screen->h - SCALE1(PILL_SIZE + PADDING);

		{
			int total_phases = sync_phase_count(sync_roms);
			const char* phase_labels[] = {
				"",
				"Pushing states",
				"Pushing saves",
				"Pulling states",
				"Pulling saves",
				"Sending BIOS",
				"Receiving BIOS",
				"Syncing collections",
				"Pushing ROMs",
				"Pulling ROMs",
			};
			int p = sync_phase;
			if (p >= 1 && p <= total_phases) {
				char hdr[128];
				snprintf(hdr, sizeof(hdr), "[%d/%d] %s", p, total_phases, phase_labels[p]);
				GFX_blitText(font.large, hdr, 0, COLOR_WHITE, screen,
							 &(SDL_Rect){UI_listTextX(), top_y,
										 screen->w - 2 * UI_listTextX(), SCALE1(FONT_LARGE)});
				// The counts get their own line: beside the phase they don't fit the screen.
				top_y += TTF_FontLineSkip(font.large);
				int total = phase_files_total;
				if (total > 0) {
					snprintf(hdr, sizeof(hdr), "%d/%d files (%d changed)", phase_files_done, total,
							 phase_files_transferred);
					GFX_blitText(font.small, hdr, 0, COLOR_WHITE, screen,
								 &(SDL_Rect){UI_listTextX(), top_y,
											 screen->w - 2 * UI_listTextX(), SCALE1(FONT_SMALL)});
				}
				top_y += TTF_FontLineSkip(font.small) + SCALE1(PADDING);
			} else {
				if (is_server)
					GFX_blitText(font.large, client_connected ? "Syncing..." : "Waiting for client...", 0, COLOR_WHITE, screen,
								 &(SDL_Rect){UI_listTextX(), top_y,
											 screen->w - 2 * UI_listTextX(), SCALE1(FONT_LARGE)});
				top_y += TTF_FontLineSkip(font.large) + SCALE1(PADDING);
			}
		}

		render_log(top_y, bottom_y);
		break;
	}

	case STATE_ERROR: {
		int top_y = menu_h + SCALE1(PADDING);
		int bottom_y = screen->h - SCALE1(PILL_SIZE + PADDING * 3 + FONT_LARGE);

		render_log(top_y, bottom_y);

		GFX_blitText(font.large, sync_cancel ? "Sync cancelled. Press A to retry." : "Sync failed. Press A to retry.", 0, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), bottom_y + SCALE1(PADDING),
								 screen->w - 2 * UI_listTextX(), SCALE1(FONT_LARGE)});
	}
		UI_renderButtonHintBar(screen, (char*[]){"B", "EXIT", "A", "RETRY", NULL});
		break;

	case STATE_DONE: {
		int top_y = menu_h + SCALE1(PADDING);
		int bottom_y = screen->h - SCALE1(PILL_SIZE + PADDING * 3 + FONT_LARGE);

		render_log(top_y, bottom_y);

		GFX_blitText(font.large, "Sync complete!", 0, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), bottom_y + SCALE1(PADDING),
								 screen->w - 2 * UI_listTextX(), SCALE1(FONT_LARGE)});
	}
		UI_renderButtonHintBar(screen, (char*[]){"B", "EXIT", "A", "SYNC AGAIN", NULL});
		break;
	}

	GFX_flip(screen);
}

int main(int argc, char* argv[]) {
	(void)argc;
	(void)argv;
	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, "Device Sync");

	PWR_pinToCores(CPU_CORE_EFFICIENCY);
	InitSettings();
	PAD_init();
	PWR_init();
	setup_signal_handlers();

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();
		// MENU + SELECT exits (same combo as in-game and the other pak tools).
		bool req_quit = false;
		UI_handleQuitRequest(screen, &req_quit, &dirty, "Exit Device Sync?", NULL);
		if (req_quit)
			app_quit = true;
		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		switch (state) {
		case STATE_NO_WIFI:
			if (PAD_justPressed(BTN_B)) {
				state = STATE_READY;
				dirty = true;
			}
			break;

		case STATE_READY:
			if (PAD_justPressed(BTN_UP) || PAD_justPressed(BTN_DOWN)) {
				via_cable = !via_cable;
				dirty = true;
			}
			if (PAD_justPressed(BTN_A)) {
				if (via_cable) {
					usblink_owned = access(USBLINK_PID_PATH, F_OK) != 0;
					start_discovery();
				} else if (wifi_ready()) {
					start_discovery();
				} else {
					state = STATE_NO_WIFI;
				}
				dirty = true;
			}
			if (PAD_justPressed(BTN_X)) {
				roms_toggle = !roms_toggle;
				dirty = true;
			}
			if (PAD_justPressed(BTN_B))
				app_quit = true;
			break;

		case STATE_WAITING:
			// The link error and own IP on this screen follow the dots' tick.
			if (SDL_GetTicks() - last_dot_time > 500) {
				dot_count = (dot_count + 1) % 4;
				last_dot_time = SDL_GetTicks();
				dirty = true;
			}
			if (PAD_justPressed(BTN_B)) {
				stop_discovery();
				cable_link_stop();
				allow_power();
				state = STATE_READY;
				dirty = true;
			} else if (peer_found) {
				__sync_synchronize();
				stop_discovery();
				start_confirm();
				dirty = true;
			}
			break;

		// No time limit: the peer's waits restart on the ACKs the confirm
		// thread sends.
		case STATE_CONFIRM:
			if (peer_cancelled) {
				stop_confirm();
				cable_link_stop();
				allow_power();
				state = STATE_PEER_CANCELLED;
				dirty = true;
			} else if (PAD_justPressed(BTN_A)) {
				stop_confirm();
				start_sync();
				dirty = true;
			} else if (PAD_justPressed(BTN_B)) {
				stop_confirm();
				// Before the cable goes down: FAIL travels over it.
				notify_peer(FAIL_MSG);
				cable_link_stop();
				allow_power();
				state = STATE_READY;
				dirty = true;
			}
			break;

		case STATE_PEER_CANCELLED:
			if (PAD_justPressed(BTN_B) || PAD_justPressed(BTN_A)) {
				state = STATE_READY;
				dirty = true;
			}
			break;

		case STATE_SYNCING:
			if (sync_view_changed())
				dirty = true;
			if (PAD_justPressed(BTN_B)) {
				cancel_sync();
				cable_link_stop();
				state = STATE_ERROR;
				dirty = true;
			} else if (sync_done) {
				if (sync_thread_active) {
					pthread_join(sync_thread, NULL);
					sync_thread_active = false;
				}
				stop_rsync_daemon();
				// The session is over; Sync again starts a new one.
				cable_link_stop();
				allow_power();

				if (sync_roms) {
					unlink(EMULIST_CACHE_PATH);
					unlink(ROMINDEX_CACHE_PATH);
				}

				if (sync_result == 0) {
					state = STATE_DONE;
				} else if (peer_cancelled) {
					state = STATE_PEER_CANCELLED;
				} else {
					state = STATE_ERROR;
				}
				dirty = true;
			}
			break;

		case STATE_ERROR:
			if (PAD_justPressed(BTN_A)) {
				log_clear();
				state = STATE_READY;
				dirty = true;
			}
			if (PAD_justPressed(BTN_B))
				app_quit = true;
			break;

		case STATE_DONE:
			if (PAD_justPressed(BTN_A)) {
				log_clear();
				state = STATE_READY;
				dirty = true;
			}
			if (PAD_justPressed(BTN_B))
				app_quit = true;
			break;
		}

		if (dirty) {
			render_screen();
			dirty = false;
		} else {
			GFX_sync();
		}
	}

	if (discovery_thread_active) {
		discovery_running = false;
		pthread_join(discovery_thread, NULL);
	}
	if (state == STATE_CONFIRM) {
		stop_confirm();
		notify_peer(FAIL_MSG);
	}
	// rsync is killed before the join: the thread is blocked reading its output
	if (sync_thread_active)
		cancel_sync();
	stop_rsync_daemon();
	cable_link_stop();

	if (udp_sock >= 0)
		close(udp_sock);

	allow_power();

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();

	return EXIT_SUCCESS;
}
