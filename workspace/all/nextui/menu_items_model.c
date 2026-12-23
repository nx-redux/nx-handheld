// The options menu's rows. SDL-free so it can be host-tested (common/tests/test_menu_items_model.c); optionsmenu.c probes
// the entry and opens the menu.

#include "menu_items_model.h"

#include <stddef.h>

#define GROUP_MAX 8 // the largest group: THIS PAGE's Layout, Refresh games and four hidden tabs

typedef struct {
	const char* label;
	int n;
	MenuItemSpec rows[GROUP_MAX];
} Group;

static void row(Group* g, const char* label, int id) {
	if (g->n < GROUP_MAX)
		g->rows[g->n++] = (MenuItemSpec){label, id, false};
}

// The group's header then its rows, while there is room for the header and at least one row; an empty group adds
// nothing.
static int emit(const Group* g, MenuItemSpec* out, int count, int max) {
	if (g->n == 0 || count + 2 > max)
		return count;
	out[count++] = (MenuItemSpec){g->label, -1, true};
	for (int i = 0; i < g->n && count < max; i++)
		out[count++] = g->rows[i];
	return count;
}

int MenuItems_build(const MenuItemsInput* in, MenuItemSpec* out, int max) {
	if (!in || !out || max <= 0)
		return 0;

	Group play = {"Play", 0, {{0}}};
	if (in->is_game) {
		// A resumes: the save is A's, the menu offers the other start. A starts fresh: the menu offers the save.
		if (in->can_resume)
			row(&play, in->a_resumes ? "Play from start" : "Resume",
				in->a_resumes ? MENU_ID_PLAY_FROM_START : MENU_ID_RESUME);
		if (in->netplay)
			row(&play, "Netplay", MENU_ID_NETPLAY);
	}
	int count = emit(&play, out, 0, max);

	// simple mode: kids can't pin, delete, rename, collect or change a game's options, nor a page's layout; they can
	// still refresh the games
	if (!in->simple) {
		Group organise = {"Organise", 0, {{0}}};
		if (in->home_visible) { // pins show only on Home
			int unpin = MENU_ID_UNPIN_ROW;
			if (in->is_tool)
				unpin = MENU_ID_UNPIN_TOOL;
			else if (in->is_game)
				unpin = MENU_ID_UNPIN;
			if (in->pinned)
				row(&organise, "Unpin from Home", unpin);
			else if (in->can_pin && (in->is_game || in->is_tool))
				row(&organise, "Pin to Home", in->is_tool ? MENU_ID_PIN_TOOL : MENU_ID_PIN);
		}
		if (in->is_game) {
			row(&organise, "Add to collection", MENU_ID_ADD_TO_COLLECTION);
			row(&organise, "Rename", MENU_ID_RENAME);
			row(&organise, "Delete", MENU_ID_DELETE);
		} else if (in->is_collection) {
			row(&organise, "Rename", MENU_ID_RENAME_COLLECTION);
			row(&organise, "Delete", MENU_ID_DELETE_COLLECTION);
		}
		count = emit(&organise, out, count, max);

		Group set_up = {"Set up", 0, {{0}}};
		if (in->is_game) {
			if (in->emu_options)
				row(&set_up, "Emulator options", MENU_ID_EMU_OPTIONS);
			if (in->launch_options)
				row(&set_up, "Launch options", MENU_ID_LAUNCH_OPTIONS);
			if (in->fetch_art)
				row(&set_up, "Fetch art", MENU_ID_FETCH_ART);
		}
		count = emit(&set_up, out, count, max);
	}

	Group page = {"This page", 0, {{0}}};
	if ((in->at_root || in->in_list) && !in->simple)
		row(&page, "Layout", MENU_ID_LAYOUT);
	if (in->at_root)
		row(&page, "Refresh games", MENU_ID_REFRESH);
	if (in->at_root && !in->simple) {
		// a hidden tab's list stays reachable here, in tab order (Tools must: Settings lives there)
		if (in->hidden_games)
			row(&page, "Games", MENU_ID_GAMES);
		if (in->hidden_consoles)
			row(&page, "Consoles", MENU_ID_CONSOLES);
		if (in->hidden_collections)
			row(&page, "Collections", MENU_ID_COLLECTIONS);
		if (in->hidden_tools)
			row(&page, "Tools", MENU_ID_TOOLS);
	}
	return emit(&page, out, count, max);
}
