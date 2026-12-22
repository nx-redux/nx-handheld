#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>

#include "settings_bt.h"
#include "defines.h"
#include "api.h"
#include "ui_list.h"
#include "settings_rows.h"

// ============================================
// BT Device Info (attached to user_data)
// ============================================

typedef struct {
	char name[249];
	char addr[18];
	BluetoothDeviceType device_type;
	int paired;
	int connected;
} BtDeviceInfo;

// ============================================
// Static items
// ============================================

#define BT_STATIC_COUNT 2
#define BT_IDX_TOGGLE 0
#define BT_IDX_DIAG 1

static const char* on_off_labels[] = {"Off", "On"};

// ============================================
// Scanner thread state
// ============================================

// One scanner thread at most. A page re-opened while the thread is still busy
// with the last visit leaves it running: it ends that visit, then serves this one.
static pthread_mutex_t bt_scanner_mtx = PTHREAD_MUTEX_INITIALIZER;
static int bt_scanner_alive = 0;  // under bt_scanner_mtx
static int bt_visit_count = 0;	  // UI thread only
static volatile int bt_visit = 0; // the open page's visit, 0 while it is closed; written under bt_scanner_mtx
static volatile int bt_needs_refresh = 0;
static SettingsPage* bt_page_ref = NULL;

// ============================================
// BT device options submenu
// ============================================

typedef struct {
	SettingsPage page;
	SettingItem items[4];
	BtDeviceInfo dev_info;
} BtDeviceOptions;

// Forward declarations
static void bt_on_show(SettingsPage* page);
static void bt_on_hide(SettingsPage* page);
static void bt_on_tick(SettingsPage* page);
static void bt_device_draw(SDL_Surface* screen, SettingItem* item,
						   int x, int y, int w, int h, int selected);

// ============================================
// BT toggle (blocking with overlay)
// ============================================

// File-scope context: the worker is detached and can outlive bt_set_toggle()
// (the user may press B to stop waiting before BT_enable returns). Keeping the
// context in static storage — never on the caller's stack — means the thread's
// final writes land in valid memory, and the busy flag stops a second toggle
// from racing the first over the same context.
static struct {
	int val;
	volatile int done;
	volatile int busy;
} bt_toggle_ctx;

static void* bt_toggle_thread(void* arg) {
	(void)arg;
	BT_enable(bt_toggle_ctx.val ? true : false);
	bt_toggle_ctx.done = 1;
	bt_toggle_ctx.busy = 0;
	return NULL;
}

static int bt_get_toggle(void) {
	return BT_enabled() ? 1 : 0;
}

static void bt_set_toggle(int val) {
	SettingsPage* page = settings_menu_current();
	if (!page || !page->screen)
		return;
	if (bt_toggle_ctx.busy) // a toggle is still running in the background
		return;

	bt_toggle_ctx.val = val;

	const char* title = val ? "Enabling Bluetooth..." : "Disabling Bluetooth...";
	settings_run_async(page->screen, title, bt_toggle_thread, NULL,
					   &bt_toggle_ctx.done, &bt_toggle_ctx.busy);

	// Re-sync with actual hardware state
	settings_item_sync(&page->items[BT_IDX_TOGGLE]);
}

static int bt_get_diag(void) {
	return BT_diagnosticsEnabled() ? 1 : 0;
}

static void bt_set_diag(int val) {
	BT_diagnosticsEnable(val ? true : false);
}

// ============================================
// Device action callbacks (run blocking BT ops off UI thread)
// ============================================

static BtDeviceOptions* active_bt_options = NULL;

typedef struct {
	void (*action)(char* addr);
	char addr[18];
	volatile int done;
	volatile int busy;
} BtActionCtx;

// Static, not stack-allocated: bt_run_action may return (user presses B) while
// the blocking BT op is still running in the detached worker, so the context it
// writes on completion must remain valid. The busy flag rejects a second action
// until the first worker has finished with the shared context.
static BtActionCtx bt_action_ctx;

static void* bt_action_thread(void* arg) {
	(void)arg;
	bt_action_ctx.action(bt_action_ctx.addr);
	bt_action_ctx.done = 1;
	bt_action_ctx.busy = 0;
	return NULL;
}

