#include "optionsmenu.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "utils.h"
#include "ui_contextmenu.h"
#include "ui_contextmenu_add.h"
#include "artfetch.h"
#include "collections.h"
#include "content.h"
#include "gameactions.h"
#include "gameentry.h"
#include "gamelist.h"
#include "home.h"
#include "homeart.h"
#include "imgloader.h"
#include "launcher.h"
#include "menu_items_model.h"
#include "menutabs.h"
#include "shortcuts.h"

#include <string.h>

static Entry* ctx_target = NULL; // Home's entry while its menu is open (an owned copy)

void OptionsMenu_closed(void) {
	if (ctx_target)
		Entry_free(ctx_target);
	ctx_target = NULL;
}

// Refresh games: rescan the emulator list and rebuild every tab
static void refreshGames(int root_sel) {
	Content_invalidateEmulist();
	// the marker probes and the List's art are per path: a pak or art added on the card since must show
	GameEntry_forgetProbes();
	GameList_forgetListArt();
	thumbCacheForgetMisses();
	HomeArt_forgetAll();
	MenuTabs_reload(root_sel, MENU_RELOAD_ALL);
	// a hidden tab's list pushed over the root (its menu offers Refresh games too)
	for (int i = 1; i < stack->count; i++)
		reloadDirectoryAt(i, ((Directory*)stack->items[i])->selected);
}

// Pin to Home (a game or a tool): add a shortcut and refresh the pins
static void pinEntry(Entry* entry, int root_sel, int sel) {
	if (entry) {
		Shortcuts_add(entry);
		GameList_forgetBackground();
		MenuTabs_reload(root_sel, MENU_RELOAD_PINS);
		if (stack->count > 1)
			reloadDirectoryAt(stack->count - 1, sel);
	}
}

// Unpin from Home (a game, a tool or another pinned row): drop the shortcut and refresh the pins
static void unpinEntry(Entry* entry, int root_sel, int sel) {
	if (entry) {
		Shortcuts_remove(entry);
		GameList_forgetBackground();
		MenuTabs_reload(root_sel, MENU_RELOAD_PINS);
		if (stack->count > 1)
			reloadDirectoryAt(stack->count - 1, sel);
	}
}

// Add to collection: add the rom (or a folder game's resolved cue/m3u)
static void addToCollection(Entry* entry, int root_sel, int sel) {
	if (entry) {
		char game_file[MAX_PATH];
		if (entry->type == ENTRY_ROM)
			Collections_addGame(entry->path, root_sel, sel);
		else if (GameEntry_folderGame(entry, game_file))
			// collections hold file paths: write the resolved cue/m3u
			Collections_addGame(game_file, root_sel, sel);
	}
}

