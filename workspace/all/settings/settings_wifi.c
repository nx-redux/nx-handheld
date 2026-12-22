#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>

#include "settings_wifi.h"
#include "defines.h"
#include "api.h"
#include "ui_list.h"
#include "settings_rows.h"
#include "ui_keyboard.h"
#include "ui_confirmdialog.h"

// ============================================
// WiFi Network Info (attached to user_data)
// ============================================

typedef struct {
	char ssid[SSID_MAX];
	int rssi;
	WifiSecurityType security;
	int connected;
	int known;
} WifiNetworkInfo;

// ============================================
// Static items
// ============================================

#define WIFI_STATIC_COUNT 2
#define WIFI_IDX_TOGGLE 0
#define WIFI_IDX_DIAG 1

static const char* on_off_labels[] = {"Off", "On"};

// ============================================
// Scanner thread state
// ============================================

// One scanner thread at most. A page re-opened while the thread is still busy
// with the last visit leaves it running: it ends that visit, then serves this one.
static pthread_mutex_t wifi_scanner_mtx = PTHREAD_MUTEX_INITIALIZER;
static int wifi_scanner_alive = 0;	// under wifi_scanner_mtx
static int wifi_visit_count = 0;	// UI thread only
static volatile int wifi_visit = 0; // the open page's visit, 0 while it is closed; written under wifi_scanner_mtx

// ============================================
// Network options submenu (allocated per-network)
// ============================================

typedef struct {
	SettingsPage page;
	SettingItem items[4]; // max: Connect, Disconnect, Forget, + safety margin
	WifiNetworkInfo net_info;
} WifiNetworkOptions;

// Forward declarations
static void wifi_on_show(SettingsPage* page);
static void wifi_on_hide(SettingsPage* page);
static void wifi_on_tick(SettingsPage* page);
static void wifi_network_draw(SDL_Surface* screen, SettingItem* item,
							  int x, int y, int w, int h, int selected);

// ============================================
// WiFi toggle (blocking with overlay)
// ============================================

// File-scope context: the worker is detached and can outlive wifi_set_toggle()
// (the user may press B to stop waiting before WIFI_enable returns), so its
// completion writes must not target a freed stack frame. The busy flag rejects
// a second toggle until the running worker releases the shared context.
static struct {
	int val;
	volatile int done;
	volatile int busy;
} wifi_toggle_ctx;

static void* wifi_toggle_thread(void* arg) {
	(void)arg;
	WIFI_enable(wifi_toggle_ctx.val ? true : false);
	wifi_toggle_ctx.done = 1;
	wifi_toggle_ctx.busy = 0;
	return NULL;
}

static int wifi_get_toggle(void) {
	return WIFI_enabled() ? 1 : 0;
}

static void wifi_set_toggle(int val) {
	SettingsPage* page = settings_menu_current();
	if (!page || !page->screen)
		return;
	if (wifi_toggle_ctx.busy) // a toggle is still running in the background
		return;

	wifi_toggle_ctx.val = val;

	const char* title = val ? "Enabling WiFi..." : "Disabling WiFi...";
	settings_run_async(page->screen, title, wifi_toggle_thread, NULL,
					   &wifi_toggle_ctx.done, &wifi_toggle_ctx.busy);

	// Re-sync with actual hardware state
	settings_item_sync(&page->items[WIFI_IDX_TOGGLE]);
}

static int wifi_get_diag(void) {
	return WIFI_diagnosticsEnabled() ? 1 : 0;
}

static void wifi_set_diag(int val) {
	WIFI_diagnosticsEnable(val ? true : false);
}

// ============================================
// Network option actions
// ============================================

static WifiNetworkOptions* active_net_options = NULL;
// Screen of the Network page, captured when a network is opened: the options
// submenu has no screen of its own, and the connect overlay + failure dialogs
// need one.
static SDL_Surface* wifi_screen = NULL;