static void bt_run_action(void (*action)(char*), const char* addr, const char* msg) {
	if (!bt_page_ref || !bt_page_ref->screen)
		return;

	if (bt_action_ctx.busy) // a previous action is still running in the background
		return;

	bt_action_ctx.action = action;
	bt_action_ctx.addr[0] = '\0';
	strncpy(bt_action_ctx.addr, addr, sizeof(bt_action_ctx.addr) - 1);
	bt_action_ctx.addr[sizeof(bt_action_ctx.addr) - 1] = '\0';

	// Use the owning bt page's screen, not settings_menu_current(): this runs
	// from the pushed device-options submenu, whose own screen is unset.
	settings_run_async(bt_page_ref->screen, msg, bt_action_thread, NULL,
					   &bt_action_ctx.done, &bt_action_ctx.busy);

	bt_needs_refresh = 1;
	settings_menu_pop();
}

static void bt_action_connect(void) {
	if (!active_bt_options)
		return;
	bt_run_action(BT_connect, active_bt_options->dev_info.addr, "Connecting...");
}

static void bt_action_disconnect(void) {
	if (!active_bt_options)
		return;
	bt_run_action(BT_disconnect, active_bt_options->dev_info.addr, "Disconnecting...");
}

static void bt_action_pair(void) {
	if (!active_bt_options)
		return;
	bt_run_action(BT_pair, active_bt_options->dev_info.addr, "Pairing...");
}

static void bt_action_unpair(void) {
	if (!active_bt_options)
		return;
	bt_run_action(BT_unpair, active_bt_options->dev_info.addr, "Unpairing...");
}

// ============================================
// Build device options submenu
// ============================================

static void build_bt_device_options(BtDeviceOptions* opts, BtDeviceInfo* info) {
	memset(opts, 0, sizeof(*opts));
	opts->dev_info = *info;
	opts->page.title = opts->dev_info.name;
	opts->page.items = opts->items;
	opts->page.is_list = 0;
	opts->page.dynamic_start = -1;

	int idx = 0;

	if (info->paired) {
		if (info->connected) {
			opts->items[idx] = (SettingItem){
				.name = "Disconnect",
				.desc = "",
				.type = ITEM_BUTTON,
				.visible = 1,
				.on_press = bt_action_disconnect,
			};
			idx++;
		} else {
			opts->items[idx] = (SettingItem){
				.name = "Connect",
				.desc = "",
				.type = ITEM_BUTTON,
				.visible = 1,
				.on_press = bt_action_connect,
			};
			idx++;
		}

		opts->items[idx] = (SettingItem){
			.name = "Unpair",
			.desc = "Forget this device; pair it again to use it.",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = bt_action_unpair,
		};
		idx++;
	} else {
		opts->items[idx] = (SettingItem){
			.name = "Pair",
			.desc = "",
			.type = ITEM_BUTTON,
			.visible = 1,
			.on_press = bt_action_pair,
		};
		idx++;
	}

	opts->page.item_count = idx;
}

// ============================================
// Device list item: open options on A press
// ============================================

#define MAX_BT_OPTIONS 32
static BtDeviceOptions bt_options_pool[MAX_BT_OPTIONS];
static int bt_options_used = 0;

static void bt_device_press(void) {
	SettingsPage* page = settings_menu_current();
	if (!page)
		return;

	// Copy the device info out under the page lock: the scanner thread
	// rebuilds page->items[] and device_info_pool under the wrlock, and
	// this handler runs after the menu loop released its read lock.
	BtDeviceInfo info;
	int have_info = 0;
	pthread_rwlock_rdlock(&page->lock);
	SettingItem* sel = settings_page_visible_item(page, page->selected);
	if (sel && sel->user_data) {
		info = *(BtDeviceInfo*)sel->user_data;
		have_info = 1;
	}
	pthread_rwlock_unlock(&page->lock);
	if (!have_info)
		return;

	if (bt_options_used >= MAX_BT_OPTIONS)
		bt_options_used = 0;
	BtDeviceOptions* opts = &bt_options_pool[bt_options_used++];
	active_bt_options = opts;

	build_bt_device_options(opts, &info);
	settings_menu_push(&opts->page);
}