// Dispatch a selected context-menu item (ids: menu_items_model.h; the rows: optionsMenuItems).
// Runs in nextui.c's main loop; blocking modals here are safe (the flip is
// synchronous, and UIKeyboard_open already blocks mid-loop from Search).
void OptionsMenu_run(int id) {
	int sel = top->selected;
	// a menu opened from Home acts on Home's entry (an owned copy), not the pins list's row
	bool from_home = ctx_target != NULL;
	Entry* entry = from_home															? ctx_target
				   : (top->entries->count > 0 && sel >= 0 && sel < top->entries->count) ? top->entries->items[sel]
																						: NULL;
	int root_sel = ((Directory*)stack->items[0])->selected;

	switch (id) {
	case MENU_ID_REFRESH: // THIS PAGE (a root)
		refreshGames(root_sel);
		break;
	case MENU_ID_TOOLS:		  // THIS PAGE (a root), offered while the Tools tab is hidden
	case MENU_ID_CONSOLES:	  // same, Consoles tab
	case MENU_ID_COLLECTIONS: // same, Collections tab
	case MENU_ID_GAMES:		  // same, Games tab
		// Push the tab's list over the current tab so B comes back to it.
		// It is a direct child of the Home tab only; from any other tab
		// openDirectory would rebuild the stack on Home.
		{
			MenuTabId pushed = MENU_TAB_TOOLS;
			if (id == MENU_ID_CONSOLES)
				pushed = MENU_TAB_CONSOLES;
			else if (id == MENU_ID_COLLECTIONS)
				pushed = MENU_TAB_COLLECTIONS;
			else if (id == MENU_ID_GAMES)
				pushed = MENU_TAB_GAMES;
			pushTabOverTab(pushed, NULL);
		}
		break;
	case MENU_ID_LAYOUT: // THIS PAGE > Layout: the Layout panel for the page shown
		GameList_openLayoutPanel();
		break;
	case MENU_ID_PIN_TOOL:
	case MENU_ID_PIN:
		pinEntry(entry, root_sel, sel);
		break;
	case MENU_ID_UNPIN_ROW: // a pinned row that is neither a game nor a tool
	case MENU_ID_UNPIN_TOOL:
	case MENU_ID_UNPIN:
		unpinEntry(entry, root_sel, sel);
		break;
	case MENU_ID_DELETE:
		GameActions_delete(entry, root_sel, sel);
		break;
	case MENU_ID_RENAME:
		GameActions_rename(entry, root_sel, sel);
		break;
	case MENU_ID_RENAME_COLLECTION: // a Collections-tab row
		if (Collections_isRow(entry))
			Collections_rename(entry, root_sel);
		break;
	case MENU_ID_DELETE_COLLECTION: // a Collections-tab row
		if (Collections_isRow(entry))
			Collections_delete(entry, root_sel);
		break;
	case MENU_ID_ADD_TO_COLLECTION:
		addToCollection(entry, root_sel, sel);
		break;
	case MENU_ID_RESUME: // offered while A starts fresh: the save state, as X
		readyResume(entry);
		if (entry && resume.can_resume) {
			resume.should_resume = true;
			if (from_home)
				MenuTabs_markHomeLaunch(); // Entry_open clears it
			Entry_open(entry);
			resume.should_resume = false; // as the list's A: never left set when nothing launched
		}
		break;
	case MENU_ID_PLAY_FROM_START: // offered while A resumes: a fresh start, the save state left as it is
		if (entry) {
			resume.should_resume = false; // openRom then hands minarch the default slot, never the auto-resume one
			if (from_home)
				MenuTabs_markHomeLaunch();
			Entry_open(entry);
		}
		break;
	case MENU_ID_NETPLAY:
		GameActions_netplay(entry, from_home);
		break;
	case MENU_ID_EMU_OPTIONS: // the pre-launch editor
		GameActions_emuOptions(entry, from_home);
		break;
	case MENU_ID_LAUNCH_OPTIONS: // per-game cores / CPU / GPU, then launch
		GameActions_launchOptions(entry, from_home);
		break;
	case MENU_ID_FETCH_ART:
		ArtFetch_run(entry);
		break;
	default:
		break;
	}

	// Home rebuilds its Continue card and pins (pin, unpin, delete and rename all change them)
	if (from_home) {
		OptionsMenu_closed();
		if (id != MENU_ID_LAYOUT) // the Layout panel changes no pin: Home keeps its focus
			Home_reset();
	}

	// Actions can swap `top` or its selection (a reload clamps the row, an
	// unpin changes the Home list, Tools pushes a folder): recompute the
	// resume state for whatever is selected now, so the X hint and handler
	// don't act on the previous row. readyResume(NULL) clears it.
	bool has_row = top->entries->count > 0 && top->selected >= 0 && top->selected < top->entries->count;
	readyResume(has_row ? top->entries->items[top->selected] : NULL);
}

