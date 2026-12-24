// The in-game menu's options pages: the Options page itself, and Menu_options, which draws and drives every page.

#include "ma_internal.h"
#include "ma_menu_options.h"
#include "ma_menu_ach.h"
#include "ma_menu.h"
#include "ma_frontend_opts.h"
#include "minarch.h"
#include "config.h"
#include "ra_integration.h"
#include "utils.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ui_settings_rows.h" // the Settings rows

// Frontend hint: the release tag ("NX Redux (v1.8.0)") when version.txt has
// one, otherwise the compiled-in date+hash that identifies dev builds.
static char frontend_version_desc[64] = "NX Redux (" BUILD_DATE " " BUILD_HASH ")";
void initFrontendVersionDesc(void) {
	char version_path[MAX_PATH];
	snprintf(version_path, sizeof(version_path), "%sversion.txt", ROOT_SYSTEM_PATH);
	FILE* f = fopen(version_path, "r");
	if (!f)
		return;
	char line[64];
	char tag[64] = {0};
	int line_num = 0;
	while (fgets(line, sizeof(line), f) && line_num < 3) {
		line_num++;
		if (line_num == 3) {
			int len = (int)strlen(line);
			while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
				line[--len] = '\0';
			strncpy(tag, line, sizeof(tag) - 1);
		}
	}
	fclose(f);
	if (tag[0] && strcmp(tag, "untagged") != 0)
		snprintf(frontend_version_desc, sizeof(frontend_version_desc), "NX Redux (%s)", tag);
}

// options_menu index of Achievements (Save Changes follows it, or takes its
// place while RA is off)
#define OPTIONS_RA_INDEX 6
MenuList options_menu = {
	.type = MENU_LIST,
	.title = "Options",
	.items = (MenuItem[]){
		{"Frontend", frontend_version_desc, .on_confirm = OptionFrontend_openMenu},
		// Core options that apply without a core restart; the full set (incl.
		// restart-only options) lives in the pre-launch editor (options.elf)
		{"Core Options", (char*)core.version, .on_confirm = OptionEmulator_openMenu},
		{"Shaders", .on_confirm = OptionShaders_openMenu},
		{"Cheats", .on_confirm = OptionCheats_openMenu},
		{"Controls", .on_confirm = OptionControls_openMenu},
		{"Shortcuts", .on_confirm = OptionShortcuts_openMenu},
		{"Achievements", .on_confirm = OptionAchievements_openMenu},
		{"Save Changes", .on_confirm = OptionSaveChanges_openMenu},
		{NULL},
		{NULL},
	}};

// Track the index of Save Changes menu item (changes based on RA visibility)
static int save_changes_index = OPTIONS_RA_INDEX + 1;

// Update options menu visibility based on RA enable state
void Options_updateVisibility(void) {
	if (CFG_getRAEnable()) {
		// RA enabled: Achievements, then Save Changes
		options_menu.items[OPTIONS_RA_INDEX].name = "Achievements";
		options_menu.items[OPTIONS_RA_INDEX].on_confirm = OptionAchievements_openMenu;
		options_menu.items[OPTIONS_RA_INDEX + 1].name = "Save Changes";
		options_menu.items[OPTIONS_RA_INDEX + 1].on_confirm = OptionSaveChanges_openMenu;
		save_changes_index = OPTIONS_RA_INDEX + 1;
	} else {
		// RA disabled: hide Achievements, move Save Changes up
		options_menu.items[OPTIONS_RA_INDEX].name = "Save Changes";
		options_menu.items[OPTIONS_RA_INDEX].desc = NULL;
		options_menu.items[OPTIONS_RA_INDEX].on_confirm = OptionSaveChanges_openMenu;
		options_menu.items[OPTIONS_RA_INDEX + 1].name = NULL;
		options_menu.items[OPTIONS_RA_INDEX + 1].on_confirm = NULL;
		save_changes_index = OPTIONS_RA_INDEX;
	}
}

void OptionSaveChanges_updateDesc(void) {
	options_menu.items[save_changes_index].desc = getSaveDesc();
}

// Update the Achievements menu item to show count (only when RA enabled)
static char ach_desc_buffer[64] = {0};
void OptionAchievements_updateDesc(void) {
	if (!CFG_getRAEnable())
		return;

	if (RA_isGameLoaded()) {
		uint32_t unlocked, total;
		RA_getAchievementSummary(&unlocked, &total);
		if (total > 0) {
			snprintf(ach_desc_buffer, sizeof(ach_desc_buffer), "%u / %u unlocked", unlocked, total);
			options_menu.items[OPTIONS_RA_INDEX].desc = ach_desc_buffer;
			return;
		}
		options_menu.items[OPTIONS_RA_INDEX].desc = (char*)"No achievements yet";
		return;
	}
	options_menu.items[OPTIONS_RA_INDEX].desc = RA_isGameUnknown() ? (char*)"Game not recognized" : NULL;
}

