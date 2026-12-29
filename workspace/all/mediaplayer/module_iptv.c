#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "api.h"
#include "module_common.h"
#include "module_iptv.h"
#include "iptv.h"
#include "iptv_curated.h"
#include "iptv_text.h"
#include "stream_probe.h"
#include "wifi.h"
#include "display_helper.h"
#include "ffplay_engine.h"
#include "ui_confirmdialog.h"
#include "ui_iptv.h"
#include "vp_icons.h"
#include "ui_listview.h"
#include "ui_loadingoverlay.h"
#include "ui_progressmodal.h"
#include "ui_toast.h"

// Module states
typedef enum {
	IPTV_STATE_USER_CHANNELS,	  // Main screen: user's saved channels
	IPTV_STATE_CURATED_COUNTRIES, // Browse curated countries
	IPTV_STATE_CURATED_CHANNELS	  // Browse curated channels in a country
} IPTVModuleState;

// Context-menu item ids (user-channels page)
#define IPTV_CTX_BROWSE 1  // browse/manage curated channels
#define IPTV_CTX_REMOVE 2  // remove the selected user channel
#define IPTV_CTX_REFRESH 3 // re-fetch the current browse screen from iptv-org

// One-time note that channels come from the public iptv-org index.
static bool disclaimer_shown = false;

// Curated browse state (each list's selection and scroll live in the ListViews
// owned by ui_iptv.c - see IPTVUserChannels_view(), IPTVCuratedCountries_view()
// and IPTVCuratedChannels_view())
static const char* curated_selected_country_code = NULL;
static char curated_toast_message[128] = "";
static uint32_t curated_toast_time = 0;

// Toast for the user-channels (My Channels) screen — e.g. a playback failure.
static char user_toast_message[128] = "";
static uint32_t user_toast_time = 0;

// Sorted channel index mapping for alphabetical display. Allocated per
// country by sort_channel_indices (some countries carry well over
// 1000 channels).
static int* sorted_channel_indices = NULL;
static int sorted_channel_count = 0;

// qsort comparator context: the channel array the indices point into. The
// list is immutable for the duration of the sort, so a file-static base is
// safe (qsort has no user-data argument).
static const CuratedTVChannel* sort_channels_base = NULL;

static int compare_channel_index_by_name(const void* a, const void* b) {
	int ia = *(const int*)a;
	int ib = *(const int*)b;
	int r = strcasecmp(sort_channels_base[ia].name, sort_channels_base[ib].name);
	if (r != 0)
		return r;
	return ia - ib; // stable: equal names keep playlist order
}

static void sort_channel_indices(const char* country_code) {
	free(sorted_channel_indices);
	sorted_channel_indices = NULL;
	sorted_channel_count = 0;

	int sc = 0;
	const CuratedTVChannel* cs = IPTV_curated_get_channels(country_code, &sc);
	if (sc <= 0)
		return;
	sorted_channel_indices = malloc(sizeof(int) * sc);
	if (!sorted_channel_indices)
		return;
	sorted_channel_count = sc;
	for (int i = 0; i < sorted_channel_count; i++)
		sorted_channel_indices[i] = i;
	// O(n log n): the list is uncapped (the US playlist alone is ~1,500
	// entries) and this runs on the UI thread after the loading overlay.
	sort_channels_base = cs;
	qsort(sorted_channel_indices, sorted_channel_count, sizeof(int), compare_channel_index_by_name);
	sort_channels_base = NULL;
}

// Point the channels list at a country's channels, sorted by name, with the
// cursor on the first one.
static void load_channel_rows(const char* country_code) {
	sort_channel_indices(country_code);
	int n = 0;
	const CuratedTVChannel* channels = IPTV_curated_get_channels(country_code, &n);
	IPTVCuratedChannels_setRows(channels, sorted_channel_indices, sorted_channel_count);
}

void IPTVModule_cleanup(void) {
	free(sorted_channel_indices);
	sorted_channel_indices = NULL;
	sorted_channel_count = 0;
}

static bool confirm_remove(SDL_Surface* screen, const char* channel_name) {
	return UI_confirmModal(screen, "Remove Channel?", channel_name, ModuleCommon_quitFlag(), true, true);
}

