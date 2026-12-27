// Device Sync: the screens and the main loop.
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "ui_buttonhintbar.h"
#include "ui_detailcard.h"
#include "ui_font.h"
#include "ui_list.h"
#include "ui_list_layout.h"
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

// The log from top down to the hint bar: the settings pages' rows, newest first,
// whole rows only, with the lists' fade over the last one when older lines follow.
static void render_log(int top) {
	ListLayout layout = UI_calcListLayoutEx(screen, top, UI_buttonHintBarTop(screen->h),
											UI_optionsRowHeight(SCALE1(PILL_SIZE)), 0);
	// Right under the header, as on the phone, instead of centred with margin strips.
	layout.list_y = top + NX_DP(8);
	layout.items_per_page = (layout.avail_bottom - layout.list_y) / layout.item_h;

	pthread_mutex_lock(&log_mutex);
	for (int row = 0; row < layout.items_per_page && row < log_count; row++) {
		char fitted[UI_LIST_TRUNC_SIZE];
		ListItemPos pos = UI_renderListItemPill(screen, &layout, font.small, log_lines[log_count - 1 - row], fitted,
												layout.list_y + row * layout.item_h, false, 0);
		UI_renderListItemText(screen, NULL, fitted, font.small, pos.text_x, pos.text_y,
							  pos.pill_width - SCALE1(BUTTON_PADDING * 2), false);
	}
	UI_renderScrollIndicatorsAt(screen, &layout, 0, layout.items_per_page, log_count);
	pthread_mutex_unlock(&log_mutex);
}

// The heading, the grey detail lines under it, then the log.
static void render_log_page(const char* heading, const UIHeaderLine* details, int count) {
	char fitted[160];
	GFX_truncateText(UI_textRole(UI_TEXT_HEADLINE, true), heading, fitted, sizeof(fitted),
					 screen->w - 2 * UI_listTextX(), 0);
	render_log(UI_renderStatusHeader(screen, fitted, details, count));
}

static void render_syncing(void) {
	static const char* phase_labels[] = {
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
	char heading[128], step[64] = "", files[64] = "";
	// Without the link: with it the heading doesn't fit the Brick's screen.
	snprintf(heading, sizeof(heading), "Syncing with %s", peer_ip);

	if (is_server) {
		// The other device runs the steps and shows the counts.
		UIHeaderLine line = {client_connected ? "Progress shows on the other device." : "Waiting for the other device...",
							 COLOR_GRAY};
		render_log_page(heading, &line, 1);
		return;
	}

	int phases = sync_phase_count(sync_roms);
	int p = sync_phase;
	if (p >= 1 && p <= phases) {
		snprintf(step, sizeof(step), "%d/%d %s", p, phases, phase_labels[p]);
		int total = phase_files_total;
		if (total > 0)
			snprintf(files, sizeof(files), "%d/%d files (%d changed)", phase_files_done, total,
					 phase_files_transferred);
	}
	// Always both lines, empty or not, so the log doesn't jump between phases.
	UIHeaderLine details[] = {{step, COLOR_GRAY}, {files, COLOR_GRAY}};
	render_log_page(heading, details, 2);
}

// True when the sync thread changed something the syncing screen shows since the
// last call. Read before drawing, so a change made meanwhile shows next frame.
static bool sync_view_changed(void) {
	static int shown[6];
	int now[6] = {sync_phase, phase_files_done, phase_files_total, phase_files_transferred, client_connected,
				  (int)log_changes};
	if (memcmp(now, shown, sizeof(now)) == 0)
		return false;
	memcpy(shown, now, sizeof(now));
	return true;
}

static int count_lines(const char* text) {
	int n = 1;
	for (; *text; text++)
		n += *text == '\n';
	return n;
}

static void render_screen(void) {
	GFX_clear(screen);
	UI_renderMenuBar(screen, "Device Sync");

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
		int ll = TTF_FontLineSkip(font.large);
		int sl = TTF_FontLineSkip(font.small);
		int gap = SCALE1(PADDING * 2);
		int max_w = screen->w - 2 * UI_listTextX();
		char msg[160], clock[160];
		if (sync_confirm_text(msg, sizeof(msg), peer_ip, own_ip) < 0)
			msg[0] = '\0';
		// The user compares this with the other device's: the later time wins.
		time_t now = time(NULL);
		struct tm local = {0};
		localtime_r(&now, &local);
		if (sync_clock_text(clock, sizeof(clock), &local, sync_clock_is_set(now)) < 0)
			clock[0] = '\0';
		int msg_h = ll * count_lines(msg);
		int clock_h = sl * count_lines(clock);
		int y = (screen->h - (msg_h + gap + clock_h)) / 2;
		GFX_blitText(font.large, msg, ll, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), y, max_w, msg_h});
		GFX_blitText(font.small, clock, sl, COLOR_WHITE, screen,
					 &(SDL_Rect){UI_listTextX(), y + msg_h + gap, max_w, clock_h});
	}
		UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", "A", "SYNC", NULL});
		break;

	case STATE_PEER_CANCELLED:
		UI_renderCenteredMessage(screen, SYNC_PEER_CANCELLED_TEXT);
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		break;

	case STATE_SYNCING:
		render_syncing();
		UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", NULL});
		break;

	case STATE_ERROR:
		render_log_page(sync_cancel ? "Sync cancelled. Press A to retry." : "Sync failed. Press A to retry.", NULL, 0);
		UI_renderButtonHintBar(screen, (char*[]){"B", "EXIT", "A", "RETRY", NULL});
		break;

	case STATE_DONE:
		render_log_page("Sync complete!", NULL, 0);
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
		case STATE_CONFIRM: {
			static time_t shown_minute = 0;
			time_t minute = time(NULL) / 60; // the screen shows the clock
			if (minute != shown_minute) {
				shown_minute = minute;
				dirty = true;
			}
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
		} break;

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
