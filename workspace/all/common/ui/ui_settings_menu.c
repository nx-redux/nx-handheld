#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

#include "ui_settings_menu.h"
#include "defines.h"
#include "api.h"
#include "config.h"
#include "utils.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ui_list.h"
#include "ui_list_layout.h"
#include "ui_keyboard.h"
#include "ui_loadingoverlay.h"
#include "ui_settings_rows.h"

// ============================================
// Page Stack
// ============================================

#define MAX_PAGE_DEPTH 8
static SettingsPage* page_stack[MAX_PAGE_DEPTH];
static int stack_depth = 0;

// The row being edited (A on segments or a stepped value: LEFT/RIGHT step it until A or B). Keyed by its page, its
// visible index and the item itself (pointer, name, labels): a scanner page rewrites items[] under its lock, and the
// selection may move under it, so editing ends whenever any of them differs (edit_active), and on page push/pop.
static struct {
	SettingsPage* page;
	int vis;
	const SettingItem* item;
	const char* name;
	const char** labels;
} edit = {NULL, -1, NULL, NULL, NULL};

static bool edit_in_batch = false;

static void edit_end(void) {
	edit.page = NULL;
	edit.vis = -1;
	edit.item = NULL;
	if (edit_in_batch) {
		edit_in_batch = false;
		CFG_endBatch();
	}
}

static void edit_begin(SettingsPage* page, int vis, const SettingItem* item) {
	edit.page = page;
	edit.vis = vis;
	edit.item = item;
	edit.name = item->name;
	edit.labels = item->labels;
	if (!edit_in_batch) {
		edit_in_batch = true;
		CFG_beginBatch();
	}
}

bool settings_menu_is_editing(void) {
	return edit.vis >= 0;
}

// Whether sel (the page's selected row) is the row being edited; ends editing when it no longer is
static bool edit_active(SettingsPage* page, const SettingItem* sel) {
	if (edit.vis < 0)
		return false;
	if (page != edit.page || page->selected != edit.vis || !sel || sel != edit.item || sel->name != edit.name ||
		sel->labels != edit.labels || (sel->type != ITEM_CYCLE && sel->type != ITEM_COLOR)) {
		edit_end();
		return false;
	}
	return true;
}

void settings_menu_init(void) {
	edit_end();
	stack_depth = 0;
	memset(page_stack, 0, sizeof(page_stack));
}

void settings_menu_push(SettingsPage* page) {
	if (stack_depth >= MAX_PAGE_DEPTH)
		return;
	edit_end();
	// Page transition: a host's own list (RA tools' main screen) may have left a marquee on GPU LAYER_SCROLLTEXT,
	// which persists over the incoming page unless cleared (the Settings rows draw none).
	GFX_clearLayers(LAYER_SCROLLTEXT);
	if (page->on_show)
		page->on_show(page);
	// opens on a selectable row, never on a group label (a scanner page's rows under its lock: on_show may have
	// started the scanner)
	int has_lock = (page->dynamic_start >= 0);
	if (has_lock)
		pthread_rwlock_rdlock(&page->lock);
	settings_page_settle(page);
	if (has_lock)
		pthread_rwlock_unlock(&page->lock);
	page_stack[stack_depth++] = page;
}

void settings_menu_pop(void) {
	if (stack_depth <= 0)
		return;
	edit_end();
	// Same layer hygiene as settings_menu_push, for the pop direction.
	GFX_clearLayers(LAYER_SCROLLTEXT);
	SettingsPage* page = page_stack[stack_depth - 1];
	if (page->on_hide)
		page->on_hide(page);
	stack_depth--;
}

SettingsPage* settings_menu_current(void) {
	if (stack_depth <= 0)
		return NULL;
	return page_stack[stack_depth - 1];
}

// ============================================
// Item Sync & Reset
// ============================================

void settings_page_reset_all(SettingsPage* page) {
	for (int i = 0; i < page->item_count; i++) {
		SettingItem* item = &page->items[i];
		if (item->on_reset) {
			item->on_reset();
			settings_item_sync(item);
		}
	}
}

void settings_page_init_lock(SettingsPage* page) {
	pthread_rwlock_init(&page->lock, NULL);
}

// No settings_page_destroy: the wifi/bt pages that init this rwlock live
// for the whole (short-lived) settings process; teardown (wifi_page_destroy /
// bt_page_destroy) only signals the scanner threads to stop and deliberately
// lets process exit reclaim the page, its items, and this lock. Destroying the
// rwlock here would also be unsafe: those scanner threads are not joined, so one
// could still rdlock it after destruction.

// ============================================
// Async op helpers (shared by WiFi/BT toggle + action wait loops)
// ============================================