// ---- Options pages: the Settings app's rows (common/ui/ui_settings_rows) ----
//
// Every options page (Options, Frontend, Core Options, Shaders, Cheats, Controls, Shortcuts, Save Changes) draws its
// MenuItems as Settings rows and takes their input: a value row changes through A (a switch flips, segments or a
// stepped value start editing with LEFT / RIGHT, a longer list opens the picker), X opens the help card when the
// description doesn't fit under the row. A binding page (MENU_INPUT) keeps A to set and X to clear.

// The page drawn and its rows, rebuilt from the MenuItems before every draw
typedef struct {
	MenuList* list;
	SettingsPage page;
	SettingItem* rows;
	int cap;
	char (*descs)[1024]; // a row's description, its line breaks inside a sentence joined (SR_helpFlow)
	char (*shorts)[256]; // its first sentence
	int editing;		 // the row being edited (-1 none)
	SDL_Rect sel_rect;	 // the selected row's plate, for the help card
	bool info_cut;		 // its description doesn't fit under it
} MenuRows;

static int menu_value_count(char** values) {
	int n = 0;
	while (values && values[n])
		n++;
	return n;
}

static bool menu_rows_grow(MenuRows* m, int count) {
	if (count + 1 <= m->cap)
		return true;
	int cap = count + 16;
	SettingItem* rows = realloc(m->rows, (size_t)cap * sizeof(*rows));
	if (!rows)
		return false;
	m->rows = rows;
	char (*descs)[1024] = realloc(m->descs, (size_t)cap * sizeof(*descs));
	if (!descs)
		return false;
	m->descs = descs;
	char (*shorts)[256] = realloc(m->shorts, (size_t)cap * sizeof(*shorts));
	if (!shorts)
		return false;
	m->shorts = shorts;
	m->cap = cap;
	return true;
}

// Marks a binding page's rows: X clears them (Menu_options does it), so a description that doesn't fit gets no card
static void menu_x_clears(void) {}

// Row i from MenuItem i: a value row (CYCLE over its values), a binding (its button as a value), a row that opens a
// page (›), an action, or a plain row. Its description: the whole one under the row when it fits there, else in the X
// card with its first sentence under the row; one that only repeats the name, none.
static void menu_row(MenuRows* m, int i, bool waiting) {
	MenuList* list = m->list;
	MenuItem* mi = &list->items[i];
	SettingItem* r = &m->rows[i];
	memset(r, 0, sizeof(*r));
	r->name = mi->name;
	r->visible = 1;
	const char* desc = mi->full && mi->full[0] ? mi->full : mi->desc;
	if (desc && desc[0] && !SR_descRedundant(mi->name, desc)) {
		// the texts carry hard line breaks for a full-width layout: a sentence reflows to the row's width
		snprintf(m->descs[i], sizeof(m->descs[i]), "%s", desc);
		SR_helpFlow(m->descs[i]);
		r->desc = m->descs[i];
		if (SR_descFirstSentence(r->desc, m->shorts[i], sizeof(m->shorts[i])))
			r->desc_short = m->shorts[i];
	}
	if (list->type == MENU_INPUT)
		r->on_clear = menu_x_clears;

	if (waiting) {
		r->type = ITEM_STATIC;
		snprintf(r->display_text, sizeof(r->display_text), "...");
	} else if (mi->values && mi->values != button_labels) {
		r->type = ITEM_CYCLE;
		r->labels = (const char**)mi->values;
		r->label_count = menu_value_count(mi->values);
		r->current_idx = mi->value >= 0 && mi->value < r->label_count ? mi->value : 0;
	} else if (mi->values == button_labels) {
		r->type = ITEM_STATIC;
		int n = menu_value_count(mi->values);
		snprintf(r->display_text, sizeof(r->display_text), "%s",
				 mi->value >= 0 && mi->value < n ? PAD_buttonLabel(mi->values[mi->value]) : "");
	} else if (mi->submenu || mi->on_confirm || (list->on_confirm && list->type != MENU_LIST))
		r->type = ITEM_SUBMENU; // opens a page (a category, a list's own page)
	else if (list->on_confirm)
		r->type = ITEM_BUTTON; // a list action (Save Changes)
	else
		r->type = ITEM_STATIC;
}

