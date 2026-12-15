#ifndef SETTINGS_MENU_H
#define SETTINGS_MENU_H

#include <pthread.h>
#include <stdbool.h>
#include "sdl.h"
#include "api.h"
#include "settings_page.h"

// ============================================
// Device Platform (shared across settings modules)
// ============================================

typedef enum {
	PLAT_UNKNOWN = 0,
	PLAT_TG5040,
	PLAT_TG5050,
	PLAT_MY355
} DevicePlatform;

// ============================================
// Menu System API
// ============================================

// Page stack management
void settings_menu_init(void);
void settings_menu_push(SettingsPage* page);
void settings_menu_pop(void);
SettingsPage* settings_menu_current(void);

void settings_menu_handle_input(bool* quit, bool* dirty);
// B's hint on the first page: "EXIT" (the Settings app) unless a tool hosting a page sets "BACK" (B returns to it)
void settings_menu_set_root_back(const char* label);

// True while the page animates and the host loop must keep the screen dirty. Always false since the category list
// draws the Settings rows (no glide, no marquee); the hosts still call it.
bool settings_menu_glide_active(void);


// Render the current page
void settings_menu_render(SDL_Surface* screen, IndicatorType show_setting);

// (settings_item_sync, settings_item_set_index and settings_item_step: settings_page.h)

// Reset all items in a page to defaults
void settings_page_reset_all(SettingsPage* page);

// Initialize a page's rwlock (call for pages with dynamic items)
void settings_page_init_lock(SettingsPage* page);

// ============================================
// Async op helpers (shared by WiFi/BT toggle + action wait loops)
// ============================================

// Spawn fn on a worker thread and block on the standard cancellable loading
// overlay (title + "Press B to cancel") until *done is set or B is pressed
// (the worker keeps running after cancel; it owns clearing *busy).
// No-ops when *busy is already set. Replicates the former wifi/bt toggle loops.
// `screen` is the destination surface for the overlay: callers invoked from a
// pushed submenu (e.g. bt_run_action) must pass their owning page's screen,
// not settings_menu_current()->screen, since a submenu's own screen is unset.
void settings_run_async(SDL_Surface* screen, const char* title,
						void* (*fn)(void*), void* arg,
						volatile int* done, volatile int* busy);

// Sleep in 100ms slices while *running and (!wake || !*wake).
void settings_scanner_sleep(int seconds, volatile int* running, volatile int* wake);

#endif // SETTINGS_MENU_H