// The page over a list download; B cancels it.
typedef struct {
	SDL_Surface* screen;
	const char* status;
	WgetDownloadJob* job;
} ListFetchPage;

static bool list_fetch_poll(void* ctx, UIProgressFrame* f) {
	const ListFetchPage* page = ctx;
	if (page->job->done)
		return true;
	f->tool = "Media Player | Online TV";
	f->status = page->status;
	if (page->job->progress > 0) // some answers name no size: no bar
		f->progress = page->job->progress;
	f->cancellable = true;
	return false;
}

static void list_fetch_cancel(void* ctx) {
	((ListFetchPage*)ctx)->job->cancel = true;
}

static void list_fetch_wait(WgetDownloadJob* job, void* ctx) {
	ListFetchPage* page = ctx;
	page->job = job;
	GFX_clearLayers(LAYER_SCROLLTEXT);
	UI_clearToast();
	if (!UI_runProgressLoop(page->screen, list_fetch_poll, list_fetch_cancel, page, ModuleCommon_quitFlag()))
		job->cancel = true; // a quit leaves the loop without asking
}

// Fetch (with a progress page) the iptv-org country list.
// Returns the loaded count, -1 on failure or NET_CACHE_CANCELLED.
static int browse_load_countries(SDL_Surface* screen, IndicatorType show_setting, bool force) {
	Wifi_ensureConnected(screen, show_setting);
	UI_renderLoadingOverlay(screen, "Online TV", "Loading channel list...");
	GFX_flip(screen);
	ListFetchPage page = {.screen = screen, .status = "Loading channel list..."};
	return IPTV_curated_loadCountries(force, list_fetch_wait, &page);
}

// The same for one country's channels.
static int browse_load_channels(SDL_Surface* screen, IndicatorType show_setting,
								const char* code, bool force) {
	Wifi_ensureConnected(screen, show_setting);
	UI_renderLoadingOverlay(screen, "Online TV", "Loading channels...");
	GFX_flip(screen);
	ListFetchPage page = {.screen = screen, .status = "Loading channels..."};
	return IPTV_curated_loadCountryChannels(code, force, list_fetch_wait, &page);
}

// Load the country list and enter the curated-countries screen. On the first
// successful browse, surfaces the iptv-org disclaimer; on failure, an error
// toast (both shown on the countries screen). A cancel stays on the page it came from.
static void enter_country_browse(SDL_Surface* screen, IndicatorType show_setting,
								 IPTVModuleState* state, bool force) {
	int n = browse_load_countries(screen, show_setting, force);
	if (n == NET_CACHE_CANCELLED)
		return;
	if (n < 0) {
		snprintf(curated_toast_message, sizeof(curated_toast_message), "Couldn't load - check Wi-Fi");
	} else if (!disclaimer_shown) {
		snprintf(curated_toast_message, sizeof(curated_toast_message), "From iptv-org - availability varies");
		disclaimer_shown = true;
	} else {
		curated_toast_message[0] = '\0';
	}
	curated_toast_time = SDL_GetTicks();
	UI_listViewReset(IPTVCuratedCountries_view(),
					 IPTV_curated_get_country_count(),
					 IPTV_curated_get_countries());
	*state = IPTV_STATE_CURATED_COUNTRIES;
}