void settings_run_async(SDL_Surface* screen, const char* title,
						void* (*fn)(void*), void* arg,
						volatile int* done, volatile int* busy) {
	if (*busy) // an async op is still running in the background
		return;

	*busy = 1;
	*done = 0;

	pthread_t t;
	if (pthread_create(&t, NULL, fn, arg) != 0) {
		*busy = 0;
		return;
	}
	pthread_detach(t);

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!*done && !app_quit) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B))
			break;

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			settings_menu_render(screen);
			UI_renderLoadingOverlay(screen, title, "Press B to cancel");
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	PAD_poll();
	PAD_reset();
}

void settings_scanner_sleep(int seconds, volatile int* running, volatile int* wake) {
	for (int i = 0; i < seconds * 10 && *running && (!wake || !*wake); i++)
		usleep(100000); // 100ms intervals
}

static void* page_scanner_thread(void* arg) {
	PageScanner* s = arg;
	for (;;) {
		pthread_mutex_lock(&s->lock);
		int visit = s->visit;
		if (!visit)
			s->alive = 0;
		pthread_mutex_unlock(&s->lock);
		if (!visit)
			return NULL;
		s->scan(s->page, visit);
	}
}

void page_scanner_open(PageScanner* s, SettingsPage* page) {
	pthread_mutex_lock(&s->lock);
	s->visit = ++s->visit_count;
	if (!s->alive) {
		pthread_t t;
		s->page = page;
		if (pthread_create(&t, NULL, page_scanner_thread, s) == 0) {
			pthread_detach(t);
			s->alive = 1;
		}
	}
	pthread_mutex_unlock(&s->lock);
}

void page_scanner_close(PageScanner* s) {
	pthread_mutex_lock(&s->lock);
	s->visit = 0;
	pthread_mutex_unlock(&s->lock);
}

// ============================================
// Input Handling
// ============================================

// The screen the menu last drew on: the picker and the help card open on it (settings_menu_render keeps it).
static SDL_Surface* menu_screen = NULL;

// What the last frame's rows reported: the selected row's plate on the screen and whether its description is cut
// (the "?" and X INFO; the help card opens over the plate)
static SDL_Rect last_sel_rect;
static bool last_info_cut = false;
static const char* root_back_label = "EXIT"; // B on the first page: the Settings app exits; a tool's page goes back

void settings_menu_set_root_back(const char* label) {
	root_back_label = label && label[0] ? label : "EXIT";
}

static void render_page(SDL_Surface* screen, SettingsPage* page, bool hints);

// A modal's page under it: the page without its hint bar (SRDrawUnder)
static void draw_under(SDL_Surface* screen, void* ctx) {
	render_page(screen, (SettingsPage*)ctx, false);
}

// The help card's text: the row's name and its whole description, copied while the page's lock is held (on the
// Wi-Fi/BT pages they point into the scanner's pools, rewritten in place under the write lock)
typedef struct {
	char name[256];
	char text[1024];
} HelpText;

// Call with the page's lock held (scanner pages). False when the row has no description.
static bool help_copy(const SettingItem* item, HelpText* h) {
	if (!item || !item->desc || !item->desc[0])
		return false;
	snprintf(h->name, sizeof(h->name), "%s", item->name ? item->name : "");
	snprintf(h->text, sizeof(h->text), "%s", item->desc);
	return true;
}

// X on a row whose description is cut: the help card over its plate, with its name and the whole description
// (flowed: a break inside a sentence joins). Runs unlocked, on the copies.
static void show_help(SettingsPage* page, HelpText* h) {
	if (!menu_screen)
		return;
	SR_helpFlow(h->text);
	SettingsRows_help(menu_screen, draw_under, page, &last_sel_rect, h->name, h->text);
}

// A on a picker row: the picker over the page (drawn without its hint bar, draw_under), then the chosen value set
// through settings_item_set_index when the row is still the selected one (a scanner page may have rewritten its rows
// while the picker was up). Runs unlocked; snap is the row as it was.
static void pick_value(SettingsPage* page, SettingItem* sel, const SettingItem* snap) {
	SDL_Surface* screen = menu_screen;
	if (!screen || !snap->labels || snap->label_count <= 0)
		return;
	int idx = SettingsRows_pick(screen, draw_under, page, snap->name, (const char* const*)snap->labels,
								snap->label_count, snap->current_idx);
	if (idx < 0 || idx == snap->current_idx)
		return;
	int has_lock = (page->dynamic_start >= 0);
	if (has_lock)
		pthread_rwlock_rdlock(&page->lock);
	SettingItem* now = settings_page_settle(page) >= 0 ? settings_page_visible_item(page, page->selected) : NULL;
	if (now && now == sel && now->name == snap->name && now->labels == snap->labels)
		settings_item_set_index(now, idx);
	if (has_lock)
		pthread_rwlock_unlock(&page->lock);
}

