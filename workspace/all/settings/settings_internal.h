#ifndef SETTINGS_INTERNAL_H
#define SETTINGS_INTERNAL_H

// What the Settings app's page files share: settings_layouts.c, settings_appearance_display.c,
// settings_shortcuts_fn.c, settings_system_about.c and settings.c.

#include <stdbool.h>

#include "sdl.h"
#include "ui_settings_menu.h"

// ============================================
// Device
// ============================================

typedef enum {
	PLAT_UNKNOWN = 0,
	PLAT_TG5040,
	PLAT_TG5050
} DevicePlatform;

typedef struct {
	DevicePlatform platform;
	// Dedicated physical F1/F2 keys, usable as menu-level shortcuts (the Smart
	// Pro/S map BTN_FN1/2 onto their stick clicks instead).
	bool has_fn_keys;
} DeviceInfo;

int has_color_temp(const DeviceInfo* dev);
int has_contrast_sat(const DeviceInfo* dev);
int has_exposure(const DeviceInfo* dev);

// ============================================
// Callback triples
// ============================================

void sync_layouts_rows(void);

/* Getter, setter and reset triples over a bool setting; _sync re-syncs the Layouts rows after a change */
#define BOOL_CALLBACKS(_name, _get, _set, _default, _sync) \
	static int get_##_name(void) {                         \
		return _get() ? 1 : 0;                             \
	}                                                      \
	static void set_##_name(int v) {                       \
		_set(v != 0);                                      \
		if (_sync)                                         \
			sync_layouts_rows();                           \
	}                                                      \
	static void reset_##_name(void) {                      \
		_set(_default);                                    \
		if (_sync)                                         \
			sync_layouts_rows();                           \
	}

/* The same for a setting stored as a number */
#define VALUE_CALLBACKS(_name, _get, _set, _default) \
	static int get_##_name(void) {                   \
		return (int)_get();                          \
	}                                                \
	static void set_##_name(int v) {                 \
		_set(v);                                     \
	}                                                \
	static void reset_##_name(void) {                \
		_set(_default);                              \
	}

// ============================================
// Shared by the pages
// ============================================

extern const char* on_off_labels[2];
extern int on_off_values[2];

extern SDL_Surface* g_screen;

bool run_confirm_dialog(const char* title, const char* subtitle);
bool confirm_reset_page(void);

void init_page(SettingsPage* page, const char* title, SettingItem* items, int count, int is_list);
void sync_page_items(SettingsPage* page);

// ============================================
// settings_layouts.c
// ============================================

extern SettingsPage layouts_page;

void build_layouts_pages(void);
void sync_layouts_pages(void);

// ============================================
// settings_appearance_display.c
// ============================================

extern SettingsPage appearance_page;
extern SettingsPage display_page;

void init_display_labels(void);
void build_appearance_page(void);
void build_display_page(const DeviceInfo* dev);

// ============================================
// settings_shortcuts_fn.c
// ============================================

extern SettingsPage fn_switch_page;
extern SettingsPage fn_keys_page;
extern SettingsPage shortcuts_page;

void init_fn_labels(void);
void build_fn_switch_page(const DeviceInfo* dev);
void build_fn_keys_page(void);
void build_shortcuts_page(void);
void shortcuts_flush(void);

// ============================================
// settings_system_about.c
// ============================================

extern SettingsPage system_page;
extern SettingsPage notify_page;
extern SettingsPage about_page;

void init_timezone_labels(void);
void free_dynamic_labels(void);
void init_about_info(void);
void build_system_page(const DeviceInfo* dev);
void build_notify_page(void);
void build_about_page(void);

#endif // SETTINGS_INTERNAL_H