// ============================================
// Custom draw for device items
// ============================================

static void bt_device_draw(SDL_Surface* screen, SettingItem* item,
						   int x, int y, int w, int h, int selected) {
	BtDeviceInfo* info = (BtDeviceInfo*)item->user_data;
	if (!info)
		return;

	TTF_Font* f = font.small;
	SDL_Color text_color = UI_getListTextColor(0); // the list text on the plate too

	// Status label
	const char* status = info->connected ? "Connected"
						 : info->paired	 ? "Paired"
										 : "Available";

	// No pill: the Settings rows draw the selected row's plate behind this (settings_rows.c)
	(void)selected;

	// Right side first (status label + icons), so the name is fitted to what is left
	int right_x = x + w - NX_DP(SETTINGS_ROW_INSET_DP);

	// Status label (right-aligned, like cycle values)
	SDL_Color status_color = UI_getListTextColor(0);
	int val_text_y = y + (h - TTF_FontHeight(font.tiny)) / 2;
	SDL_Surface* val_surf = GFX_renderText(font.tiny, status, status_color);
	if (val_surf) {
		right_x -= val_surf->w;
		SDL_BlitSurface(val_surf, NULL, screen, &(SDL_Rect){right_x, val_text_y, 0, 0});
		SDL_FreeSurface(val_surf);
		right_x -= SCALE1(4);
	}

	// Connected checkmark
	if (info->connected) {
		SDL_Rect icon_rect;
		GFX_assetRect(ASSET_CHECKCIRCLE, &icon_rect);
		right_x -= icon_rect.w;
		GFX_blitAsset(ASSET_CHECKCIRCLE, NULL, screen,
					  &(SDL_Rect){right_x, y + (h - icon_rect.h) / 2, 0, 0});
		right_x -= SCALE1(4);
	}

	// Device type icon (audio or controller)
	int type_asset = (info->device_type == BLUETOOTH_AUDIO) ? ASSET_AUDIO : ASSET_CONTROLLER;
	if (info->device_type != BLUETOOTH_NONE) {
		SDL_Rect type_rect;
		GFX_assetRect(type_asset, &type_rect);
		right_x -= type_rect.w;
		GFX_blitAsset(type_asset, NULL, screen,
					  &(SDL_Rect){right_x, y + (h - type_rect.h) / 2, 0, 0});
		right_x -= SCALE1(4);
	}

	// Device name text
	int text_x = x + NX_DP(SETTINGS_ROW_INSET_DP);
	int text_y = y + (h - TTF_FontHeight(f)) / 2;
	char truncated[256];
	const char* display_name = info->name[0] ? info->name : info->addr;
	GFX_truncateText(f, display_name, truncated, sizeof(truncated), right_x - text_x, 0);

	SDL_Surface* text_surf = GFX_renderText(f, truncated, text_color);
	if (text_surf) {
		SDL_BlitSurface(text_surf, NULL, screen, &(SDL_Rect){text_x, text_y, 0, 0});
		SDL_FreeSurface(text_surf);
	}
}

// ============================================
// Scanner Thread
// ============================================

// Interruptible sleep: returns early if bt_visit becomes 0 or bt_needs_refresh is set
static void bt_sleep(int seconds) {
	settings_scanner_sleep(seconds, &bt_visit, &bt_needs_refresh);
}

static BtDeviceInfo device_info_pool[BT_MAX_ITEMS];
static int device_info_count = 0;

