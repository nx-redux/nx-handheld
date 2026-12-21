#include "ma_internal.h"
#include "utils.h"
#include "ma_frontend_opts.h"
#include "notification.h"
#include "ui_buttonhintbar.h"
#include "ui_draw.h"
#include "ui_list.h"
#include "ui_accent.h"
#include <strings.h>
#include "ra_integration.h"
#include "ma_core.h"
#include <libgen.h>
#include "ma_menu.h"
#include "ma_config.h"
#include "ma_options.h"
#include "ma_cheats.h"
#include "ma_shaders.h"
#include "ma_present.h"

static int Menu_messageWithFont(char* message, char** pairs, TTF_Font* f) {
	Present_stop();
	GFX_setMode(MODE_MAIN);
	bool dirty = true;
	while (1) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justPressed(BTN_A) || PAD_justPressed(BTN_B))
			break;

		PWR_update(&dirty, NULL, Menu_beforeSleep, Menu_afterSleep);

		if (dirty) {
			GFX_clear(screen);
			GFX_blitMessage(f, message, screen, &(SDL_Rect){UI_listTextX(), SCALE1(PADDING), screen->w - 2 * UI_listTextX(), screen->h - SCALE1(PILL_SIZE + PADDING)});
			UI_renderButtonHintBar(screen, pairs);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_delay();
		}
	}
	GFX_setMode(MODE_MENU);
	return MENU_CALLBACK_NOP; // TODO: this should probably be an arg
}

int Menu_message(char* message, char** pairs) {
	return Menu_messageWithFont(message, pairs, font.medium);
}


int OptionFrontend_optionChanged(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	Config_syncFrontend(item->key, item->value);
	return MENU_CALLBACK_NOP;
}
static MenuList OptionFrontend_menu = {
	.type = MENU_VAR,
	.title = "Frontend",
	.on_change = OptionFrontend_optionChanged,
	.items = NULL,
};
int OptionFrontend_openMenu(MenuList* list, int i) {
	if (OptionFrontend_menu.items == NULL) {
		// TODO: where do I free this? I guess I don't :sweat_smile:
		if (!config.frontend.enabled_count) {
			int enabled_count = 0;
			for (int i = 0; i < config.frontend.count; i++) {
				if (!config.frontend.options[i].lock)
					enabled_count += 1;
			}
			config.frontend.enabled_count = enabled_count;
			config.frontend.enabled_options = calloc(enabled_count + 1, sizeof(Option*));
			int j = 0;
			for (int i = 0; i < config.frontend.count; i++) {
				Option* item = &config.frontend.options[i];
				if (item->lock)
					continue;
				config.frontend.enabled_options[j] = item;
				j += 1;
			}
		}
		OptionFrontend_menu.items = calloc(config.frontend.enabled_count + 1, sizeof(MenuItem));
		for (int j = 0; j < config.frontend.enabled_count; j++) {
			Option* option = config.frontend.enabled_options[j];
			MenuItem* item = &OptionFrontend_menu.items[j];
			item->key = option->key;
			item->name = option->name;
			item->desc = option->desc;
			item->full = option->full;
			item->value = option->value;
			item->values = option->labels;
		}
	} else {
		// update values
		for (int j = 0; j < config.frontend.enabled_count; j++) {
			Option* option = config.frontend.enabled_options[j];
			MenuItem* item = &OptionFrontend_menu.items[j];
			item->value = option->value;
		}
	}
	Menu_options(&OptionFrontend_menu);
	return MENU_CALLBACK_NOP;
}

// The libretro options API has no restart-required flag; every shipped core
// that has restart-only options marks them with "restart" or "reload" in the
// label or info text (audited against workspace/*/cores/src). Options that
// can't take effect while a game is running stay in the pre-launch editor
// (options.elf) and are hidden from the in-game menu.
static int Option_requiresRestart(Option* option) {
	static char* words[] = {"restart", "reload", NULL};
	char* texts[] = {option->name, option->desc, option->full};
	for (int i = 0; words[i]; i++) {
		for (int j = 0; j < 3; j++) {
			if (texts[j] && containsString(texts[j], words[i]))
				return 1;
		}
	}
	return 0;
}

static int OptionEmulator_optionChanged(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	// sets config.core.changed; the core picks the new value up through
	// RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE on its next frame
	OptionList_setOptionRawValue(&config.core, item->key, item->value);
	return MENU_CALLBACK_NOP;
}

static int OptionEmulator_optionDetail(MenuList* list, int i);