// File-scope for the same reason as wifi_toggle_ctx: the worker is detached
// and outlives the wait when the user presses B, so it must not write into a
// stack frame that is already gone.
static struct {
	char ssid[SSID_MAX];
	WifiSecurityType security;
	char pass[128];
	int has_pass;
	volatile int done;
	volatile int busy;
	int result;
} wifi_connect_ctx;

static void* wifi_connect_thread(void* arg) {
	(void)arg;
	wifi_connect_ctx.result = wifi_connect_ctx.has_pass
								  ? WIFI_connectPass(wifi_connect_ctx.ssid, wifi_connect_ctx.security, wifi_connect_ctx.pass)
								  : WIFI_connect(wifi_connect_ctx.ssid, wifi_connect_ctx.security);
	memset(wifi_connect_ctx.pass, 0, sizeof(wifi_connect_ctx.pass));
	wifi_connect_ctx.done = 1;
	wifi_connect_ctx.busy = 0;
	return NULL;
}

// One connect attempt behind the cancellable "Connecting..." overlay. Returns
// true with *result set when the attempt completed; false when it did not
// finish on this call, i.e. a previous attempt is still running or the user
// stopped waiting (the worker finishes in the background and cleans up after
// itself).
static bool wifi_run_connect(const WifiNetworkInfo* info, const char* password, int* result) {
	if (wifi_connect_ctx.busy)
		return false;
	snprintf(wifi_connect_ctx.ssid, sizeof(wifi_connect_ctx.ssid), "%s", info->ssid);
	wifi_connect_ctx.security = info->security;
	wifi_connect_ctx.has_pass = (password != NULL);
	snprintf(wifi_connect_ctx.pass, sizeof(wifi_connect_ctx.pass), "%s", password ? password : "");
	wifi_connect_ctx.result = WIFI_CONNECT_ERROR;

	char title[SSID_MAX + 32];
	snprintf(title, sizeof(title), "Connecting to %s...", info->ssid);
	settings_run_async(wifi_screen, title, wifi_connect_thread, NULL,
					   &wifi_connect_ctx.done, &wifi_connect_ctx.busy);
	if (!wifi_connect_ctx.done)
		return false;
	*result = wifi_connect_ctx.result;
	return true;
}

static void wifi_action_connect(void) {
	if (!active_net_options || !wifi_screen)
		return;
	WifiNetworkInfo info = active_net_options->net_info;
	bool need_pass = !(info.known || info.security == SECURITY_NONE);
	char msg[SSID_MAX + 96];

	for (;;) {
		char* password = NULL;
		if (need_pass) {
			password = UIKeyboard_open("Enter WiFi Password");
			PAD_poll();
			PAD_reset();
			if (!password)
				break; // cancelled
			size_t len = strlen(password);
			if (len < 8 || len > 63) { // the WPA passphrase limits
				memset(password, 0, len);
				free(password);
				if (!UI_confirmModalHints(wifi_screen, "Incorrect password", "A Wi-Fi password has 8 to 63 characters.",
										  (char*[]){"B", "BACK", "A", "RETRY", NULL}, NULL, false, true))
					break;
				continue;
			}
		}

		int result = WIFI_CONNECT_ERROR;
		bool completed = wifi_run_connect(&info, password, &result);
		if (password) {
			memset(password, 0, strlen(password));
			free(password);
		}

		if (!completed || result == WIFI_CONNECT_OK)
			break;

		if (result != WIFI_CONNECT_WRONG_KEY) {
			snprintf(msg, sizeof(msg), "Could not join \"%s\". Check that the network is in range and try again.", info.ssid);
			UI_confirmModalHints(wifi_screen, "Connection failed", msg,
								 (char*[]){"A", "OK", NULL}, NULL, false, true);
			break;
		}

		// The supplicant rejected the key: offer to type it again. This is also
		// the way out of a saved profile whose password has changed, without
		// having to Forget the network first.
		snprintf(msg, sizeof(msg), "Could not join \"%s\". Check the password and try again.", info.ssid);
		if (!UI_confirmModalHints(wifi_screen, "Incorrect password", msg,
								  (char*[]){"B", "BACK", "A", "RETRY", NULL}, NULL, false, true))
			break;
		need_pass = true;
	}

	PAD_reset();		 // clear input state so A press doesn't re-trigger on the network list
	settings_menu_pop(); // back from the options submenu to the network list
}