// Scans until the visit ends
static void bt_scan_visit(SettingsPage* page, int visit) {
	int discovery_started = 0;

	while (bt_visit == visit) {
		bt_needs_refresh = 0;
		if (!BT_enabled()) {
			// BT disabled - clear dynamic items
			pthread_rwlock_wrlock(&page->lock);
			if (page->dynamic_start >= 0)
				page->item_count = page->dynamic_start;
			device_info_count = 0;
			page->needs_layout = 1;
			pthread_rwlock_unlock(&page->lock);
			discovery_started = 0;
			bt_sleep(2);
			continue;
		}

		// Start discovery if not already running
		if (!discovery_started) {
			BT_discovery(1);
			discovery_started = 1;
		}

		// Get discovered devices (the paired ones among them are skipped below)
		struct BT_device available[64];
		int avail_count = BT_availableDevices(available, 64);

		// Get paired devices. Listed after the discovered ones, so a device
		// paired in between is not shown as available.
		struct BT_devicePaired paired[32];
		int paired_count = BT_pairedDevices(paired, 32);
		if (paired_count < 0) {
			// Without it the paired devices would be offered for pairing: keep the rows as they are
			bt_sleep(2);
			continue;
		}

		// Save selected addr for restoration
		char selected_addr[18] = "";
		pthread_rwlock_rdlock(&page->lock);
		if (page->selected >= page->dynamic_start && page->dynamic_start >= 0) {
			SettingItem* sel = settings_page_visible_item(page, page->selected);
			if (sel && sel->user_data) {
				BtDeviceInfo* info = (BtDeviceInfo*)sel->user_data;
				strncpy(selected_addr, info->addr, sizeof(selected_addr) - 1);
			}
		}
		pthread_rwlock_unlock(&page->lock);

		// Rebuild dynamic items
		pthread_rwlock_wrlock(&page->lock);

		int dyn_start = page->dynamic_start;
		if (dyn_start < 0)
			dyn_start = BT_STATIC_COUNT;

		device_info_count = 0;
		int item_idx = dyn_start;

		// Paired devices first
		for (int i = 0; i < paired_count && item_idx < page->max_items && device_info_count < BT_MAX_ITEMS; i++) {
			BtDeviceInfo* dinfo = &device_info_pool[device_info_count++];
			strncpy(dinfo->name, paired[i].remote_name, sizeof(dinfo->name) - 1);
			strncpy(dinfo->addr, paired[i].remote_addr, sizeof(dinfo->addr) - 1);
			dinfo->paired = 1;
			dinfo->connected = paired[i].is_connected;

			dinfo->device_type = BLUETOOTH_NONE;

			page->items[item_idx] = (SettingItem){
				.name = dinfo->name[0] ? dinfo->name : dinfo->addr,
				.type = ITEM_BUTTON,
				.visible = 1,
				.on_press = bt_device_press,
				.custom_draw = bt_device_draw,
				.user_data = dinfo,
			};
			item_idx++;
		}

		// Available (unpaired) devices
		for (int i = 0; i < avail_count && item_idx < page->max_items && device_info_count < BT_MAX_ITEMS; i++) {
			// Skip paired devices (by address or by name, since some devices
			// like 8BitDo use different MACs for classic BT vs BLE)
			int already_paired = 0;
			for (int j = 0; j < paired_count; j++) {
				if (strcmp(paired[j].remote_addr, available[i].addr) == 0 ||
					(available[i].name[0] && strcmp(paired[j].remote_name, available[i].name) == 0)) {
					already_paired = 1;
					break;
				}
			}
			if (already_paired)
				continue;

			BtDeviceInfo* dinfo = &device_info_pool[device_info_count++];
			strncpy(dinfo->name, available[i].name, sizeof(dinfo->name) - 1);
			strncpy(dinfo->addr, available[i].addr, sizeof(dinfo->addr) - 1);
			dinfo->paired = 0;
			dinfo->connected = 0;
			dinfo->device_type = available[i].kind;

			page->items[item_idx] = (SettingItem){
				.name = dinfo->name[0] ? dinfo->name : dinfo->addr,
				.type = ITEM_BUTTON,
				.visible = 1,
				.on_press = bt_device_press,
				.custom_draw = bt_device_draw,
				.user_data = dinfo,
			};
			item_idx++;
		}

		page->item_count = item_idx;

		// Restore selection by addr
		if (selected_addr[0]) {
			for (int i = dyn_start; i < item_idx; i++) {
				BtDeviceInfo* dinfo = (BtDeviceInfo*)page->items[i].user_data;
				if (dinfo && strcmp(dinfo->addr, selected_addr) == 0) {
					page->selected = settings_page_actual_to_visible(page, i);
					break;
				}
			}
		}

		page->needs_layout = 1;
		pthread_rwlock_unlock(&page->lock);

		bt_sleep(2);
	}

	// The scan outlives the page otherwise, and the next visit starts another
	if (discovery_started)
		BT_discovery(0);
}

