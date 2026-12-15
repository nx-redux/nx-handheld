#ifndef SETTINGS_PAGE_H
#define SETTINGS_PAGE_H

// The settings pages' model (items, pages) and the visible-row cursor helpers. No SDL here, so the host tests
// build settings_page.c alone; settings_menu.h adds the menu stack, input and rendering.

#include <pthread.h>

struct SDL_Surface;

// ============================================
// Item Types
// ============================================

typedef enum {
	ITEM_CYCLE,		 // a value from labels: a switch, segments, a stepped value or a picker (SR_controlFor)
	ITEM_COLOR,		 // like CYCLE but also draws a color swatch
	ITEM_BUTTON,	 // A to press (e.g., "Reset to defaults")
	ITEM_SUBMENU,	 // A opens sub-page
	ITEM_STATIC,	 // display-only (e.g., About version info)
	ITEM_TEXT_INPUT, // A opens UIKeyboard_open()
	ITEM_SECTION,	 // a group label over the rows that follow: dim small caps, never selected (the cursor skips it)
	ITEM_PARAGRAPH,	 // a paragraph of text (name), wrapped the full width: the cursor stops on it to scroll it in, A does nothing
} ItemType;

// ============================================
// Setting Item
// ============================================

typedef struct SettingItem {
	const char* name;
	const char* desc;		// the description: under the row when it fits in two lines, else only in the X help card
	const char* desc_short; // optional: shown under the row instead when desc doesn't fit there (or is the card's alone)
	ItemType type;
	int visible; // 1=shown, 0=hidden (for device-conditional items)
	int indent;	 // 1 = a sub-row of the row above: its row (plate and label) starts 16 dp further right

	// ITEM_CYCLE
	const char** labels; // array of display strings
	int label_count;
	int current_idx;			// current selection index
	int (*get_value)(void);		// returns current value
	void (*set_value)(int val); // sets value
	int* values;				// maps idx -> actual value (NULL means idx=value)
	int a_cycles;				// 1 = not a capture row though on_press is set (A acts by the control: SR_padA)
	int segments;				// 1 = side by side up to 5 choices when they fit the row (SR_segmentsAllowed)
	int desc_in_help;			// 1 = the description only in the X help card (a "?" by the name), none under the row
	void (*on_clear)(void);		// X clears the value (e.g. unbind); NULL = X does nothing

	// ITEM_BUTTON; on an ITEM_CYCLE, A calls it when set (e.g. capture a button)
	void (*on_press)(void);

	// ITEM_SUBMENU
	struct SettingsPage* submenu;

	// ITEM_STATIC; on an ITEM_SUBMENU, get_display is the page's summary, drawn as the row's value
	char display_text[128];
	const char* (*get_display)(void); // dynamic display text getter

	// ITEM_TEXT_INPUT
	char text_value[128];
	void (*on_text_set)(const char* text);
	const char* (*get_text)(void); // returns current text value for display

	// Reset (shared by CYCLE items in a group)
	void (*on_reset)(void);

	// Custom draw (for WiFi/BT items with icons)
	void (*custom_draw)(struct SDL_Surface* screen, struct SettingItem* item,
						int x, int y, int w, int h, int selected);
	void* user_data; // for custom items (network/device info)
} SettingItem;

// ============================================
// Settings Page
// ============================================

typedef struct SettingsPage {
	const char* title;
	SettingItem* items; // array of items
	int item_count;
	int selected;
	int scroll;
	int is_list;	  // 1 = a category list (its rows open pages: A OPEN), 0 = a value page
	const char* desc; // the page's description, over its rows (scrolls with them); NULL for none

	// Lifecycle callbacks (for WiFi/BT pages)
	void (*on_show)(struct SettingsPage* page);
	void (*on_hide)(struct SettingsPage* page);
	void (*on_tick)(struct SettingsPage* page); // called each frame for dynamic updates

	// Dynamic items (WiFi/BT)
	int dynamic_start;			// index where dynamic items begin (-1 if none)
	int max_items;				// allocated capacity of items array
	pthread_rwlock_t lock;		// reader/writer lock for thread safety
	int needs_layout;			// flag: scanner thread updated items
	int input_blocked;			// flag: block value cycling (e.g. async toggle in progress)
	const char* status_msg;		// transient message rendered below items (e.g. "Scanning...")
	struct SDL_Surface* screen; // screen surface for overlay rendering (set by main app)
} SettingsPage;

// ============================================
// Visible rows and the cursor
// ============================================

// Get the visible item count for a page (group labels count: they are drawn rows)
int settings_page_visible_count(SettingsPage* page);

// Get visible item by visible index (skipping hidden items)
SettingItem* settings_page_visible_item(SettingsPage* page, int visible_idx);

// Map actual index to visible index
int settings_page_actual_to_visible(SettingsPage* page, int actual_idx);

// The next selectable visible index from visible_idx in dir (+1 down, -1 up), skipping group labels
// (ITEM_SECTION) and wrapping; visible_idx -1 with dir +1 gives the first selectable row. -1 when the page has
// no selectable row.
int settings_page_step(SettingsPage* page, int visible_idx, int dir);

// Put page->selected on a selectable row: clamped into the visible rows, then off a group label onto the first
// selectable row under it (the nearest above when none follows). Returns the selection, or -1 when the page has
// no selectable row (selected is then left clamped; an empty page's is left as it is).
int settings_page_settle(SettingsPage* page);