void settings_menu_handle_input(bool* quit, bool* dirty) {
	SettingsPage* page = settings_menu_current();
	if (!page) {
		*quit = true;
		return;
	}

	int has_lock = (page->dynamic_start >= 0);
	if (has_lock)
		pthread_rwlock_rdlock(&page->lock);

	int vis_count = settings_page_visible_count(page);

	// Redraw when dynamic page has pending updates (scanner or async toggle)
	if (page->needs_layout)
		*dirty = true;

	// Tick callback (for dynamic pages)
	if (page->on_tick)
		page->on_tick(page);

	if (vis_count == 0) {
		edit_end();
		if (has_lock)
			pthread_rwlock_unlock(&page->lock);

		// Allow back/exit even with no items
		if (PAD_justPressed(BTN_B)) {
			settings_menu_pop();
			*dirty = true;
			if (stack_depth <= 0)
				*quit = true;
		}
		return;
	}

	// Clamp selection, off any group label (rows may have come and gone under it); a page of labels alone has no
	// selected row
	SettingItem* sel = NULL;
	if (settings_page_settle(page) >= 0)
		sel = settings_page_visible_item(page, page->selected);
	int sel_vis = page->selected;
	int changed = 0;

	// Editing a row: LEFT/RIGHT step it (L1/R1 by 10) and apply at once; A or B ends; UP/DOWN do nothing
	if (edit_active(page, sel)) {
		int r1 = PAD_justRepeated(BTN_R1);
		int l1 = PAD_justRepeated(BTN_L1);
		// stops at the first and last value (segments and stepped values don't wrap)
		if (PAD_justRepeated(BTN_RIGHT) || r1)
			changed |= settings_item_step_clamped(sel, r1 ? 10 : 1);
		if (PAD_justRepeated(BTN_LEFT) || l1)
			changed |= settings_item_step_clamped(sel, l1 ? -10 : -1);
		if (PAD_justPressed(BTN_A) || PAD_justPressed(BTN_B)) {
			edit_end();
			changed = 1;
		}
		// X still opens the help card while editing; the edit goes on after it closes
		HelpText help;
		bool want_help = PAD_justPressed(BTN_X) && last_info_cut && !sel->on_clear && edit.vis >= 0 &&
						 help_copy(sel, &help);
		if (has_lock)
			pthread_rwlock_unlock(&page->lock);
		if (want_help) {
			show_help(page, &help);
			changed = 1;
		}
		if (changed)
			*dirty = true;
		return;
	}

	// Navigation (skips group labels, wraps); UP and DOWN together cancel out
	bool up = PAD_justRepeated(BTN_UP) != 0, down = PAD_justRepeated(BTN_DOWN) != 0;
	if (up != down) {
		int next = settings_page_step(page, page->selected, up ? -1 : +1);
		if (next >= 0)
			page->selected = next;
		changed = 1;
	}

	// A value row changes only through A (LEFT/RIGHT do nothing until editing): a switch flips,
	// segments / a stepped value start editing, a picker row opens the picker.
	bool a_used = false, want_pick = false;
	if (sel && (sel->type == ITEM_CYCLE || sel->type == ITEM_COLOR)) {
		SRPadA pa = SR_padA(sel, SettingsRows_control(menu_screen, sel));
		if (PAD_justPressed(BTN_A) && pa != SR_A_OWN) {
			a_used = true;
			if (pa == SR_A_FLIP) {
				settings_item_step(sel, 1);
			} else if (pa == SR_A_EDIT) {
				edit_begin(page, sel_vis, sel);
			} else if (pa == SR_A_PICK) {
				want_pick = true;
			}
			changed = 1;
		}
		// a capture row: X clears it
		if (sel->on_clear && PAD_justPressed(BTN_X)) {
			sel->on_clear();
			settings_item_sync(sel);
			changed = 1;
		}
	}

	// X on a row whose description is cut (the "?"; never a capture row, whose X clears it): the help card
	HelpText help;
	bool want_help =
		sel && up == down && PAD_justPressed(BTN_X) && last_info_cut && !sel->on_clear && help_copy(sel, &help);

	// Snapshot the selected item before releasing the lock: on scanner
	// pages the scanner thread may rewrite page->items[] the moment the
	// wrlock becomes available, and the A-press below runs unlocked.
	SettingItem sel_snap = {0};
	if (sel)
		sel_snap = *sel;

	if (has_lock)
		pthread_rwlock_unlock(&page->lock);

	if (want_pick)
		pick_value(page, sel, &sel_snap);
	if (want_help) {
		show_help(page, &help);
		changed = 1;
	}

	// Confirm (A button): the item's own A
	if (sel && !a_used && PAD_justPressed(BTN_A)) {
		switch (sel_snap.type) {
		case ITEM_CYCLE:
			// a capture row (static rows only: scanner pages never set on_press on a CYCLE item)
			if (sel_snap.on_press) {
				sel_snap.on_press();
				settings_item_sync(sel);
				changed = 1;
			}
			break;
		case ITEM_BUTTON:
			if (sel_snap.on_press)
				sel_snap.on_press();
			changed = 1;
			break;
		case ITEM_SUBMENU: {
			// Support lazy page creation: if submenu is NULL but on_press
			// and user_data are set, call on_press to create the page,
			// then read the result from user_data (a SettingsPage** pointer)
			SettingsPage* submenu = sel_snap.submenu;
			if (!submenu && sel_snap.on_press && sel_snap.user_data) {
				sel_snap.on_press();
				submenu = *(SettingsPage**)sel_snap.user_data;
				sel->submenu = submenu; // static item; scanners never build submenus
			}
			if (submenu) {
				settings_menu_push(submenu);
				changed = 1;
			}
			break;
		}
		case ITEM_TEXT_INPUT: {
			char* result = UIKeyboard_open(sel_snap.name);
			PAD_poll();
			PAD_reset();
			if (result) {
				if (sel_snap.on_text_set)
					sel_snap.on_text_set(result);
				free(result);
			}
			changed = 1;
			break;
		}
		default:
			break;
		}
	}

	// Back (B button)
	if (PAD_justPressed(BTN_B)) {
		settings_menu_pop();
		changed = 1;
		if (stack_depth <= 0)
			*quit = true;
	}

	if (changed)
		*dirty = true;
}

