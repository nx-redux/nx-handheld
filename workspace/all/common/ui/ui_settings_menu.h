#ifndef UI_SETTINGS_MENU_H
#define UI_SETTINGS_MENU_H

#include <pthread.h>
#include <stdbool.h>
#include "sdl.h"
#include "api.h"
#include "ui_settings_page.h"

// ============================================
// Menu System API
// ============================================

void settings_menu_init(void);
void settings_menu_push(SettingsPage* page);
void settings_menu_pop(void);
SettingsPage* settings_menu_current(void);
bool settings_menu_is_editing(void);

void settings_menu_handle_input(bool* quit, bool* dirty);
// B's hint on the first page: "EXIT" (the Settings app) unless a tool hosting a page sets "BACK" (B returns to it)
void settings_menu_set_root_back(const char* label);


// Clears the screen and draws the current page
void settings_menu_render(SDL_Surface* screen);

// A tool's settings page as a blocking modal: pushes page and runs the menu's own loop (input, power and sleep, the
// status bar's changes, redraw when dirty) until B pops it, or *quit_flag (NULL: none) is set, which pops whatever is
// still open above the caller's pages. The caller has called settings_menu_init (and settings_menu_set_root_back) once.
void UI_settingsMenuRunModal(SDL_Surface* screen, SettingsPage* page, const volatile bool* quit_flag);

void settings_page_reset_all(SettingsPage* page);

// Initialize a page's rwlock (call for pages with dynamic items)
void settings_page_init_lock(SettingsPage* page);

// ============================================
// Async op helpers (shared by WiFi/BT toggle + action wait loops)
// ============================================

// Spawn fn on a worker thread and block on the standard cancellable loading
// overlay (title + "Press B to cancel") until *done is set or B is pressed
// (the worker keeps running after cancel; it owns clearing *busy).
// No-ops when *busy is already set.
// `screen` is the destination surface for the overlay: callers invoked from a
// pushed submenu (e.g. bt_run_action) must pass their owning page's screen,
// not settings_menu_current()->screen, since a submenu's own screen is unset.
void settings_run_async(SDL_Surface* screen, const char* title,
						void* (*fn)(void*), void* arg,
						volatile int* done, volatile int* busy);

// Sleep in 100ms slices while *running and (!wake || !*wake).
void settings_scanner_sleep(int seconds, volatile int* running, volatile int* wake);

// A page's scan thread, one at most. A page re-opened while the thread is still busy with the last visit leaves it
// running: it ends that visit, then serves this one.
typedef struct {
	void (*scan)(SettingsPage* page, int visit); // scans until `visit` is no longer the open one
	pthread_mutex_t lock;
	int alive;			// under lock
	int visit_count;	// UI thread only
	volatile int visit; // the open page's visit, 0 while it is closed; written under lock
	SettingsPage* page; // set when the thread starts
} PageScanner;
#define PAGE_SCANNER_INIT(_scan) {.scan = (_scan), .lock = PTHREAD_MUTEX_INITIALIZER}

void page_scanner_open(PageScanner* s, SettingsPage* page);
void page_scanner_close(PageScanner* s);

#endif // UI_SETTINGS_MENU_H