static void wifi_action_disconnect(void) {
	WIFI_disconnect();
	settings_menu_pop();
}

static void wifi_action_forget(void) {
	if (!active_net_options)
		return;
	WifiNetworkInfo* info = &active_net_options->net_info;
	WIFI_forget(info->ssid, info->security);
	settings_menu_pop();
}

// ============================================
// Build network options submenu
// ============================================

static void build_network_options(WifiNetworkOptions* opts, WifiNetworkInfo* info) {
	memset(opts, 0, sizeof(*opts));
	opts->net_info = *info;
	opts->page.title = opts->net_info.ssid;
	opts->page.items = opts->items;
	opts->page.is_list = 0;
	opts->page.dynamic_start = -1;

	int idx = 0;

	if (info->connected) {
		opts->items[idx] = (SettingItem){
			.name = "Disconnect",
			.desc = "",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = wifi_action_disconnect,
		};
		idx++;

		opts->items[idx] = (SettingItem){
			.name = "Forget",
			.desc = "Forget its saved password.",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = wifi_action_forget,
		};
		idx++;
	} else if (info->known) {
		opts->items[idx] = (SettingItem){
			.name = "Connect",
			.desc = "",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = wifi_action_connect,
		};
		idx++;

		opts->items[idx] = (SettingItem){
			.name = "Forget",
			.desc = "Forget its saved password.",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = wifi_action_forget,
		};
		idx++;
	} else if (info->security == SECURITY_WEP || info->security == SECURITY_UNSUPPORTED) {
		// Joining sets only a WPA password or an open network
		opts->items[idx] = (SettingItem){
			.name = "Not supported",
			.desc = "This network's security type cannot be joined.",
			.type = ITEM_STATIC,
			.visible = 1,
		};
		idx++;
	} else {
		opts->items[idx] = (SettingItem){
			.name = "Connect",
			.desc = info->security != SECURITY_NONE ? "Asks for its password." : "",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = wifi_action_connect,
		};
		idx++;
	}

	opts->page.item_count = idx;
}

// ============================================
// Network list item: open options on A press
// ============================================

// Pool of network option submenus (reused)
#define MAX_NET_OPTIONS 32
static WifiNetworkOptions net_options_pool[MAX_NET_OPTIONS];
static int net_options_used = 0;

static void wifi_network_press(void) {
	// This gets called when A is pressed on a network item.
	// We need to find which network was selected from the current page.
	SettingsPage* page = settings_menu_current();
	if (!page)
		return;

	// Copy the network info out under the page lock: the scanner thread
	// rebuilds page->items[] and network_info_pool under the wrlock, and
	// this handler runs after the menu loop released its read lock.
	WifiNetworkInfo info;
	int have_info = 0;
	pthread_rwlock_rdlock(&page->lock);
	SettingItem* sel = settings_page_visible_item(page, page->selected);
	if (sel && sel->user_data) {
		info = *(WifiNetworkInfo*)sel->user_data;
		have_info = 1;
	}
	pthread_rwlock_unlock(&page->lock);
	if (!have_info)
		return;
	wifi_screen = page->screen;

	// Reuse options pool
	if (net_options_used >= MAX_NET_OPTIONS)
		net_options_used = 0;
	WifiNetworkOptions* opts = &net_options_pool[net_options_used++];
	active_net_options = opts;

	build_network_options(opts, &info);
	settings_menu_push(&opts->page);
}

// ============================================
// Custom draw for network items
// ============================================