// What the options menu needs to know about `entry` (NULL: an empty page) on the current page: its save state, pins,
// the emu pak's markers and the hidden tabs. The capability probes read the entry's own path (a ROM under Roms/), so a
// game in Search, the Games tab, a collection, Recents or on Home answers as in its console's list.
static void optionsMenuInput(Entry* entry, MenuItemsInput* in) {
	memset(in, 0, sizeof(*in));
	in->a_resumes = CFG_getAResumes();
	in->simple = GameList_simpleMode();
	in->home_visible = MenuTabs_isVisible(MENU_TAB_HOME);
	// a tab's own page (Home too): THIS PAGE holds Layout, Refresh games and the hidden tabs; a pushed list (a console's
	// games, Search, a collection, a hidden tab's list) has a layout only. A hidden tab's list is pushed only over a
	// tab, never over a list already pushed.
	in->at_root = stack && stack->count == 1;
	in->in_list = !in->at_root;
	if (in->at_root) {
		in->hidden_games = MenuTabs_pushable(MENU_TAB_GAMES);
		in->hidden_consoles = MenuTabs_pushable(MENU_TAB_CONSOLES);
		in->hidden_collections = MenuTabs_pushable(MENU_TAB_COLLECTIONS);
		// Tools must stay reachable: Settings.pak lives inside it, so hiding Tools would otherwise lock the user out
		in->hidden_tools = MenuTabs_pushable(MENU_TAB_TOOLS);
	}
	if (!entry)
		return;
	char game_file[MAX_PATH];
	in->is_game = entry->type == ENTRY_ROM || GameEntry_folderGame(entry, game_file);
	in->is_tool = entry->type == ENTRY_PAK;
	in->is_collection = Collections_isRow(entry);
	in->pinned = strlen(entry->path) >= strlen(SDCARD_PATH) && Shortcuts_exists(entry->path + strlen(SDCARD_PATH));
	// full (MAX_SHORTCUTS, or the tool cap): unpin something first
	in->can_pin = (in->is_game || in->is_tool) && canPinEntry(entry) && Shortcuts_canAdd(entry);
	if (!in->is_game)
		return;
	ResumeState r; // this entry's own probe: the shared `resume` belongs to the list's selected row
	readyResumeInto(entry, &r);
	in->can_resume = r.can_resume;
	in->netplay = GameEntry_netplayCapable(entry);
	in->emu_options = GameEntry_emuOptionsCapable(entry);
	in->launch_options = GameEntry_launchOptionsCapable(entry);
	// offered (in any style, never on Home) while the game has neither a screenshot nor a box art: the scraper saves the
	// screenshot and box art, plus the 2D box art, wheel and mix when Artwork Manager's settings ask for them
	char af_rom[MAX_PATH], af_out[MAX_PATH], af_tag[MAX_PATH];
	in->fetch_art = !Home_active() && ArtFetch_target(entry, af_rom, af_out, af_tag) && !ROM_hasRealArt(entry->path);
}

// The options menu's rows for `entry` on the current page into items; returns the count (0: no menu).
static int optionsMenuItems(Entry* entry, ContextMenuItem (*items)[CONTEXTMENU_MAX_ITEMS]) {
	MenuItemsInput in;
	optionsMenuInput(entry, &in);
	MenuItemSpec spec[CONTEXTMENU_MAX_ITEMS];
	int n = MenuItems_build(&in, spec, CONTEXTMENU_MAX_ITEMS);
	int idx = 0;
	for (int i = 0; i < n; i++) {
		if (spec[i].header)
			ContextMenu_addHeaderTo(*items, &idx, spec[i].label);
		else
			ContextMenu_addItem(*items, &idx, spec[i].label, spec[i].id);
	}
	return idx;
}

bool OptionsMenu_openForRow(Entry* entry) {
	ContextMenuItem items[CONTEXTMENU_MAX_ITEMS];
	int idx = optionsMenuItems(entry, &items);
	if (idx == 0)
		return false;
	OptionsMenu_closed(); // a list menu never acts on a stale Home target
	ContextMenu_open(items, idx);
	return true;
}

void OptionsMenu_openForHome(Entry* entry) {
	ContextMenuItem items[CONTEXTMENU_MAX_ITEMS];
	int idx = optionsMenuItems(entry, &items);
	if (idx == 0)
		return;
	OptionsMenu_closed();
	if (!entry) { // nothing focused ("Pick a game"): THIS PAGE only, as an empty list's menu
		ContextMenu_open(items, idx);
		return;
	}
	ctx_target = Entry_newNamed(entry->path, entry->type, entry->name);
	if (!ctx_target)
		return; // out of memory: no menu
	if (entry->unique)
		ctx_target->unique = strdup(entry->unique);
	ContextMenu_open(items, idx);
}