// ============================================
// A value row's value (CYCLE / COLOR)
// ============================================

// Sync a CYCLE/COLOR item's current_idx from its get_value callback (the label whose value it is; without values,
// the value is the index). Nothing for another item type or without get_value.
void settings_item_sync(SettingItem* item);

// Set a CYCLE/COLOR item to labels[idx]: current_idx, then set_value with values[idx] (idx itself without values),
// then a re-sync from get_value (the setter may refuse, e.g. a cancelled PIN setup). The one path every change takes
// (a switch's flip, an edit's step, the picker's choice). Nothing for another item type, no labels, or idx out of
// range.
void settings_item_set_index(SettingItem* item, int idx);

// Step a CYCLE/COLOR item by delta labels, wrapping both ways (a switch's flip, +1):
// settings_item_set_index((current_idx + delta) mod label_count).
void settings_item_step(SettingItem* item, int delta);

// The index delta labels from cur among count, stopping at the first and the last (no wrap): an edited stepped value or
// segments (LEFT/RIGHT +-1, L1/R1 +-10) stop at their ends, as the phone's do. cur out of range is clamped first;
// count < 1 gives 0.
int settings_index_step_clamped(int cur, int delta, int count);

// Step a CYCLE/COLOR item by delta labels, stopping at the ends (settings_index_step_clamped), through
// settings_item_set_index. Returns 1 when the index moved (the setter ran), 0 at an end or for another item.
int settings_item_step_clamped(SettingItem* item, int delta);

// ============================================
// Helper macros for item initialization
// ============================================

#define ITEM_CYCLE_INIT(_name, _desc, _labels, _lcount, _values, _get, _set, _reset) \
	{.name = (_name), .desc = (_desc), .type = ITEM_CYCLE, .visible = 1, .labels = (_labels), .label_count = (_lcount), .current_idx = 0, .get_value = (_get), .set_value = (_set), .values = (_values), .on_press = NULL, .submenu = NULL, .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = (_reset), .custom_draw = NULL, .user_data = NULL}

#define ITEM_COLOR_INIT(_name, _desc, _labels, _lcount, _values, _get, _set, _reset) \
	{.name = (_name), .desc = (_desc), .type = ITEM_COLOR, .visible = 1, .labels = (_labels), .label_count = (_lcount), .current_idx = 0, .get_value = (_get), .set_value = (_set), .values = (_values), .on_press = NULL, .submenu = NULL, .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = (_reset), .custom_draw = NULL, .user_data = NULL}

#define ITEM_BUTTON_INIT(_name, _desc, _on_press) \
	{.name = (_name), .desc = (_desc), .type = ITEM_BUTTON, .visible = 1, .labels = NULL, .label_count = 0, .current_idx = 0, .get_value = NULL, .set_value = NULL, .values = NULL, .on_press = (_on_press), .submenu = NULL, .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = NULL, .custom_draw = NULL, .user_data = NULL}

#define ITEM_SUBMENU_INIT(_name, _desc, _submenu) \
	{.name = (_name), .desc = (_desc), .type = ITEM_SUBMENU, .visible = 1, .labels = NULL, .label_count = 0, .current_idx = 0, .get_value = NULL, .set_value = NULL, .values = NULL, .on_press = NULL, .submenu = (_submenu), .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = NULL, .custom_draw = NULL, .user_data = NULL}

#define ITEM_STATIC_INIT(_name, _desc, _get_display) \
	{.name = (_name), .desc = (_desc), .type = ITEM_STATIC, .visible = 1, .labels = NULL, .label_count = 0, .current_idx = 0, .get_value = NULL, .set_value = NULL, .values = NULL, .on_press = NULL, .submenu = NULL, .display_text = {0}, .get_display = (_get_display), .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = NULL, .custom_draw = NULL, .user_data = NULL}

#define ITEM_PARAGRAPH_INIT(_text) \
	{.name = (_text), .desc = NULL, .type = ITEM_PARAGRAPH, .visible = 1, .labels = NULL, .label_count = 0, .current_idx = 0, .get_value = NULL, .set_value = NULL, .values = NULL, .on_press = NULL, .submenu = NULL, .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = NULL, .custom_draw = NULL, .user_data = NULL}

#define ITEM_SECTION_INIT(_name) \
	{.name = (_name), .desc = NULL, .type = ITEM_SECTION, .visible = 1, .labels = NULL, .label_count = 0, .current_idx = 0, .get_value = NULL, .set_value = NULL, .values = NULL, .on_press = NULL, .submenu = NULL, .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = NULL, .get_text = NULL, .on_reset = NULL, .custom_draw = NULL, .user_data = NULL}

#define ITEM_TEXT_INPUT_INIT(_name, _desc, _get_text, _on_text_set) \
	{.name = (_name), .desc = (_desc), .type = ITEM_TEXT_INPUT, .visible = 1, .labels = NULL, .label_count = 0, .current_idx = 0, .get_value = NULL, .set_value = NULL, .values = NULL, .on_press = NULL, .submenu = NULL, .display_text = {0}, .get_display = NULL, .text_value = {0}, .on_text_set = (_on_text_set), .get_text = (_get_text), .on_reset = NULL, .custom_draw = NULL, .user_data = NULL}

#endif // SETTINGS_PAGE_H