static void wifi_network_draw(SDL_Surface* screen, SettingItem* item,
							  int x, int y, int w, int h, int selected) {
	WifiNetworkInfo* info = (WifiNetworkInfo*)item->user_data;
	if (!info)
		return;

	TTF_Font* f = font.small;
	SDL_Color text_color = UI_getListTextColor(0); // the list text on the plate too

	// SSID text (fitted before the icons on the right)
	char truncated[128];
	int max_text_w = w - NX_DP(SETTINGS_ROW_INSET_DP) * 2 - SCALE1(48); // room for icons
	GFX_truncateText(f, info->ssid, truncated, sizeof(truncated), max_text_w, 0);

	// No pill: the Settings rows draw the selected row's plate behind this (settings_rows.c)
	(void)selected;

	int text_x = x + NX_DP(SETTINGS_ROW_INSET_DP);
	int text_y = y + (h - TTF_FontHeight(f)) / 2;

	SDL_Surface* text_surf = GFX_renderText(f, truncated, text_color);
	if (text_surf) {
		SDL_BlitSurface(text_surf, NULL, screen, &(SDL_Rect){text_x, text_y, 0, 0});
		SDL_FreeSurface(text_surf);
	}

	// Right-side icons
	int icon_x = x + w - NX_DP(SETTINGS_ROW_INSET_DP);

	// Connected checkmark or lock icon
	if (info->connected) {
		SDL_Rect icon_rect;
		GFX_assetRect(ASSET_CHECKCIRCLE, &icon_rect);
		icon_x -= icon_rect.w;
		GFX_blitAsset(ASSET_CHECKCIRCLE, NULL, screen,
					  &(SDL_Rect){icon_x, y + (h - icon_rect.h) / 2, 0, 0});
		icon_x -= SCALE1(4);
	} else if (info->security != SECURITY_NONE) {
		SDL_Rect icon_rect;
		GFX_assetRect(ASSET_LOCK, &icon_rect);
		icon_x -= icon_rect.w;
		GFX_blitAsset(ASSET_LOCK, NULL, screen,
					  &(SDL_Rect){icon_x, y + (h - icon_rect.h) / 2, 0, 0});
		icon_x -= SCALE1(4);
	}

	// Signal strength icon
	int signal_asset;
	if (info->rssi > -50)
		signal_asset = ASSET_WIFI;
	else if (info->rssi > -70)
		signal_asset = ASSET_WIFI_MED;
	else
		signal_asset = ASSET_WIFI_LOW;

	SDL_Rect sig_rect;
	GFX_assetRect(signal_asset, &sig_rect);
	icon_x -= sig_rect.w;
	GFX_blitAsset(signal_asset, NULL, screen,
				  &(SDL_Rect){icon_x, y + (h - sig_rect.h) / 2, 0, 0});
}

// ============================================
// Scanner Thread
// ============================================

// Interruptible sleep: returns early if wifi_visit becomes 0
static void wifi_sleep(int seconds) {
	settings_scanner_sleep(seconds, &wifi_visit, NULL);
}

// Pool of WifiNetworkInfo for dynamic items
static WifiNetworkInfo network_info_pool[SCAN_MAX_RESULTS];
static int network_info_count = 0;

// Hint text for the connected network's row. Written only under the page wrlock
// (below) and read by the renderer, which holds the rdlock, so it needs no
// extra mutex.
static char wifi_conn_desc[64];

