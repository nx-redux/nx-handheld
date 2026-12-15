#ifndef MENU_ITEMS_MODEL_H
#define MENU_ITEMS_MODEL_H

// The main menu's options menu (MENU on a row, Home's focus or an empty page): nx-mobile's grouped, sentence-case
// rows (spec 2026-12-15-redesign-p1-options-lists-design.md §5). The caller probes the entry (resume state, pins, the
// emu pak's capability markers, the tabs) and this lays out the groups. Pure, host-tested
// (common/tests/test_menu_items_model.c).

#include <stdbool.h>

// Action ids (GameList_runContextAction). Menu-only, never stored.
enum {
	MENU_ID_REFRESH = 1,
	MENU_ID_TOOLS = 2,	   // a hidden tab's list
	MENU_ID_UNPIN_ROW = 3, // a pinned row that is neither a game nor a tool (a legacy pinned folder, a pinned console)
	MENU_ID_CONSOLES = 4,
	MENU_ID_COLLECTIONS = 5,
	MENU_ID_GAMES = 6,
	MENU_ID_PIN_TOOL = 20,
	MENU_ID_UNPIN_TOOL = 21,
	MENU_ID_PIN = 30,
	MENU_ID_UNPIN = 31,
	MENU_ID_DELETE = 32,
	MENU_ID_RENAME = 33,
	MENU_ID_ADD_TO_COLLECTION = 34,
	MENU_ID_NETPLAY = 35,
	MENU_ID_EMU_OPTIONS = 36,
	MENU_ID_FETCH_ART = 37,
	MENU_ID_LAUNCH_OPTIONS = 38,
	MENU_ID_RESUME = 39,
	MENU_ID_PLAY_FROM_START = 40,
	MENU_ID_LAYOUT = 41,
	MENU_ID_RENAME_COLLECTION = 42, // a Collections-tab row
	MENU_ID_DELETE_COLLECTION = 43,
};

typedef struct {
	bool can_resume;	 // the game has a save state (auto-resume slot)
	bool a_resumes;		 // Settings > System > A resumes
	bool netplay;		 // the game's emu pak ships the netplay marker
	bool simple;		 // simple mode: only the PLAY group
	bool home_visible;	 // the Home tab shows: pin rows are offered only then
	bool pinned;		 // the row is pinned to Home
	bool can_pin;		 // the row could be pinned (a game or a tool, and Home has room)
	bool is_game;		 // a ROM or a folder game
	bool emu_options;	 // the emu pak ships options.sh
	bool launch_options; // the emu pak ships launch_options.sh
	bool fetch_art;		 // the game has no art and its console can fetch some
	bool at_root;		 // a tab's own page: THIS PAGE holds Layout, Refresh games and the hidden tabs
	// a hidden tab whose list can be pushed (at_root only)
	bool hidden_games, hidden_consoles, hidden_collections, hidden_tools;
	// Beyond the brief's fields:
	bool is_tool;		// a tool pak: its pin rows use the tool ids (20 / 21)
	bool is_collection; // a Collections-tab row: Rename and Delete under ORGANISE
	bool in_list;		// a pushed list (a console's games, Search, a collection): THIS PAGE holds Layout alone
} MenuItemsInput;

typedef struct {
	const char* label; // a static string
	int id;			   // -1 for a header
	bool header;	   // a group label ("Play", "Organise", "Set up", "This page"), never selected
} MenuItemSpec;

// Fills out (max entries) with the menu's rows in order: PLAY, ORGANISE, SET UP, THIS PAGE, each group's header
// before its rows and no header for an empty group. Returns the count written (0: no menu). Rows past max are dropped
// (a header is never left without a row after it).
int MenuItems_build(const MenuItemsInput* in, MenuItemSpec* out, int max);

#endif
