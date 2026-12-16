// The options menu's rows (nextui/menu_items_model.c): the groups PLAY, ORGANISE, SET UP, THIS PAGE in sentence case.
#include "../../nextui/menu_items_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define MAX 24

static MenuItemSpec rows[MAX];
static int count;

static void build(const MenuItemsInput* in) {
	memset(rows, 0, sizeof(rows));
	count = MenuItems_build(in, rows, MAX);
}

static void dump(void) {
	for (int i = 0; i < count; i++)
		printf("  %2d %s%s (%d)\n", i, rows[i].header ? "# " : "", rows[i].label, rows[i].id);
}

// The rows, headers written "#Label", in order.
static void rows_are(const char* const* want, int n, const char* what) {
	bool ok = count == n;
	for (int i = 0; ok && i < n; i++) {
		const char* w = want[i];
		bool header = w[0] == '#';
		if (header)
			w++;
		ok = rows[i].header == header && strcmp(rows[i].label, w) == 0 && (header ? rows[i].id == -1 : rows[i].id > 0);
	}
	if (!ok) {
		printf("%s: got %d rows\n", what, count);
		dump();
		assert(0);
	}
}

static int find(const char* label) {
	for (int i = 0; i < count; i++)
		if (!rows[i].header && strcmp(rows[i].label, label) == 0)
			return i;
	return -1;
}

static void id_is(const char* label, int id) {
	int i = find(label);
	if (i < 0 || rows[i].id != id) {
		printf("%s: want id %d\n", label, id);
		dump();
		assert(0);
	}
}

// A game in a console's list, every capability on.
static MenuItemsInput game(void) {
	MenuItemsInput in = {0};
	in.is_game = true;
	in.can_resume = true;
	in.a_resumes = true;
	in.netplay = true;
	in.home_visible = true;
	in.can_pin = true;
	in.emu_options = true;
	in.launch_options = true;
	in.fetch_art = true;
	in.in_list = true;
	return in;
}

static void a_resumes_offers_play_from_start(void) {
	MenuItemsInput in = game();
	build(&in);
	const char* want[] = {"#Play", "Play from start", "Netplay", "#Organise", "Pin to Home",
						  "Add to collection", "Rename", "Delete", "#Set up", "Emulator options",
						  "Launch options", "Fetch art", "#This page", "Layout"};
	rows_are(want, sizeof(want) / sizeof(want[0]), "a_resumes + can_resume");
	id_is("Play from start", MENU_ID_PLAY_FROM_START);
	id_is("Netplay", MENU_ID_NETPLAY);
	id_is("Pin to Home", MENU_ID_PIN);
	id_is("Add to collection", MENU_ID_ADD_TO_COLLECTION);
	id_is("Rename", MENU_ID_RENAME);
	id_is("Delete", MENU_ID_DELETE);
	id_is("Emulator options", MENU_ID_EMU_OPTIONS);
	id_is("Launch options", MENU_ID_LAUNCH_OPTIONS);
	id_is("Fetch art", MENU_ID_FETCH_ART);
	id_is("Layout", MENU_ID_LAYOUT);
	assert(find("Resume") < 0);
}

static void a_starts_fresh_offers_resume(void) {
	MenuItemsInput in = game();
	in.a_resumes = false;
	build(&in);
	assert(rows[0].header && strcmp(rows[0].label, "Play") == 0);
	assert(strcmp(rows[1].label, "Resume") == 0 && rows[1].id == MENU_ID_RESUME);
	assert(find("Play from start") < 0);
}

static void no_save_offers_neither(void) {
	MenuItemsInput in = game();
	in.can_resume = false;
	build(&in);
	assert(find("Resume") < 0 && find("Play from start") < 0);
	assert(rows[0].header && strcmp(rows[1].label, "Netplay") == 0);
	in.a_resumes = false;
	build(&in);
	assert(find("Resume") < 0 && find("Play from start") < 0);
}

static void empty_play_group_has_no_header(void) {
	MenuItemsInput in = game();
	in.can_resume = false;
	in.netplay = false;
	build(&in);
	assert(rows[0].header && strcmp(rows[0].label, "Organise") == 0);
}

static void simple_mode_keeps_play_and_refresh(void) {
	MenuItemsInput in = game();
	in.simple = true;
	in.at_root = true;
	in.hidden_tools = true;
	build(&in);
	const char* want[] = {"#Play", "Play from start", "Netplay", "#This page", "Refresh games"};
	rows_are(want, 5, "simple at root");
	in.can_resume = false;
	in.netplay = false;
	build(&in);
	const char* refresh[] = {"#This page", "Refresh games"};
	rows_are(refresh, 2, "simple at root, nothing to play");
	in.at_root = false;
	in.in_list = true;
	build(&in);
	assert(count == 0);
}

static void home_hidden_drops_pin_rows(void) {
	MenuItemsInput in = game();
	in.home_visible = false;
	build(&in);
	assert(find("Pin to Home") < 0 && find("Unpin from Home") < 0);
	in.pinned = true;
	build(&in);
	assert(find("Pin to Home") < 0 && find("Unpin from Home") < 0);
	assert(find("Add to collection") >= 0);
}

static void pinned_game_unpins(void) {
	MenuItemsInput in = game();
	in.pinned = true;
	build(&in);
	id_is("Unpin from Home", MENU_ID_UNPIN);
	assert(find("Pin to Home") < 0);
	in.pinned = false;
	in.can_pin = false; // Home is full
	build(&in);
	assert(find("Pin to Home") < 0 && find("Unpin from Home") < 0);
}