// ============================================
// Rendering
// ============================================

static void render_hints_for_page(SDL_Surface* screen, SettingsPage* page, bool editing) {
	SettingItem* sel = settings_page_visible_item(page, page->selected);
	if (sel && sel->type == ITEM_SECTION)
		sel = NULL; // a page of labels alone: only back
	const char* back = stack_depth <= 1 ? root_back_label : "BACK";
	const char* hints[12];
	SR_hints(sel, sel ? SettingsRows_control(screen, sel) : SR_NONE, editing, last_info_cut, page->is_list != 0, back,
			 hints, (int)(sizeof(hints) / sizeof(hints[0])));
	UI_renderButtonHintBar(screen, (char**)hints);
}

// The page: its title, its rows (the Settings rows, from under the title to the hint bar's top) and, with hints, the
// hint bar.
static void render_page(SDL_Surface* screen, SettingsPage* page, bool hints) {
	GFX_clear(screen);
	UI_renderMenuBar(screen, page->title);

	int top = SettingsRows_listTop(screen, page->title && page->title[0]);
	int bottom = UI_buttonHintBarTop(screen->h);

	int has_lock = (page->dynamic_start >= 0);
	if (has_lock)
		pthread_rwlock_rdlock(&page->lock);

	// a setter this frame may have hidden or shown rows: keep the selection off a group label
	SettingItem* sel = settings_page_settle(page) >= 0 ? settings_page_visible_item(page, page->selected) : NULL;
	bool editing = edit_active(page, sel);
	SettingsRows_render(screen, page, top, bottom, editing ? page->selected : -1, &last_sel_rect, &last_info_cut);
	if (hints)
		render_hints_for_page(screen, page, editing);

	if (has_lock)
		pthread_rwlock_unlock(&page->lock);
}

void settings_menu_render(SDL_Surface* screen) {
	SettingsPage* page = settings_menu_current();
	if (!page) {
		GFX_clear(screen);
		return;
	}
	menu_screen = screen;
	render_page(screen, page, true);
}

void UI_settingsMenuRunModal(SDL_Surface* screen, SettingsPage* page, const volatile bool* quit_flag) {
	int base = stack_depth;
	settings_menu_push(page);
	if (stack_depth == base) // the stack is full
		return;

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (stack_depth > base && !(quit_flag && *quit_flag)) {
		GFX_startFrame();
		PAD_poll();

		bool emptied = false; // B on the first page of the stack; the depth says the same
		settings_menu_handle_input(&emptied, &dirty);

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;

		if (dirty && stack_depth > base) {
			settings_menu_render(screen);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	while (stack_depth > base) // a quit with pages still open
		settings_menu_pop();
}