// Every row and the page: before a draw. Between draws the input only asks about the selected row (menu_row).
static void menu_rows_build(MenuRows* m, int count, int selected, bool await_input) {
	for (int i = 0; i < count; i++)
		menu_row(m, i, await_input && i == selected);
	SettingsPage* p = &m->page;
	p->title = m->list->title;
	p->items = m->rows;
	p->item_count = count;
	p->max_items = count;
	p->selected = selected;
	p->dynamic_start = -1;
	// a titled list's desc covers the whole page: its description over the rows
	p->desc = m->list->title && m->list->desc && m->list->desc[0] ? m->list->desc : NULL;
}

// The page without its hint bar (a modal's backdrop too): on solid black (no game behind an options page, as Settings
// draws), the title, the rows
static void menu_draw_page(SDL_Surface* dst, void* ctx) {
	MenuRows* m = ctx;
	MenuList* list = m->list;
	GFX_clear(dst);
	SDL_FillRect(dst, NULL, SDL_MapRGBA(dst->format, 0, 0, 0, 255)); // opaque: covers the game's layer under it
	// A page inside Options names it: "Options | Core Options"; the Options page itself is plain "Options". A list
	// without a title shows its desc there.
	if (list->title && strcmp(list->title, "Options") != 0)
		UI_renderMenuBarPage(dst, "Options", list->title);
	else
		UI_renderMenuBar(dst, list->title ? list->title : (list->desc ? list->desc : ""));
	bool titled = (list->title && list->title[0]) || (list->desc && list->desc[0]);
	int top = SettingsRows_listTop(dst, titled);
	SettingsRows_render(dst, &m->page, top, UI_buttonHintBarTop(dst->h), m->editing, &m->sel_rect, &m->info_cut);
}

// MenuItem i's value set to choice idx and its change handler run (the row's or the list's)
static void menu_set_value(MenuList* list, int i, int idx) {
	MenuItem* item = &list->items[i];
	if (item->value == idx)
		return;
	item->value = idx;
	if (item->on_change)
		item->on_change(list, i);
	else if (list->on_change)
		list->on_change(list, i);
}

// The X help card: the selected row's whole description
static void menu_help(MenuRows* m, const SettingItem* row) {
	SettingsRows_help(screen, menu_draw_page, m, &m->sel_rect, row->name, row->desc);
}

// The index of the row whose MenuItem has key (-1 none)
static int menu_find_key(MenuItem* items, int count, const char* key) {
	for (int i = 0; key && i < count; i++)
		if (items[i].key && strcmp(items[i].key, key) == 0)
			return i;
	return -1;
}