// Scans until the visit ends
static void wifi_scan_visit(SettingsPage* page, int visit) {
	while (wifi_visit == visit) {
		if (!WIFI_enabled()) {
			// WiFi disabled - clear dynamic items
			pthread_rwlock_wrlock(&page->lock);
			if (page->dynamic_start >= 0)
				page->item_count = page->dynamic_start;
			network_info_count = 0;
			page->needs_layout = 1;
			pthread_rwlock_unlock(&page->lock);
			wifi_sleep(5);
			continue;
		}

		// Get connection info
		struct WIFI_connection conn;
		int has_conn = (WIFI_connectionInfo(&conn) == 0 && conn.valid);

		// Scan networks
		struct WIFI_network networks[SCAN_MAX_RESULTS];
		int count = WIFI_scan(networks, SCAN_MAX_RESULTS);

		if (count > 0) {
			// Deduplicate by SSID (keep strongest signal)
			struct WIFI_network deduped[SCAN_MAX_RESULTS];
			int dedup_count = 0;

			for (int i = 0; i < count; i++) {
				if (networks[i].ssid[0] == '\0')
					continue;

				int found = 0;
				for (int j = 0; j < dedup_count; j++) {
					if (strcmp(deduped[j].ssid, networks[i].ssid) == 0) {
						if (networks[i].rssi > deduped[j].rssi)
							deduped[j] = networks[i];
						found = 1;
						break;
					}
				}
				if (!found && dedup_count < SCAN_MAX_RESULTS) {
					deduped[dedup_count++] = networks[i];
				}
			}

			// Each lookup runs wpa_cli, so it stays outside the page lock: the UI
			// thread waits on that lock for input and drawing
			bool known[SCAN_MAX_RESULTS];
			for (int i = 0; i < dedup_count && i < page->max_items; i++)
				known[i] = WIFI_isKnown(deduped[i].ssid, deduped[i].security);

			// Save selected SSID for restoration
			char selected_ssid[SSID_MAX] = "";
			pthread_rwlock_rdlock(&page->lock);
			if (page->selected >= page->dynamic_start && page->dynamic_start >= 0) {
				SettingItem* sel = settings_page_visible_item(page, page->selected);
				if (sel && sel->user_data) {
					WifiNetworkInfo* info = (WifiNetworkInfo*)sel->user_data;
					strncpy(selected_ssid, info->ssid, sizeof(selected_ssid) - 1);
				}
			}
			pthread_rwlock_unlock(&page->lock);

			// Rebuild dynamic items
			pthread_rwlock_wrlock(&page->lock);

			// Hint for the connected row: append the current IP when we have one.
			if (has_conn && conn.ip[0])
				snprintf(wifi_conn_desc, sizeof(wifi_conn_desc), "Connected, IP %s", conn.ip);
			else
				snprintf(wifi_conn_desc, sizeof(wifi_conn_desc), "Connected");

			int dyn_start = page->dynamic_start;
			if (dyn_start < 0)
				dyn_start = WIFI_STATIC_COUNT;

			network_info_count = 0;
			int item_idx = dyn_start;

			for (int i = 0; i < dedup_count && item_idx < page->max_items; i++) {
				WifiNetworkInfo* ninfo = &network_info_pool[network_info_count++];
				strncpy(ninfo->ssid, deduped[i].ssid, sizeof(ninfo->ssid) - 1);
				ninfo->rssi = deduped[i].rssi;
				ninfo->security = deduped[i].security;
				ninfo->connected = (has_conn && strcmp(conn.ssid, deduped[i].ssid) == 0);
				ninfo->known = known[i];

				page->items[item_idx] = (SettingItem){
					.name = ninfo->ssid,
					.desc = ninfo->connected ? wifi_conn_desc : "",
					.type = ITEM_BUTTON,
					.visible = 1,
					.on_press = wifi_network_press,
					.custom_draw = wifi_network_draw,
					.user_data = ninfo,
				};
				item_idx++;
			}

			page->item_count = item_idx;

			// Restore selection by SSID
			if (selected_ssid[0]) {
				for (int i = dyn_start; i < item_idx; i++) {
					WifiNetworkInfo* ninfo = (WifiNetworkInfo*)page->items[i].user_data;
					if (ninfo && strcmp(ninfo->ssid, selected_ssid) == 0) {
						page->selected = settings_page_actual_to_visible(page, i);
						break;
					}
				}
			}

			page->needs_layout = 1;
			pthread_rwlock_unlock(&page->lock);
		} else if (count == 0) {
			// Clear stale dynamic items when scan returns empty (a failed one keeps them)
			pthread_rwlock_wrlock(&page->lock);
			if (page->dynamic_start >= 0)
				page->item_count = page->dynamic_start;
			network_info_count = 0;
			page->needs_layout = 1;
			pthread_rwlock_unlock(&page->lock);
		}

		if (wifi_visit == visit)
			wifi_sleep(3);
	}
}