static void* bt_scanner(void* arg) {
	for (;;) {
		pthread_mutex_lock(&bt_scanner_mtx);
		int visit = bt_visit;
		if (!visit)
			bt_scanner_alive = 0;
		pthread_mutex_unlock(&bt_scanner_mtx);
		if (!visit)
			return NULL;
		bt_scan_visit((SettingsPage*)arg, visit);
	}
}

static void bt_open_visit(SettingsPage* page) {
	pthread_mutex_lock(&bt_scanner_mtx);
	bt_visit = ++bt_visit_count;
	if (!bt_scanner_alive) {
		pthread_t t;
		if (pthread_create(&t, NULL, bt_scanner, page) == 0) {
			pthread_detach(t);
			bt_scanner_alive = 1;
		}
	}
	pthread_mutex_unlock(&bt_scanner_mtx);
}

static void bt_close_visit(void) {
	pthread_mutex_lock(&bt_scanner_mtx);
	bt_visit = 0;
	pthread_mutex_unlock(&bt_scanner_mtx);
}

// ============================================
// Page Lifecycle
// ============================================

static void bt_on_show(SettingsPage* page) {
	BT_init();

	// Sync static items
	settings_item_sync(&page->items[BT_IDX_TOGGLE]);
	settings_item_sync(&page->items[BT_IDX_DIAG]);

	bt_page_ref = page;
	bt_needs_refresh = 1; // ends the last visit's sleep if it is still in one
	bt_open_visit(page);
}

static void bt_on_hide(SettingsPage* page) {
	(void)page;
	bt_close_visit();
	bt_page_ref = NULL;
}

static void bt_on_tick(SettingsPage* page) {
	// Process pending layout changes from scanner thread
	if (page->needs_layout) {
		page->needs_layout = 0;
		int vis = settings_page_visible_count(page);
		if (page->selected >= vis && vis > 0)
			page->selected = vis - 1;
	}

	// Show scanning hint when BT is on but no devices listed yet
	if (BT_enabled() && page->dynamic_start >= 0 && page->item_count <= page->dynamic_start) {
		page->status_msg = "Scanning for devices...";
	} else {
		page->status_msg = NULL;
	}
}

// ============================================
// Page Creation
// ============================================

SettingsPage* bt_page_create(void) {
	SettingsPage* page = calloc(1, sizeof(SettingsPage));
	if (!page)
		return NULL;
	page->title = "Settings | Bluetooth";
	page->is_list = 0;
	page->dynamic_start = BT_STATIC_COUNT;
	page->max_items = BT_MAX_ITEMS;
	page->items = calloc(BT_MAX_ITEMS, sizeof(SettingItem));
	if (!page->items) {
		free(page);
		return NULL;
	}

	settings_page_init_lock(page);

	// BT toggle
	page->items[BT_IDX_TOGGLE] = (SettingItem){
		.name = "Bluetooth",
		.desc = "",
		.type = ITEM_CYCLE,
		.visible = 1,
		.labels = on_off_labels,
		.label_count = 2,
		.get_value = bt_get_toggle,
		.set_value = bt_set_toggle,
	};

	// BT diagnostics
	page->items[BT_IDX_DIAG] = (SettingItem){
		.name = "Bluetooth diagnostics",
		.desc = "Log Bluetooth activity for troubleshooting.",
		.type = ITEM_CYCLE,
		.visible = 1,
		.labels = on_off_labels,
		.label_count = 2,
		.get_value = bt_get_diag,
		.set_value = bt_set_diag,
	};

	page->item_count = BT_STATIC_COUNT;

	page->on_show = bt_on_show;
	page->on_hide = bt_on_hide;
	page->on_tick = bt_on_tick;

	return page;
}

void bt_page_destroy(SettingsPage* page) {
	if (!page)
		return;
	bt_close_visit();
	// Don't join or wait — process exit cleans up all threads and memory
}