int Menu_options(MenuList* list) {
	MenuItem* items = list->items;
	int type = list->type;

	bool dirty = true;
	int show_options = 1;
	IndicatorType show_settings = INDICATOR_NONE;
	int await_input = 0;

	MenuRows m = {.list = list, .editing = -1};
	int count;
	for (count = 0; items[count].name; count++)
		;
	int selected = 0;

	OptionSaveChanges_updateDesc();
	OptionAchievements_updateDesc();
	// a sleep or power-off from the picker or the help card saves the game as this loop's own does
	SettingsRows_setSleepHooks(Menu_beforeSleep, Menu_afterSleep);
	if (menu_rows_grow(&m, count))
		menu_rows_build(&m, count, selected, false);
	else
		show_options = 0;

	int defer_menu = false;
	while (show_options) {
		if (await_input) {
			defer_menu = true;
			list->on_confirm(list, selected);

			selected = (selected + 1) % count;
			dirty = true;
			await_input = false;
		}

		GFX_startFrame();
		PAD_poll();

		// the selected row as it stands, for the control its input asks about
		MenuItem* item = count > 0 ? &items[selected] : NULL;
		SettingItem* row = count > 0 ? &m.rows[selected] : NULL;
		if (row)
			menu_row(&m, selected, false);
		bool value_row = item && item->values && item->values != button_labels;
		int n_values = value_row ? menu_value_count(item->values) : 0;
		// a change handler may rebuild the rows (the Shaders page shows Shader settings and the slots by the count):
		// the selection and the edit follow the row's key
		int sel_before = selected;
		const char* sel_key = item ? item->key : NULL;

		if (m.editing >= 0) {
			// editing: LEFT / RIGHT step (L1 / R1 by 10) and apply at once, stopping at the ends; A or B ends; X still
			// opens the help card
			int step = 0;
			if (PAD_justRepeated(BTN_RIGHT) || PAD_justRepeated(BTN_R1))
				step = PAD_justRepeated(BTN_R1) ? 10 : 1;
			else if (PAD_justRepeated(BTN_LEFT) || PAD_justRepeated(BTN_L1))
				step = PAD_justRepeated(BTN_L1) ? -10 : -1;
			if (step && value_row) {
				menu_set_value(list, selected, settings_index_step_clamped(item->value, step, n_values));
				dirty = true;
			}
			if (PAD_justPressed(BTN_A) || PAD_justPressed(BTN_B)) {
				m.editing = -1;
				dirty = true;
			} else if (PAD_justPressed(BTN_X) && m.info_cut && row && row->desc) {
				menu_help(&m, row);
				dirty = true;
			}
		} else if (PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN)) {
			bool up = PAD_justRepeated(BTN_UP);
			if (up != (bool)PAD_justRepeated(BTN_DOWN)) {
				selected += up ? -1 : 1;
				if (selected < 0)
					selected = count - 1;
				if (selected >= count)
					selected = 0;
				dirty = true;
			}
		} else if (PAD_justPressed(BTN_B)) {
			show_options = 0;
		} else if (PAD_justPressed(BTN_A) && item) {
			int result = MENU_CALLBACK_NOP;
			// a value row with its own A (Shaders preset: the live preview) keeps it
			SRControl ctrl = value_row ? SettingsRows_control(screen, row) : SR_NONE;
			SRPadA pa = value_row && !item->on_confirm ? SR_padA(row, ctrl) : SR_A_OWN;
			if (pa == SR_A_FLIP)
				menu_set_value(list, selected, (item->value + 1) % (n_values > 0 ? n_values : 1));
			else if (pa == SR_A_EDIT)
				m.editing = selected;
			else if (pa == SR_A_PICK) {
				int idx = SettingsRows_pick(screen, menu_draw_page, &m, item->name, (const char* const*)item->values,
											n_values, item->value);
				if (idx >= 0)
					menu_set_value(list, selected, idx);
			} else if (item->on_confirm)
				result = item->on_confirm(list, selected); // item-specific action, eg. Save for all games
			else if (item->submenu)
				result = Menu_options(item->submenu); // drill down, eg. main options menu
			else if (list->on_confirm) {
				if (item->values == button_labels)
					await_input = 1; // button binding
				else
					result = list->on_confirm(list, selected); // list-specific action, eg. a category's page
			}
			if (result == MENU_CALLBACK_EXIT)
				show_options = 0;
			else {
				if (result == MENU_CALLBACK_NEXT_ITEM)
					selected = (selected + 1) % count;
				dirty = true;
			}
		} else if (PAD_justPressed(BTN_X) && item) {
			if (type == MENU_INPUT) { // a binding: X clears it
				item->value = 0;
				if (item->on_change)
					item->on_change(list, selected);
				else if (list->on_change)
					list->on_change(list, selected);
				selected = (selected + 1) % count;
				dirty = true;
			} else if (m.info_cut && row && row->desc) { // the "?": the whole description
				menu_help(&m, row);
				dirty = true;
			}
		}

		if (!defer_menu)
			PWR_update(&dirty, &show_settings, Menu_beforeSleep, Menu_afterSleep);
		if (UI_statusBarChanged())
			dirty = true;

		// defer_menu suppresses power handling while the just-bound button (and
		// any held MENU modifier) is released. Cleared once no button is down, not
		// on BTN_MENU's release: a plain button is bound without MENU, and sleep and
		// power would stay disabled for the rest of the options session.
		if (defer_menu && !PAD_anyPressed())
			defer_menu = false;

		// recount after a handler rebuilt the rows (a row past the new end has a NULL name), then put the selection
		// (and the edit) back on the row it was on
		items = list->items;
		for (count = 0; items[count].name; count++)
			;
		bool same_row = sel_key && selected < count && items[selected].key && strcmp(items[selected].key, sel_key) == 0;
		if (sel_key && selected == sel_before && !same_row) {
			int moved = menu_find_key(items, count, sel_key);
			if (moved >= 0) {
				if (m.editing == selected)
					m.editing = moved;
				selected = moved;
			}
		}
		if (selected >= count)
			selected = count - 1;
		if (selected < 0)
			selected = 0;
		if (m.editing >= count)
			m.editing = -1;
		if (!menu_rows_grow(&m, count))
			break;

		if (dirty) {
			menu_rows_build(&m, count, selected, await_input);
			menu_draw_page(screen, &m);

			// Bottom bar
			if (type == MENU_INPUT)
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "X", "CLEAR", "A", "SET", NULL});
			else {
				const char* hints[12];
				SettingItem* sel = count > 0 ? &m.rows[selected] : NULL;
				SR_hints(sel, sel ? SettingsRows_control(screen, sel) : SR_NONE, m.editing >= 0, m.info_cut, false,
						 "BACK", hints, (int)(sizeof(hints) / sizeof(hints[0])));
				UI_renderButtonHintBar(screen, (char**)hints);
			}

			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_delay();
		}
	}

	free(m.rows);
	free(m.descs);
	free(m.shorts);
	return 0;
}