static void* wifi_scanner(void* arg) {
	for (;;) {
		pthread_mutex_lock(&wifi_scanner_mtx);
		int visit = wifi_visit;
		if (!visit)
			wifi_scanner_alive = 0;
		pthread_mutex_unlock(&wifi_scanner_mtx);
		if (!visit)
			return NULL;
		wifi_scan_visit((SettingsPage*)arg, visit);
	}
}

static void wifi_open_visit(SettingsPage* page) {
	pthread_mutex_lock(&wifi_scanner_mtx);
	wifi_visit = ++wifi_visit_count;
	if (!wifi_scanner_alive) {
		pthread_t t;
		if (pthread_create(&t, NULL, wifi_scanner, page) == 0) {
			pthread_detach(t);
			wifi_scanner_alive = 1;
		}
	}
	pthread_mutex_unlock(&wifi_scanner_mtx);
}

static void wifi_close_visit(void) {
	pthread_mutex_lock(&wifi_scanner_mtx);
	wifi_visit = 0;
	pthread_mutex_unlock(&wifi_scanner_mtx);
}

// ============================================
// Page Lifecycle
// ============================================

static void wifi_on_show(SettingsPage* page) {
	WIFI_init();

	// Sync static items
	settings_item_sync(&page->items[WIFI_IDX_TOGGLE]);
	settings_item_sync(&page->items[WIFI_IDX_DIAG]);

	wifi_open_visit(page);
}

static void wifi_on_hide(SettingsPage* page) {
	(void)page;
	wifi_close_visit();
}

static void wifi_on_tick(SettingsPage* page) {
	// Process pending layout changes from scanner thread
	if (page->needs_layout) {
		page->needs_layout = 0;
		int vis = settings_page_visible_count(page);
		if (page->selected >= vis && vis > 0)
			page->selected = vis - 1;
	}

	// Show scanning hint when WiFi is on but no networks listed yet
	if (WIFI_enabled() && page->dynamic_start >= 0 && page->item_count <= page->dynamic_start) {
		page->status_msg = "Scanning for networks...";
	} else {
		page->status_msg = NULL;
	}
}

// ============================================
// Page Creation
// ============================================

SettingsPage* wifi_page_create(void) {
	SettingsPage* page = calloc(1, sizeof(SettingsPage));
	if (!page)
		return NULL;
	page->title = "Settings | Network";
	page->is_list = 0;
	page->dynamic_start = WIFI_STATIC_COUNT;
	page->max_items = WIFI_MAX_ITEMS;
	page->items = calloc(WIFI_MAX_ITEMS, sizeof(SettingItem));
	if (!page->items) {
		free(page);
		return NULL;
	}

	settings_page_init_lock(page);

	// WiFi toggle
	page->items[WIFI_IDX_TOGGLE] = (SettingItem){
		.name = "Wi-Fi",
		.desc = "",
		.type = ITEM_CYCLE,
		.visible = 1,
		.labels = on_off_labels,
		.label_count = 2,
		.get_value = wifi_get_toggle,
		.set_value = wifi_set_toggle,
	};

	// WiFi diagnostics
	page->items[WIFI_IDX_DIAG] = (SettingItem){
		.name = "Wi-Fi diagnostics",
		.desc = "Log Wi-Fi activity for troubleshooting.",
		.type = ITEM_CYCLE,
		.visible = 1,
		.labels = on_off_labels,
		.label_count = 2,
		.get_value = wifi_get_diag,
		.set_value = wifi_set_diag,
	};

	page->item_count = WIFI_STATIC_COUNT;

	page->on_show = wifi_on_show;
	page->on_hide = wifi_on_hide;
	page->on_tick = wifi_on_tick;

	return page;
}

void wifi_page_destroy(SettingsPage* page) {
	if (!page)
		return;
	wifi_close_visit();
	// Don't join or wait — process exit cleans up all threads and memory
}