static void root_this_page_with_hidden_consoles(void) {
	MenuItemsInput in = game();
	in.in_list = false;
	in.at_root = true;
	in.hidden_consoles = true;
	build(&in);
	int h = -1;
	for (int i = 0; i < count; i++)
		if (rows[i].header && strcmp(rows[i].label, "This page") == 0)
			h = i;
	assert(h >= 0 && count == h + 4);
	assert(strcmp(rows[h + 1].label, "Layout") == 0 && rows[h + 1].id == MENU_ID_LAYOUT);
	assert(strcmp(rows[h + 2].label, "Refresh games") == 0 && rows[h + 2].id == MENU_ID_REFRESH);
	assert(strcmp(rows[h + 3].label, "Consoles") == 0 && rows[h + 3].id == MENU_ID_CONSOLES);
}

static void root_hidden_tabs_in_tab_order(void) {
	MenuItemsInput in = {0};
	in.at_root = true;
	in.home_visible = true;
	in.hidden_tools = true;
	in.hidden_collections = true;
	in.hidden_consoles = true;
	in.hidden_games = true;
	build(&in); // an empty tab's page: no entry
	const char* want[] = {"#This page", "Layout", "Refresh games", "Games", "Consoles", "Collections", "Tools"};
	rows_are(want, 7, "hidden tabs");
	id_is("Games", MENU_ID_GAMES);
	id_is("Collections", MENU_ID_COLLECTIONS);
	id_is("Tools", MENU_ID_TOOLS);
}

static void pushed_list_offers_layout_alone(void) {
	MenuItemsInput in = game();
	in.hidden_consoles = true; // never pushed over a pushed list
	build(&in);
	assert(find("Layout") >= 0 && find("Refresh games") < 0 && find("Consoles") < 0);
	in.in_list = false; // Home's Continue is at its root; nothing else is neither
	build(&in);
	assert(find("Layout") < 0 && find("This page") < 0);
}

static void collection_game_offers_emulator_options(void) {
	// a game in a collection's list: its path is the ROM's own, the capability probes answer as in its console
	MenuItemsInput in = game();
	in.can_resume = false;
	in.launch_options = false;
	in.fetch_art = false;
	build(&in);
	id_is("Emulator options", MENU_ID_EMU_OPTIONS);
	assert(find("Launch options") < 0);
	in.emu_options = false;
	build(&in);
	assert(find("Emulator options") < 0);
	int set_up = -1;
	for (int i = 0; i < count; i++)
		if (rows[i].header && strcmp(rows[i].label, "Set up") == 0)
			set_up = i;
	assert(set_up < 0); // empty: no header
}

static void tool_pins_with_tool_ids(void) {
	MenuItemsInput in = {0};
	in.is_tool = true;
	in.home_visible = true;
	in.can_pin = true;
	in.at_root = true;
	build(&in);
	const char* want[] = {"#Organise", "Pin to Home", "#This page", "Layout", "Refresh games"};
	rows_are(want, 5, "tool");
	id_is("Pin to Home", MENU_ID_PIN_TOOL);
	in.pinned = true;
	build(&in);
	id_is("Unpin from Home", MENU_ID_UNPIN_TOOL);
	assert(find("Play from start") < 0 && find("Add to collection") < 0 && find("Emulator options") < 0);
}

static void collection_row_renames_and_deletes(void) {
	MenuItemsInput in = {0};
	in.is_collection = true;
	in.home_visible = true;
	in.at_root = true;
	build(&in);
	const char* want[] = {"#Organise", "Rename", "Delete", "#This page", "Layout", "Refresh games"};
	rows_are(want, 6, "collection row");
	id_is("Rename", MENU_ID_RENAME_COLLECTION);
	id_is("Delete", MENU_ID_DELETE_COLLECTION);
}

static void pinned_folder_unpins_as_a_row(void) {
	MenuItemsInput in = {0};
	in.pinned = true;
	in.home_visible = true;
	in.at_root = true;
	build(&in);
	id_is("Unpin from Home", MENU_ID_UNPIN_ROW);
	in.can_pin = true; // a plain folder is never offered a pin, whatever the caller says
	in.pinned = false;
	build(&in);
	assert(find("Pin to Home") < 0);
}

static void capped_at_max(void) {
	MenuItemsInput in = game();
	in.in_list = false;
	in.at_root = true;
	in.hidden_consoles = in.hidden_collections = in.hidden_tools = true;
	MenuItemSpec small[5];
	int n = MenuItems_build(&in, small, 5);
	assert(n == 5);
	assert(small[0].header && small[3].header && strcmp(small[3].label, "Organise") == 0);
	n = MenuItems_build(&in, small, 4); // a header with no room for a row after it is left out
	assert(n == 3);
	assert(MenuItems_build(&in, small, 0) == 0);
	assert(MenuItems_build(NULL, small, 5) == 0);
}

int main(void) {
	a_resumes_offers_play_from_start();
	a_starts_fresh_offers_resume();
	no_save_offers_neither();
	empty_play_group_has_no_header();
	simple_mode_keeps_play_and_refresh();
	home_hidden_drops_pin_rows();
	pinned_game_unpins();
	root_this_page_with_hidden_consoles();
	root_hidden_tabs_in_tab_order();
	pushed_list_offers_layout_alone();
	collection_game_offers_emulator_options();
	tool_pins_with_tool_ids();
	collection_row_renames_and_deletes();
	pinned_folder_unpins_as_a_row();
	capped_at_max();
	printf("menu_items_model: all tests passed\n");
	return 0;
}