static MenuList OptionEmulator_menu = {
	.type = MENU_FIXED,
	.title = "Core Options",
	.on_confirm = OptionEmulator_optionDetail, // TODO: this needs pagination to be truly useful
	.on_change = OptionEmulator_optionChanged,
	.items = NULL,
};

static int OptionEmulator_optionDetail(MenuList* list, int i) {
	MenuItem* item = &list->items[i];

	if (item->values == NULL) {
		// This is a category item
		// Display the corresponding submenu
		list->category = item->key;

		int prev_enabled_count = config.core.enabled_count;
		Option** prev_enabled = config.core.enabled_options;
		MenuItem* prev_items = OptionEmulator_menu.items;
		char* prev_title = OptionEmulator_menu.title;
		OptionEmulator_menu.title = item->name; // category display name

		OptionEmulator_openMenu(list, 0);
		list->category = NULL;

		config.core.enabled_count = prev_enabled_count;
		config.core.enabled_options = prev_enabled;
		OptionEmulator_menu.items = prev_items;
		OptionEmulator_menu.title = prev_title;
		return MENU_CALLBACK_NOP;
	} else {
		Option* option = OptionList_getOption(&config.core, item->key);
		if (!option->full)
			return MENU_CALLBACK_NOP;
		char text[1024]; // the full text wrapped to the screen (a copy: the rows show it unwrapped)
		snprintf(text, sizeof(text), "%s", option->full);
		GFX_wrapText(font.medium, text, DEVICE_WIDTH - SCALE1(2 * PADDING), 16);
		return Menu_messageWithFont(text, (char*[]){"B", "BACK", NULL}, font.medium);
	}
}

static int OptionEmulator_visible(Option* option) {
	return !option->lock && !option->hidden && !Option_requiresRestart(option);
}