ModuleExitReason IPTVModule_run(SDL_Surface* screen) {
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	IPTVModuleState state = IPTV_STATE_USER_CHANNELS;

	while (1) {
		GFX_startFrame();
		PAD_poll();

		// SIGTERM/SIGINT (also what ends the confirm dialog early)
		if (ModuleCommon_quitRequested())
			return MODULE_EXIT_QUIT;

		// Handle curated countries browsing
		if (state == IPTV_STATE_CURATED_COUNTRIES) {
			ContextMenuItem ctx_items[2];
			int ctx_count = 0;
			ContextMenu_addItem(ctx_items, &ctx_count, "Refresh List", IPTV_CTX_REFRESH);
			ContextMenu_addItem(ctx_items, &ctx_count, "Quit App", CTX_ID_QUIT);

			GlobalInputResult global = ModuleCommon_handleGlobalInput(screen, &show_setting, ctx_items, ctx_count);
			if (global.should_quit)
				return MODULE_EXIT_QUIT;
			if (global.context_id == IPTV_CTX_REFRESH)
				enter_country_browse(screen, show_setting, &state, true);
			if (global.input_consumed) {
				if (global.dirty)
					dirty = 1;
				GFX_sync();
				continue;
			}

			// The ListView owns navigation; the module switches on actions.
			ListView* v = IPTVCuratedCountries_view();
			ListViewAction act = UI_listViewHandleInput(v);
			switch (act.type) {
			case LISTVIEW_ACTIVATED: {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				const CuratedTVCountry* countries = IPTV_curated_get_countries();
				const char* code = countries[act.index].code;
				int n = browse_load_channels(screen, show_setting, code, false);
				if (n == NET_CACHE_CANCELLED) {
					dirty = 1;
					continue;
				}
				curated_selected_country_code = code;
				load_channel_rows(curated_selected_country_code);
				if (n <= 0) {
					snprintf(curated_toast_message, sizeof(curated_toast_message),
							 n < 0 ? "Couldn't load channels" : "No channels for this country");
					curated_toast_time = SDL_GetTicks();
				} else {
					curated_toast_message[0] = '\0';
				}
				state = IPTV_STATE_CURATED_CHANNELS;
				dirty = 1;
				// Re-enter the loop so the channels screen renders next frame;
				// falling through would redraw the (old) countries screen and
				// consume `dirty`, leaving the channels list blank until input.
				continue;
			}
			case LISTVIEW_BACK:
				GFX_clearLayers(LAYER_SCROLLTEXT);
				state = IPTV_STATE_USER_CHANNELS;
				dirty = 1;
				continue; // render the user-channels screen next frame
			default:
				break;
			}
			// L1/R1: jump by first letter (the country list is long).
			if (PAD_justRepeated(BTN_R1)) {
				if (UI_listViewJumpInitial(v, +1))
					dirty = 1;
			} else if (PAD_justRepeated(BTN_L1)) {
				if (UI_listViewJumpInitial(v, -1))
					dirty = 1;
			}
			if (UI_listViewBusy(v))
				dirty = 1;

			ModuleCommon_PWR_update(&dirty, &show_setting);
			UI_tickToast(curated_toast_message, curated_toast_time, &dirty);
			if (dirty) {
				render_iptv_curated_countries(screen, show_setting,
											  curated_toast_message, curated_toast_time);
				GFX_flip(screen);
				dirty = 0;
			} else {
				UI_listViewTickIdle(v);
				GFX_sync();
			}
			continue;
		}

		// Handle curated channels browsing
		if (state == IPTV_STATE_CURATED_CHANNELS) {
			ContextMenuItem ctx_items[2];
			int ctx_count = 0;
			ContextMenu_addItem(ctx_items, &ctx_count, "Refresh List", IPTV_CTX_REFRESH);
			ContextMenu_addItem(ctx_items, &ctx_count, "Quit App", CTX_ID_QUIT);

			GlobalInputResult global = ModuleCommon_handleGlobalInput(screen, &show_setting, ctx_items, ctx_count);
			if (global.should_quit)
				return MODULE_EXIT_QUIT;
			if (global.context_id == IPTV_CTX_REFRESH) {
				// On failure the previously loaded list stays in place (see
				// IPTV_curated_loadCountryChannels), so only the toast changes.
				int n = browse_load_channels(screen, show_setting, curated_selected_country_code, true);
				ListView* lv = IPTVCuratedChannels_view();
				int prev_selected = lv->selected;
				load_channel_rows(curated_selected_country_code);
				// a refresh can shrink the list (iptv-org drops channels)
				if (lv->count > 0)
					lv->selected = (prev_selected < lv->count) ? prev_selected : lv->count - 1;
				if (n == NET_CACHE_CANCELLED) {
					curated_toast_message[0] = '\0';
				} else if (n < 0) {
					snprintf(curated_toast_message, sizeof(curated_toast_message), "Couldn't refresh - check Wi-Fi");
					curated_toast_time = SDL_GetTicks();
				} else if (n == 0) {
					snprintf(curated_toast_message, sizeof(curated_toast_message), "No channels for this country");
					curated_toast_time = SDL_GetTicks();
				} else {
					curated_toast_message[0] = '\0';
				}
				dirty = 1;
			}
			if (global.input_consumed) {
				if (global.dirty)
					dirty = 1;
				GFX_sync();
				continue;
			}

			ListView* v = IPTVCuratedChannels_view();
			ListViewAction act = UI_listViewHandleInput(v);
			switch (act.type) {
			case LISTVIEW_ACTIVATED: {
				int channel_count = 0;
				const CuratedTVChannel* channels = IPTV_curated_get_channels(curated_selected_country_code, &channel_count);
				const CuratedTVChannel* channel = &channels[sorted_channel_indices[act.index]];
				if (IPTV_userChannelExists(channel->url)) {
					// Already added - confirm removal
					if (confirm_remove(screen, channel->name)) {
						IPTV_removeUserChannelByUrl(channel->url);
						snprintf(curated_toast_message, sizeof(curated_toast_message), "Removed: %s", channel->name);
						curated_toast_time = SDL_GetTicks();
					}
				} else {
					// Save without the browser's status tags (e.g. "[Geo-blocked]").
					char clean_name[IPTV_MAX_NAME];
					IPTV_stripNameTags(channel->name, clean_name, sizeof(clean_name));
					if (IPTV_addUserChannel(clean_name, channel->url, channel->category, channel->logo, channel->decryption_key) >= 0) {
						// No toast on success: the [+] marker already shows the
						// channel was added.
						curated_toast_message[0] = '\0';
					} else {
						snprintf(curated_toast_message, sizeof(curated_toast_message), "Maximum %d channels reached", IPTV_MAX_USER_CHANNELS);
						curated_toast_time = SDL_GetTicks();
					}
				}
				dirty = 1;
				break;
			}
			case LISTVIEW_BACK:
				GFX_clearLayers(LAYER_SCROLLTEXT);
				curated_toast_message[0] = '\0';
				UI_clearToast();
				state = IPTV_STATE_CURATED_COUNTRIES;
				dirty = 1;
				continue;
			default:
				break;
			}
			// L1/R1: jump by first letter (same convention as the country list).
			if (PAD_justRepeated(BTN_R1)) {
				if (UI_listViewJumpInitial(v, +1))
					dirty = 1;
			} else if (PAD_justRepeated(BTN_L1)) {
				if (UI_listViewJumpInitial(v, -1))
					dirty = 1;
			}
			if (UI_listViewBusy(v))
				dirty = 1;

			ModuleCommon_PWR_update(&dirty, &show_setting);
			UI_tickToast(curated_toast_message, curated_toast_time, &dirty);
			if (dirty) {
				render_iptv_curated_channels(screen, show_setting, curated_selected_country_code,
											 curated_toast_message, curated_toast_time);
				GFX_flip(screen);
				dirty = 0;
			} else {
				UI_listViewTickIdle(v);
				GFX_sync();
			}
			continue;
		}

		// IPTV_STATE_USER_CHANNELS (main screen)
		const IPTVChannel* channels = IPTV_getUserChannels();
		int user_count = IPTV_getUserChannelCount();
		ListView* v = IPTVUserChannels_view();

		// Context menu for this page (MENU tap): browse the curated catalog,
		// remove the selected channel, quit.
		ContextMenuItem ctx_items[3];
		int ctx_count = 0;
		ContextMenu_addItem(ctx_items, &ctx_count, "Browse Channels", IPTV_CTX_BROWSE);
		if (user_count > 0 && v->selected >= 0 && v->selected < user_count)
			ContextMenu_addItem(ctx_items, &ctx_count, "Remove Channel", IPTV_CTX_REMOVE);
		ContextMenu_addItem(ctx_items, &ctx_count, "Quit App", CTX_ID_QUIT);

		GlobalInputResult global = ModuleCommon_handleGlobalInput(screen, &show_setting, ctx_items, ctx_count);
		if (global.should_quit)
			return MODULE_EXIT_QUIT;
		if (global.context_id > 0) {
			switch (global.context_id) {
			case IPTV_CTX_BROWSE:
				enter_country_browse(screen, show_setting, &state, false);
				break;
			case IPTV_CTX_REMOVE:
				if (v->selected >= 0 && v->selected < user_count) {
					int target = v->selected;
					if (confirm_remove(screen, channels[target].name)) {
						// Content changed: reset the view to the rebuilt array
						// (glide snap + marquee clear), then restore the cursor,
						// clamped to the new count.
						IPTV_removeUserChannel(target);
						int left = IPTV_getUserChannelCount();
						UI_listViewReset(v, left, IPTV_getUserChannels());
						if (left > 0)
							v->selected = (target < left) ? target : left - 1;
					}
				}
				break;
			}
			dirty = 1;
		}
		if (global.input_consumed) {
			if (global.dirty)
				dirty = 1;
			GFX_sync();
			continue;
		}

		// The ListView owns navigation; the module switches on actions.
		ListViewAction act = UI_listViewHandleInput(v);
		switch (act.type) {
		case LISTVIEW_ACTIVATED:
			if (act.index >= 0 && act.index < user_count) {
				const IPTVChannel* ch = &channels[act.index];

				// Ensure WiFi, then show a loading screen instead of the black
				// frame while ffplay connects.
				Wifi_ensureConnected(screen, show_setting);
				UI_renderLoadingOverlay(screen, ch->name, "Connecting...");
				GFX_flip(screen);

				// Fast reachability probe: a dead/geo-blocked stream fails here
				// in a few seconds without a long black-screen hang.
				if (!Stream_probeReachable(ch->url)) {
					snprintf(user_toast_message, sizeof(user_toast_message),
							 "Unavailable - offline or geo-blocked");
					user_toast_time = SDL_GetTicks();
					GFX_clearLayers(LAYER_SCROLLTEXT);
					dirty = 1;
					break;
				}

				FfplayConfig config;
				memset(&config, 0, sizeof(config));
				config.is_stream = true;
				config.screen_width = screen->w;
				strncpy(config.path, ch->url, sizeof(config.path) - 1);
				strncpy(config.title, ch->name, sizeof(config.title) - 1);
				if (ch->decryption_key[0])
					strncpy(config.decryption_key, ch->decryption_key, sizeof(config.decryption_key) - 1);

				ModuleCommon_setAutosleepDisabled(true);
				int rc = FfplayEngine_play(&config);
				// back in the channel list: auto-sleep applies again
				ModuleCommon_setAutosleepDisabled(false);

				// TG5050: display recovery creates a new screen surface
				screen = DisplayHelper_currentScreen(screen);

				// Fallback: the stream answered HTTP but ffplay couldn't play it
				// (bad codec/data, token-gated segments, mid-stream drop). ffplay
				// exits 0 even on a fatal open error, so trust FfplayEngine_lastFailed
				// over the exit code.
				if (FfplayEngine_lastFailed() || (rc != 0 && rc != FFPLAY_EXIT_AUDIO_CHANGED)) {
					snprintf(user_toast_message, sizeof(user_toast_message),
							 "Couldn't play this channel");
					user_toast_time = SDL_GetTicks();
				}

				Icons_init();
				GFX_clearLayers(LAYER_SCROLLTEXT);
				dirty = 1;
			}
			break;
		case LISTVIEW_BACK:
			GFX_clearLayers(LAYER_SCROLLTEXT);
			return MODULE_EXIT_TO_MENU;
		case LISTVIEW_BUTTON:
			// Empty list: A opens the curated browser (advertised as A/MANAGE).
			// Browse/remove otherwise live in the context menu (MENU tap).
			if (act.btn == BTN_A && user_count == 0) {
				enter_country_browse(screen, show_setting, &state, false);
				dirty = 1;
				continue;
			}
			break;
		default:
			break;
		}
		if (UI_listViewBusy(v))
			dirty = 1;

		ModuleCommon_PWR_update(&dirty, &show_setting);
		UI_tickToast(user_toast_message, user_toast_time, &dirty);
		if (dirty) {
			render_iptv_user_channels(screen, show_setting, user_toast_message, user_toast_time);
			GFX_flip(screen);
			dirty = 0;
		} else {
			UI_listViewTickIdle(v);
			GFX_sync();
		}
	}
}