int OptionEmulator_openMenu(MenuList* list, int index) {
	if (list->category == NULL) {
		if (core.update_visibility_callback) {
			core.update_visibility_callback();
		}
	}

	int enabled_count = 0;
	config.core.enabled_options = calloc(config.core.count + 1, sizeof(Option*));
	if (!config.core.enabled_options) {
		Menu_message("Out of memory.", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}
	for (int i = 0; i < config.core.count; i++) {
		Option* item = &config.core.options[i];

		if (!OptionEmulator_visible(item)) {
			continue;
		}
		// Restrict to the current category
		if (list->category == NULL && item->category) {
			continue;
		}
		if (list->category && (item->category == NULL || strcmp(item->category, list->category))) {
			continue;
		}

		config.core.enabled_options[enabled_count++] = item;
	}
	config.core.enabled_count = enabled_count;

	// If we are at the top level, add the categories — but only those with at
	// least one visible option, since the restart filter can empty one out
	int cat_count = 0;
	OptionCategory** cats = NULL;

	if (list->category == NULL && config.core.categories) {
		int total = 0;
		while (config.core.categories[total].key)
			total++;
		cats = calloc(total + 1, sizeof(OptionCategory*));
		for (int c = 0; cats && c < total; c++) {
			OptionCategory* cat = &config.core.categories[c];
			for (int i = 0; i < config.core.count; i++) {
				Option* item = &config.core.options[i];
				if (OptionEmulator_visible(item) && item->category && !strcmp(item->category, cat->key)) {
					cats[cat_count++] = cat;
					break;
				}
			}
		}
	}

	OptionEmulator_menu.items = calloc(cat_count + config.core.enabled_count + 1, sizeof(MenuItem));
	if (!OptionEmulator_menu.items) {
		cat_count = 0;
		config.core.enabled_count = 0;
	}

	for (int i = 0; i < cat_count; i++) {
		OptionCategory* cat = cats[i];
		MenuItem* item = &OptionEmulator_menu.items[i];
		item->key = cat->key;
		item->name = cat->desc;
		item->desc = cat->info;
	}

	for (int i = 0; i < config.core.enabled_count; i++) {
		Option* option = config.core.enabled_options[i];
		MenuItem* item = &OptionEmulator_menu.items[cat_count + i];
		item->key = option->key;
		item->name = option->name;
		item->desc = option->desc;
		item->full = option->full;
		item->value = option->value;
		item->values = option->labels;
	}

	if (cat_count || config.core.enabled_count) {
		Menu_options(&OptionEmulator_menu);
	} else if (!OptionEmulator_menu.items) {
		Menu_message("Out of memory.", (char*[]){"B", "BACK", NULL});
	} else {
		if (list->category) {
			Menu_message("This category has no options.", (char*[]){"B", "BACK", NULL});
		} else {
			Menu_message("This core has no options that\ncan be changed while running.", (char*[]){"B", "BACK", NULL});
		}
	}

	free(cats);
	free(OptionEmulator_menu.items);
	free(config.core.enabled_options);
	OptionEmulator_menu.items = NULL;
	config.core.enabled_count = 0;
	config.core.enabled_options = NULL;

	return MENU_CALLBACK_NOP;
}

// Block until the user presses a button, then record it (plus MENU as a
// modifier) into item/button. Used by the controls binder.
static int OptionBind_pollLoop(MenuItem* item, ButtonMapping* button) {
	// Binding a MENU+button combo means holding MENU well past keymon's
	// long-press threshold; the flag tells keymon not to pop the OSD.
	touch(OSD_SUPPRESS_PATH);
	int bound = 0;
	while (!bound) {
		GFX_startFrame();
		PAD_poll();

		// NOTE: off by one because of the initial NONE value; id 0 is NONE
		// itself — no button to poll, and 1 << -1 is undefined behavior
		for (int id = 1; id <= LOCAL_BUTTON_COUNT; id++) {
			if (PAD_justPressed(1 << (id - 1))) {
				item->value = id;
				button->local = id - 1;
				if (PAD_isPressed(BTN_MENU)) {
					item->value += LOCAL_BUTTON_COUNT;
					button->mod = 1;
				} else {
					button->mod = 0;
				}
				bound = 1;
				break;
			}
		}
		GFX_delay();
	}
	unlink(OSD_SUPPRESS_PATH);
	return MENU_CALLBACK_NEXT_ITEM;
}

int OptionControls_bind(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	if (item->values != button_labels) {
		return MENU_CALLBACK_NOP;
	}

	ButtonMapping* button = &config.controls[item->id];
	return OptionBind_pollLoop(item, button);
}
int OptionControls_unbind(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	if (item->values != button_labels)
		return MENU_CALLBACK_NOP;

	ButtonMapping* button = &config.controls[item->id];
	button->local = -1;
	button->mod = 0;
	return MENU_CALLBACK_NOP;
}
int OptionControls_optionChanged(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	if (item->values != gamepad_labels)
		return MENU_CALLBACK_NOP;

	if (Config_gamepadRowShown()) {
		gamepad_type = item->value;
		int device = strtol(gamepad_values[item->value], NULL, 0);
		core.set_controller_port_device(0, device);
		core.set_controller_port_device(1, device); // player 2 (netplay) gets the same pad
	}
	return MENU_CALLBACK_NOP;
}
static MenuList OptionControls_menu = {
	.type = MENU_INPUT,
	.title = "Controls",
	.desc = "Press A to set and X to clear."
			"\nSupports single button and MENU+button.",
	.on_confirm = OptionControls_bind,
	.on_change = OptionControls_unbind,
	.items = NULL};

int OptionControls_openMenu(MenuList* list, int i) {
	if (OptionControls_menu.items == NULL) {
		// TODO: where do I free this?
		OptionControls_menu.items = calloc(RETRO_BUTTON_COUNT + 1 + Config_gamepadRowShown(), sizeof(MenuItem));
		int k = 0;

		if (Config_gamepadRowShown()) {
			MenuItem* item = &OptionControls_menu.items[k++];
			item->name = "Controller";
			item->desc = "Select the type of controller.";
			item->value = gamepad_type;
			item->values = gamepad_labels;
			item->on_change = OptionControls_optionChanged;
		}

		for (int j = 0; config.controls[j].name; j++) {
			ButtonMapping* button = &config.controls[j];
			if (button->ignore)
				continue;

			MenuItem* item = &OptionControls_menu.items[k++];
			item->id = j;
			item->name = button->name;
			item->desc = NULL;
			item->value = button->local + 1;
			if (button->mod)
				item->value += LOCAL_BUTTON_COUNT;
			item->values = button_labels;
		}
	} else {
		// update values
		int k = 0;

		if (Config_gamepadRowShown()) {
			MenuItem* item = &OptionControls_menu.items[k++];
			item->value = gamepad_type;
		}

		for (int j = 0; config.controls[j].name; j++) {
			ButtonMapping* button = &config.controls[j];
			if (button->ignore)
				continue;

			MenuItem* item = &OptionControls_menu.items[k++];
			item->value = button->local + 1;
			if (button->mod)
				item->value += LOCAL_BUTTON_COUNT;
		}
	}
	Menu_options(&OptionControls_menu);
	return MENU_CALLBACK_NOP;
}

// Shortcuts set here are this console's or game's own (Save Changes keeps
// them) and win over Settings > Emulator Shortcuts; cleared ones follow the
// global binding again (Config_applyShortcuts).
static MenuList OptionShortcuts_menu;
static void OptionShortcuts_refresh(void) {
	int labels[SHORTCUT_COUNT];
	EmuShortcuts_merge(shortcut_global, shortcut_override, labels);
	for (MenuItem* item = OptionShortcuts_menu.items; item && item->name; item++) {
		int id = item->id;
		item->value = labels[id];
		if (shortcut_override[id] > 0)
			item->desc = "Set for this console/game. X: use Settings' shortcut.";
		else if (labels[id] > 0)
			item->desc = "From Settings > Emulator Shortcuts.";
		else if (shortcut_global[id] > 0)
			item->desc = "Settings' button for it is used by another shortcut here.";
		else
			item->desc = NULL;
	}
}
int OptionShortcuts_bind(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	ButtonMapping button = {0};
	int result = OptionBind_pollLoop(item, &button);
	int label = EmuShortcuts_toLabel(button.local, button.mod);
	// a button another shortcut here has is refused, as in Settings, so one
	// press never fires two (a Settings one on it is dropped by the merge)
	int shown[SHORTCUT_COUNT] = {0};
	for (MenuItem* row = list->items; row->name; row++)
		shown[row->id] = shortcut_override[row->id];
	int owner = EmuShortcuts_labelOwner(shown, label, item->id);
	// MENU+SELECT stays the Game Switcher combo (ma_input.c)
	if (!EmuShortcuts_isReserved(label) && owner < 0)
		shortcut_override[item->id] = label;
	Config_applyShortcuts();
	OptionShortcuts_refresh();
	if (owner >= 0) {
		static char refused[128];
		snprintf(refused, sizeof(refused), "%s is used by %s here. Clear it first.",
				 button_labels[label], shortcut_names[owner]);
		item->desc = refused;
		return MENU_CALLBACK_NOP; // stay on the row so the reason shows
	}
	return result;
}
int OptionShortcuts_unbind(MenuList* list, int i) {
	shortcut_override[list->items[i].id] = 0;
	Config_applyShortcuts();
	OptionShortcuts_refresh();
	return MENU_CALLBACK_NOP;
}
static MenuList OptionShortcuts_menu = {
	.type = MENU_INPUT,
	.title = "Shortcuts",
	.desc = "Press A to set and X to clear."
			"\nOverrides Settings > Emulator Shortcuts.",
	.on_confirm = OptionShortcuts_bind,
	.on_change = OptionShortcuts_unbind,
	.items = NULL};
int OptionShortcuts_openMenu(MenuList* list, int i) {
	if (OptionShortcuts_menu.items == NULL) {
		OptionShortcuts_menu.items = calloc(SHORTCUT_COUNT + 1, sizeof(MenuItem));
		int k = 0;
		for (int j = 0; j < SHORTCUT_COUNT; j++) {
			if (j >= SHORTCUT_TOGGLE_TURBO_A && j <= SHORTCUT_TOGGLE_TURBO_R2 && !PLAT_canTurbo())
				continue;
			if (j == SHORTCUT_TOGGLE_DPAD_JOYSTICK && !PLAT_canDpadJoystick())
				continue;
			MenuItem* item = &OptionShortcuts_menu.items[k++];
			item->id = j;
			item->name = (char*)shortcut_names[j];
			item->values = button_labels;
		}
	}
	OptionShortcuts_refresh();
	Menu_options(&OptionShortcuts_menu);
	return MENU_CALLBACK_NOP;
}
char* getSaveDesc(void) {
	switch (config.loaded) {
	case CONFIG_NONE:
		return "Using defaults.";
	case CONFIG_CONSOLE:
		return "Using console config.";
	case CONFIG_GAME:
		return "Using game config.";
	}
	return NULL;
}

int OptionSaveChanges_onConfirm(MenuList* list, int i) {
	char* message;
	switch (i) {
	case 0: {
		message = Config_write(CONFIG_WRITE_ALL) == 0 ? "Saved for console." : "Could not save.";
		break;
	}
	case 1: {
		message = Config_write(CONFIG_WRITE_GAME) == 0 ? "Saved for game." : "Could not save.";
		break;
	}
	default: {
		Config_restore();
		if (config.loaded)
			message = "Restored console defaults.";
		else
			message = "Restored defaults.";
		break;
	}
	}
	Menu_message(message, (char*[]){"A", "OKAY", NULL});
	OptionSaveChanges_updateDesc();
	return MENU_CALLBACK_EXIT;
}
static MenuList OptionSaveChanges_menu = {
	.type = MENU_LIST,
	.title = "Save Changes",
	.on_confirm = OptionSaveChanges_onConfirm,
	.items = (MenuItem[]){
		{"Save for console"},
		{"Save for game"},
		{"Restore defaults"},
		{NULL},
	}};
int OptionSaveChanges_openMenu(MenuList* list, int i) {
	OptionSaveChanges_updateDesc();
	OptionSaveChanges_menu.desc = getSaveDesc();
	Menu_options(&OptionSaveChanges_menu);
	return MENU_CALLBACK_NOP;
}

int OptionCheats_optionChanged(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	struct Cheat* cheat = &cheatcodes.cheats[i];

	// Block enabling cheats in RetroAchievements hardcore mode
	if (RA_isHardcoreModeActive() && item->value) {
		Notification_push(NOTIFICATION_ACHIEVEMENT, "Cheats disabled in Hardcore mode", NULL);
		item->value = 0; // Revert the toggle
		return MENU_CALLBACK_NOP;
	}

	cheat->enabled = item->value;
	Core_applyCheats(&cheatcodes);
	return MENU_CALLBACK_NOP;
}

int OptionCheats_optionDetail(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	struct Cheat* cheat = &cheatcodes.cheats[i];
	if (cheat->info)
		return Menu_message((char*)cheat->info, (char*[]){"B", "BACK", NULL});
	else
		return MENU_CALLBACK_NOP;
}

static MenuList OptionCheats_menu = {
	.type = MENU_FIXED,
	.title = "Cheats",
	.on_confirm = OptionCheats_optionDetail, // TODO: this needs pagination to be truly useful
	.on_change = OptionCheats_optionChanged,
	.items = NULL,
};
int OptionCheats_openMenu(MenuList* list, int i) {
	if (OptionCheats_menu.items == NULL) {
		// populate
		OptionCheats_menu.items = calloc(cheatcodes.count + 1, sizeof(MenuItem));
		if (!OptionCheats_menu.items) {
			Menu_message("Out of memory.", (char*[]){"B", "BACK", NULL});
			return MENU_CALLBACK_NOP;
		}
		for (int i = 0; i < cheatcodes.count; i++) {
			struct Cheat* cheat = &cheatcodes.cheats[i];
			MenuItem* item = &OptionCheats_menu.items[i];

			// a failed copy of a name ends the list there
			item->name = strdup(cheat->name);
			if (!item->name)
				break;

			if (cheat->info)
				item->desc = strdup(cheat->info);

			item->value = cheat->enabled;
			item->values = onoff_labels;
		}
	} else {
		// update
		for (int j = 0; j < cheatcodes.count; j++) {
			struct Cheat* cheat = &cheatcodes.cheats[j];
			MenuItem* item = &OptionCheats_menu.items[j];
			item->value = cheat->enabled;
		}
	}

	if (OptionCheats_menu.items[0].name) {
		Menu_options(&OptionCheats_menu);
	} else {
		// we expect at most CHEAT_MAX_PATHS paths with MAX_PATH length, just hardcode it here
		char paths[CHEAT_MAX_PATHS][MAX_PATH];
		int count = 0;
		Cheat_getPaths(paths, &count);

		// concatenate all paths into one string, and prepend title "No cheat file loaded.\n\n"
		// each path on its own line, and remove the absolute path prefix
		char cheats_path[CHEAT_MAX_LIST_LENGTH] = {0};

		// prepend title with bounds checking
		const char* title = "No cheat file loaded.\nGet cheats from Xtras > Cheat Database.\n\n";
		size_t title_len = strlen(title);

		strcpy(cheats_path, title); // Use strcpy for first string
		size_t current_len = title_len;

		for (int i = 0; i < count && i < CHEAT_MAX_DISPLAY_PATHS; i++) {
			char* p = basename(paths[i]);

			// Check for NULL return from basename
			if (p == NULL) {
				continue;
			}

			size_t p_len = strlen(p);
			size_t newline_len = (i < count - 1) ? 1 : 0; // "\n" length

			// Check if adding this path would overflow the buffer
			if (current_len + p_len + newline_len >= CHEAT_MAX_LIST_LENGTH) {
				strcat(cheats_path, "...");
				break;
			}

			// Safe to append
			strcat(cheats_path, p);
			current_len += p_len;

			if (i < count - 1) {
				strcat(cheats_path, "\n");
				current_len += 1;
			}
		}

		Menu_messageWithFont(cheats_path, (char*[]){"B", "BACK", NULL}, font.small);
	}

	return MENU_CALLBACK_NOP;
}

int OptionPragmas_optionChanged(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	for (int shader_index = 0; shader_index < config.shaders.options[SH_NROFSHADERS].value; shader_index++) {
		ShaderParam* params = PLAT_getShaderPragmas(shader_index);
		if (!params)
			continue;
		for (int j = 0; j < 32; j++) {
			if (exactMatch(params[j].name, item->key)) {
				params[j].value = strtof(item->values[item->value], NULL);
			}
		}
	}
	// iterate the active shader count, not SH_NROFSHADERS (an enum index, 2) —
	// this must mirror the loop that built the menu in OptionPragmas_openMenu
	int global_index = 0;
	for (int y = 0; y < config.shaders.options[SH_NROFSHADERS].value; y++) {
		for (int j = 0; j < config.shaderpragmas[y].count; j++) {
			MenuItem* item = &list->items[global_index];
			config.shaderpragmas[y].options[j].value = item->value;
			global_index++;
		}
	}
	return MENU_CALLBACK_NOP;
}

static MenuList PragmasOptions_menu = {
	.type = MENU_FIXED,
	.title = "Shader Settings",
	.on_confirm = NULL,
	.on_change = OptionPragmas_optionChanged,
	.items = NULL};
static int OptionPragmas_openMenu(MenuList* list, int i) {
	int progressCount = 0;
	int totalcount = 0;
	for (int y = 0; y < config.shaders.options[SH_NROFSHADERS].value; y++) {
		totalcount += config.shaderpragmas[y].count;
	}
	PragmasOptions_menu.items = calloc(totalcount + 1, sizeof(MenuItem));
	if (!PragmasOptions_menu.items) {
		Menu_message("Out of memory.", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}
	// fill bound must match the allocation loop above — SH_NROFSHADERS is an
	// enum index (2), not the shader count, and using it both overflowed the
	// allocation and dropped shader 3's settings
	for (int y = 0; y < config.shaders.options[SH_NROFSHADERS].value; y++) {
		for (int j = 0; j < config.shaderpragmas[y].count; j++) {
			MenuItem* item = &PragmasOptions_menu.items[progressCount];
			Option* configitem = &config.shaderpragmas[y].options[j];
			item->id = j;
			item->name = configitem->name;
			item->desc = configitem->desc;
			item->value = configitem->value;
			item->key = configitem->key;
			item->values = configitem->values;
			progressCount++;
		}
	}

	if (PragmasOptions_menu.items[0].name) {
		Menu_options(&PragmasOptions_menu);
	} else {
		Menu_message("No extra settings found", (char*[]){"B", "BACK", NULL});
	}

	free(PragmasOptions_menu.items);
	PragmasOptions_menu.items = NULL;

	return MENU_CALLBACK_NOP;
}
// Rows of a shader slot past "Number of Shaders" are hidden: with shaders
// off the menu shows only the preset and the count, so a slot's file name no
// longer looks like an active shader; Shader settings shows only while a
// shader is on.
static int shaderRowVisible(int opt) {
	if (opt == SH_EXTRASETTINGS)
		return config.shaders.options[SH_NROFSHADERS].value > 0;
	if (opt < SH_SHADER1)
		return 1;
	int slot = (opt - SH_SHADER1) / (SH_SHADER2 - SH_SHADER1) + 1;
	return slot <= config.shaders.options[SH_NROFSHADERS].value;
}
// Fills items (config.shaders.count + 1 entries) with the visible rows and
// NULL-terminates the rest; Menu_options recounts the rows every frame
static int OptionShaders_previewPreset(MenuList* list, int i);

// The order shown: the preset first, Shader settings, then the count and the slots
static int shaderRowOption(int row) {
	if (row == 0)
		return SH_SHADERS_PRESET;
	if (row == 1)
		return SH_EXTRASETTINGS;
	return row; // SH_NROFSHADERS onwards keep their place
}
static void fillShaderItems(MenuItem* items) {
	memset(items, 0, (config.shaders.count + 1) * sizeof(MenuItem));
	int n = 0;
	for (int row = 0; row < config.shaders.count; row++) {
		int i = shaderRowOption(row);
		if (!shaderRowVisible(i))
			continue;
		MenuItem* item = &items[n++];
		Option* configitem = &config.shaders.options[i];
		item->id = i;
		item->name = configitem->name;
		item->desc = configitem->desc;
		item->value = configitem->value;
		item->key = configitem->key;
		// the presets by name (labels: the file names without ".cfg"); the other rows show their values
		item->values = i == SH_SHADERS_PRESET && configitem->labels ? configitem->labels : configitem->values;
		if (i == SH_EXTRASETTINGS)
			item->on_confirm = OptionPragmas_openMenu;
		if (i == SH_SHADERS_PRESET)
			item->on_confirm = OptionShaders_previewPreset; // A: the live preview
	}
}
// ---- Shaders preset: the live preview ----
//
// A on Shaders preset: the paused game frame drawn through the shaders (the menu's own drawing set aside), a strip at
// the bottom naming the preset between "<" ">". LEFT / RIGHT load the previous / next preset (None first) at once;
// A or B goes back to the page with the preset kept.

#define SH_STRIP_PAD_DP 14 // the text in from the strip's ends: a list pill's padding, so it sits on the side margin
#define SH_STRIP_ARROW_GAP_DP 14
#define SH_STRIP_ALPHA 235

static void shaderPreviewText(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int cy, bool right) {
	SDL_Surface* t = TTF_RenderUTF8_Blended(f, text, c);
	if (!t)
		return;
	SDL_BlitSurface(t, NULL, dst, &(SDL_Rect){right ? x - t->w : x, cy - t->h / 2, 0, 0});
	SDL_FreeSurface(t);
}

// The strip, on a transparent full-screen surface the GL frame draws over the game: an accent-tinted bar holding the
// row's name on an accent pill and the preset between arrows, the hints under it
static void shaderPreviewStrip(SDL_Surface* s, const char* name, const char* value) {
	SDL_FillRect(s, NULL, 0);
	int hint_top = UI_buttonHintBarTop(s->h);
	int margin = UI_listEdgeInset(), pad = NX_DP(SH_STRIP_PAD_DP); // the strip reaches outside the side margin as a pill
	int h = SCALE1(PILL_SIZE);
	int x = margin, w = s->w - 2 * margin, y = hint_top - h - NX_DP(4);
	SDL_Color accent = UI_accent(), on = UI_onAccent(), white = {255, 255, 255, 255};
	Uint32 bar = SDL_MapRGBA(s->format, accent.r * 2 / 5, accent.g * 2 / 5, accent.b * 2 / 5, SH_STRIP_ALPHA);
	UI_fillRoundedRect(s, x, y, w, h, h / 2, bar);
	int label_w = 0;
	TTF_SizeUTF8(font.small, name, &label_w, NULL);
	UI_fillRoundedRect(s, x, y, label_w + 2 * pad, h, h / 2, SDL_MapRGBA(s->format, accent.r, accent.g, accent.b, 255));
	shaderPreviewText(s, font.small, name, on, x + pad, y + h / 2, false);
	int gap = NX_DP(SH_STRIP_ARROW_GAP_DP);
	int rx = x + w - pad;
	int aw = 0;
	TTF_SizeUTF8(font.small, ">", &aw, NULL);
	shaderPreviewText(s, font.small, ">", white, rx, y + h / 2, true);
	rx -= aw + gap;
	int vw = 0;
	TTF_SizeUTF8(font.small, value, &vw, NULL);
	shaderPreviewText(s, font.small, value, white, rx, y + h / 2, true);
	rx -= vw + gap;
	shaderPreviewText(s, font.small, "<", white, rx, y + h / 2, true);
	UI_renderButtonHintBar(s, (char*[]){"LEFT/RIGHT", "CHANGE", "B", "DONE", NULL});
}

static int OptionShaders_previewPreset(MenuList* list, int i) {
	Option* preset = &config.shaders.options[SH_SHADERS_PRESET];
	int count = 0;
	while (preset->values && preset->values[count])
		count++;
	if (count == 0 || renderer.true_w <= 0)
		return MENU_CALLBACK_NOP; // nothing to show the shaders on
	SDL_Surface* strip = SDL_CreateRGBSurfaceWithFormat(0, DEVICE_WIDTH, DEVICE_HEIGHT, 32, SDL_PIXELFORMAT_ABGR8888);
	if (!strip)
		return MENU_CALLBACK_NOP;

	// a toast's surface (notification.c) comes back afterwards: it sets it again only when its toasts change
	int notif_x = 0, notif_y = 0;
	SDL_Surface* notif = PLAT_getNotificationSurface(&notif_x, &notif_y);
	Present_stop();
	IndicatorType show_setting = INDICATOR_NONE;
	bool dirty = true, done = false;
	int frames = 0; // a change draws twice: both buffers show it
	PAD_reset();
	while (!done) {
		GFX_startFrame();
		PAD_poll();
		int dir = PAD_justRepeated(BTN_LEFT) ? -1 : PAD_justRepeated(BTN_RIGHT) ? 1
																				: 0;
		if (dir) {
			int to = (preset->value + dir + count) % count;
			Config_syncShaders(preset->key, to);
			applyShaderSettings();
			initShaders(); // the preset's shaders and their settings, as a change on the page does
			dirty = true;
		}
		if (PAD_justPressed(BTN_A) || PAD_justPressed(BTN_B))
			done = true;
		PWR_update(&dirty, &show_setting, Menu_beforeSleep, Menu_afterSleep);
		if (dirty) {
			frames = 2;
			dirty = false;
		}
		if (frames > 0 && !done) {
			const char* const* names = (const char* const*)(preset->labels ? preset->labels : preset->values);
			shaderPreviewStrip(strip, "Shaders preset", names[preset->value]);
			PLAT_setNotificationSurface(strip, 0, 0);
			renderer.dst = screen->pixels;
			GFX_blitRenderer(&renderer); // the paused frame, through the shaders now set
			GFX_GL_Swap();
			frames--;
		} else
			GFX_delay();
	}

	if (notif)
		PLAT_setNotificationSurface(notif, notif_x, notif_y);
	else
		PLAT_clearNotificationSurface();
	GFX_clearShaders(); // back to the menu's own drawing
	SDL_FreeSurface(strip);
	PAD_reset();
	fillShaderItems(list->items); // the preset and what it set
	return MENU_CALLBACK_NOP;
}

int OptionShaders_optionChanged(MenuList* list, int i) {
	MenuItem* item = &list->items[i];
	int id = item->id;
	// Process menu entry change, update underlying config cruft and call handler
	Config_syncShaders(item->key, item->value);
	// no shaders: no preset in use
	if (id == SH_NROFSHADERS && item->value == 0)
		config.shaders.options[SH_SHADERS_PRESET].value = 0;
	// Apply shader pragmas if needed
	applyShaderSettings();
	// Rebuild the rows: values may have changed in the handler and the
	// shader count decides which slots are shown
	fillShaderItems(list->items);
	// Recursively call Config_syncShaders again for some reason
	if (id == SH_SHADERS_PRESET)
		initShaders();
	return MENU_CALLBACK_NOP;
}

static MenuList ShaderOptions_menu = {
	.type = MENU_FIXED,
	.title = "Shaders",
	.on_confirm = NULL,
	.on_change = OptionShaders_optionChanged,
	.items = NULL};

int OptionShaders_openMenu(MenuList* list, int i) {
	int filecount;
	char shaders_glsl_dir[MAX_PATH];
	snprintf(shaders_glsl_dir, sizeof(shaders_glsl_dir), "%s/Shaders/glsl", SDCARD_PATH);
	char** filelist = list_files_in_folder(shaders_glsl_dir, &filecount, NULL, NULL);

	// Check if folder read failed or no files found
	if (!filelist || filecount == 0) {
		free_file_list(filelist); // may be a non-NULL empty list
		Menu_message("No shaders available\n/Shaders folder or shader files not found", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}

	// the three shader options share one file list (values AND labels alias
	// it); replace it once and free the previous list, which used to leak on
	// every menu open
	char** old_filelist = config.shaders.options[SH_SHADER1].values;

	for (int i = SH_SHADER1; i < config.shaders.count; i += SH_SHADER2 - SH_SHADER1) {
		config.shaders.options[i].values = filelist;
		config.shaders.options[i].labels = filelist;
	}
	// no shader on: no preset in use, whatever name the settings kept
	if (config.shaders.options[SH_NROFSHADERS].value == 0)
		config.shaders.options[SH_SHADERS_PRESET].value = 0;
	ShaderOptions_menu.items = calloc(config.shaders.count + 1, sizeof(MenuItem));
	fillShaderItems(ShaderOptions_menu.items);

	if (old_filelist && old_filelist != filelist)
		free_file_list(old_filelist);

	if (ShaderOptions_menu.items[0].name) {
		Menu_options(&ShaderOptions_menu);
	} else {
		Menu_message("No shaders available\n/Shaders folder or shader files not found", (char*[]){"B", "BACK", NULL});
	}

	free(ShaderOptions_menu.items);
	ShaderOptions_menu.items = NULL;

	return MENU_CALLBACK_NOP;
}
