// The game list screen's input: the tabs, the row moves, the letter jumps, opening and closing lists, the Layout
// panel's shortcuts and simple mode's Settings PIN.

#include "gamelist_internal.h"

#include "gamelist.h"

#include "api.h"
#include "config.h"
#include "defines.h"
#include "ui_contextmenu.h"
#include "ui_pindialog.h"
#include "utils.h"

#include "gameswitcher.h"
#include "imgloader.h"
#include "artfetch.h"
#include "gameactions.h"
#include "gameentry.h"
#include "optionsmenu.h"
#include "gridview.h"
#include "minview.h"
#include "rowview.h"
#include "home.h"
#include "launcher.h"
#include "list_window.h"
#include "layoutpanel.h"
#include "trigger_jump.h"
#include "menutabs.h"
#include "search.h"
#include "types.h"

#include <stdio.h>
#include <string.h>

// Simple mode: launching Settings requires the parent PIN (when one is set).
// Re-prompts on a wrong PIN, B cancels. Returns true when launch may proceed.
bool GameList_settingsPinAllows(Entry* entry) {
	if (!gl_simple_mode || !entry || entry->type != ENTRY_PAK)
		return true;

	char settings_path[MAX_PATH];
	snprintf(settings_path, sizeof(settings_path), "%s/Tools/Settings.pak", PAKS_PATH); // as getSimpleTools lists it
	if (!exists(settings_path))
		snprintf(settings_path, sizeof(settings_path), "%s/Settings.pak", TOOLS_PATH);
	if (!exactMatch(entry->path, settings_path))
		return true;

	char pin[PINDIALOG_PIN_LEN + 1];
	if (!SimpleMode_readPin(pin))
		return true; // legacy flag file without a PIN: ungated

	bool allowed = false;
	const char* error = NULL;
	GFX_clearLayers(LAYER_ALL);
	while (!allowed) {
		char entered[PINDIALOG_PIN_LEN + 1];
		bool confirmed = UI_pinModal(screen, "Enter Settings PIN", error, entered, NULL, false, false);
		if (!confirmed)
			break;
		if (strcmp(entered, pin) == 0)
			allowed = true;
		else
			error = "Wrong PIN. Try again."; // re-init also resets digits to 0
	}
	GFX_clearLayers(LAYER_ALL);
	return allowed;
}

// The Layout panel's page for the screen shown: Home, a main-menu tab's root (or that tab's list pushed over another),
// else a game list (the Games tab, a console's or a collection's games and its plain folders, Search, Recents).
static LPPage layoutPanelPage(void) {
	switch (lookCategory()) {
	case MENU_TAB_CAT_HOME:
		return LP_PAGE_HOME;
	case MENU_CAT_CONSOLES:
		return LP_PAGE_CONSOLES;
	case MENU_CAT_COLLECTIONS:
		return LP_PAGE_COLLECTIONS;
	case MENU_CAT_TOOLS:
		return LP_PAGE_TOOLS;
	default:
		return LP_PAGE_GAMELISTS;
	}
}

void GameList_openLayoutPanel(void) {
	LayoutPanel_open(layoutPanelPage());
}

// readyResume for the list's selected row, skipped when nothing changed since this list's last probe: the
// render pass asks on every dirty frame, and each async completion (thumbnail, GameInfo, CollCount, HomeArt,
// HomeStats, status bar) dirties one, while the probe stats the card several times (save slot, .m3u,
// preview/box art). Keyed on (Directory serial, selected row, tab generation, entry path) plus
// readyResumeCount(), so a probe by anything else (Search, the switcher, Home, a context action) since
// makes the next call probe again. Home keeps its own per-focus probe (home.c readyFocus).
static void readySelectedResume(Entry* entry) {
	static unsigned last_list, last_gen, last_count;
	static int last_selected = -1;
	static char last_path[MAX_PATH];
	if (!entry)
		return;
	if (last_selected == top->selected && last_list == top->serial && last_gen == MenuTabs_generation() &&
		last_count == readyResumeCount() && strcmp(last_path, entry->path) == 0)
		return;
	readyResume(entry);
	last_list = top->serial;
	last_gen = MenuTabs_generation();
	last_selected = top->selected;
	last_count = readyResumeCount();
	snprintf(last_path, sizeof(last_path), "%s", entry->path);
}

// After the root tab changed: reset what belonged to the old one.
static void tabChanged(GameListResult* result, bool* dirty) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	ScrollText_clear(&list_scroll);
	result->folderbgchanged = true;
	*dirty = true;
	// an empty tab clears the previous tab's resume state
	readyResume(top->entries->count > 0 ? top->entries->items[top->selected] : NULL);
}

// L1/R1 (and LEFT/RIGHT) at the root: step the tab and reset what belonged to the old one.
static void switchTab(int delta, GameListResult* result, bool* dirty) {
	if (MenuTabs_step(delta))
		tabChanged(result, dirty);
}

// Home's edge moves and "Pick a game". The caller (GameList_handleInput) sees the tab generation
// change and requests the background refresh itself.
void GameList_switchTab(int delta, bool* dirty) {
	GameListResult ignored = {0};
	switchTab(delta, &ignored, dirty);
}

void GameList_openTab(MenuTabId id, bool* dirty) {
	if (!MenuTabs_isVisible(id) || stack->count != 1)
		return;
	GameListResult ignored = {0};
	MenuTabs_openRoot(id);
	tabChanged(&ignored, dirty);
}

void GameList_openOrPushTab(MenuTabId id, bool* dirty) {
	if (MenuTabs_isVisible(id)) {
		GameList_openTab(id, dirty);
		return;
	}
	if (stack->count != 1 || !MenuTabs_pushable(id))
		return;
	pushTabOverTab(id, NULL); // as THIS PAGE's item for the hidden tab: B comes back to the tab under it
	bool has_row = top->entries->count > 0 && top->selected >= 0 && top->selected < top->entries->count;
	readyResume(has_row ? top->entries->items[top->selected] : NULL);
	*dirty = true;
}

// A on the selection: opens it (a folder slides in, a game starts). A game with a save state resumes it while
// Settings > System > A resumes is on (as Home's A), else starts fresh (the save left as it is; X still resumes).
static void openSelected(GameListResult* result, bool* dirty) {
	Entry* entry = top->entries->items[top->selected];
	if (GameList_settingsPinAllows(entry)) {
		// snapshot before Entry_open: its directory fall-through can rebuild
		// the stack and free entry
		bool was_dir = entry->type == ENTRY_DIR;
		readyResume(entry); // this row's own probe (a plain folder or a tool never can_resume)
		resume.should_resume = CFG_getAResumes() && resume.can_resume;
		Entry_open(entry);
		resume.should_resume = false; // openRom consumed it; nothing launched (a folder opened) must not leave it set
		if (was_dir && !startgame) {
			result->animdir = SLIDE_LEFT;
		}
	}
	*dirty = true;

	if (top->entries->count > 0)
		readyResume(top->entries->items[top->selected]);
}

// L1/R1 at the root, a fresh press: -1 / +1 to step the tab, else 0. Not while the other shoulder is held (both together
// are a combo) or while the press belongs to a setting indicator (PWR_ignoreSettingInput).
static int shoulderTabDelta(IndicatorType show_setting) {
	if (!PAD_justPressed(BTN_L1) && !PAD_justPressed(BTN_R1))
		return 0;
	bool l1 = PAD_justPressed(BTN_L1);
	if (PAD_isPressed(l1 ? BTN_R1 : BTN_L1) || PWR_ignoreSettingInput(l1 ? BTN_L1 : BTN_R1, show_setting))
		return 0;
	return l1 ? -1 : 1;
}

// L1/R1's letter jump in a pushed list, pressed or repeating: -1 / +1, else 0. Not while the other shoulder is held
// (both together are a combo) or while the press belongs to a setting indicator (PWR_ignoreSettingInput).
static int shoulderLetterDelta(IndicatorType show_setting) {
	if (PAD_justRepeated(BTN_L1) && !PAD_isPressed(BTN_R1) && !PWR_ignoreSettingInput(BTN_L1, show_setting))
		return -1;
	if (PAD_justRepeated(BTN_R1) && !PAD_isPressed(BTN_L1) && !PWR_ignoreSettingInput(BTN_R1, show_setting))
		return 1;
	return 0;
}

// L2/R2's letter jump, stepped once a frame at the top of GameList_handleInput (whatever returns early below, as the
// tap trackers): a tap jumps on its release, a hold on the pad's repeat timing, and never once the other trigger
// joins in (L2 + R2 is the screenshot combo; trigger_jump.h).
static TriggerJump trigger_jump;
static int trigger_letter; // this frame's L2/R2 jump: -1 / +1, else 0

// This frame's MENU, SELECT and START taps, read once at the top of GameList_handleInput: a tap tracker sees the press
// only on its justPressed frame, so one skipped by a view that returns early (Home, Grid, a row) would lose the tap.
static bool tap_menu, tap_select, tap_start;

// B: close the list (back to its parent, or the root tab in its layout). The page slides right unless a Backdrop
// game list is involved (nextui.c drops the slide: its picture fades from and to black instead).
static void leaveList(GameListResult* result, bool* dirty) {
	closeDirectory();
	result->animdir = SLIDE_RIGHT;
	*dirty = true;
	if (top->entries->count > 0)
		readyResume(top->entries->items[top->selected]);
}

// SELECT + LEFT / RIGHT: the page's layout one step back or
// on, wrapping, with its name in a short notice (LayoutPanel_stepLayout: Home's layouts on Home, the game lists' on
// the Games tab and every game list, Consoles / Collections / Tools their own). While SELECT is held LEFT / RIGHT are
// the combo's alone: a key pressed into it stays the combo's, its repeats swallowed, until it is let go, so it moves no
// selection and switches no tab. The SELECT is then no tap (PAD_tappedSelect), so it opens no Game Switcher. Not in
// Simple mode, whose options menu offers no Layout either. True when it took this frame.
static int combo_keys; // BTN_LEFT / BTN_RIGHT pressed into a SELECT hold and not let go since

static bool selectLayoutCombo(bool* dirty) {
	combo_keys &= PAD_isPressed(BTN_LEFT | BTN_RIGHT); // a key let go is the page's again
	if (gl_simple_mode)
		return false;
	int dir = PAD_justPressed(BTN_LEFT) ? -1 : PAD_justPressed(BTN_RIGHT) ? 1
																		  : 0;
	if (dir && PAD_isPressed(BTN_SELECT)) {
		combo_keys |= dir < 0 ? BTN_LEFT : BTN_RIGHT;
		LayoutPanel_stepLayout(layoutPanelPage(), dir);
		*dirty = true;
		return true;
	}
	return ((combo_keys & BTN_LEFT) && PAD_justRepeated(BTN_LEFT)) ||
		   ((combo_keys & BTN_RIGHT) && PAD_justRepeated(BTN_RIGHT));
}

GameListResult GameList_handleInput(unsigned long now, int currentScreen,
									IndicatorType show_setting, bool* dirty) {
	GameListResult result = {
		.screen = currentScreen,
		.animdir = ANIM_NONE,
		.folderbgchanged = false,
	};

	// every frame, whatever returns early below (each tracker ticked once: a tap is spent here, not misread later)
	tap_menu = PAD_tappedMenu(now);
	tap_select = PAD_tappedSelect(now);
	tap_start = PAD_tappedStart(now);
	// pressed, or pressed since the last poll: a press and release inside one (idle, 100 ms) frame still counts as a
	// hold this step, its tap jumping on the next
	trigger_letter =
		TriggerJump_step(&trigger_jump, PAD_isPressed(BTN_L2) || PAD_justPressed(BTN_L2),
						 PAD_isPressed(BTN_R2) || PAD_justPressed(BTN_R2), now, PAD_REPEAT_DELAY, PAD_REPEAT_INTERVAL);
	ArtFetch_poll(now, dirty); // a cancelled fetch's art may have landed since

	// the Layout panel takes every key while it is open (the tap trackers ticked above, so a tap it took is spent)
	if (LayoutPanel_isOpen()) {
		PAD_longPressedMenu(now);
		LayoutPanel_handleInput(dirty);
		return result;
	}

	// B's fade out of a Backdrop game list (RowView_beginExit) takes no input while it runs. When its time is up the
	// list closes; a key pressed during it closes the list at once and is then handled below, on the screen B
	// returned to (the tab in its layout, or the parent list): pressed once, handled once.
	if (RowView_exiting()) {
		if (!RowView_exitStep(PAD_anyJustPressed())) {
			// the tap trackers ticked above; the long-press one keeps seeing the edges too (as nextui.c does under the
			// context menu): a MENU held into the fade and released during it is spent here, not misread later
			PAD_longPressedMenu(now);
			return result;
		}
		leaveList(&result, dirty);
	}

	// SELECT + LEFT / RIGHT before any view takes the D-pad (Home, Grid, Carousel / Backdrop, Minimal, the List)
	if (selectLayoutCombo(dirty))
		return result;

	// Home owns the D-pad, A, X and MENU (Y is its netplay launch, below); SELECT, START, the F keys and L1/R1 fall
	// through to the root's handlers below, and the list's own row actions (X, Y, A, the row moves) stay off.
	bool home = Home_active();
	if (home) {
		unsigned gen = MenuTabs_generation();
		if (Home_handleInput(now, dirty)) {
			if (MenuTabs_generation() != gen)
				result.folderbgchanged = true; // an edge move or "Pick a game" opened another tab
			else if (stack->count > 1 && !startgame)
				result.animdir = SLIDE_LEFT; // a pinned plain folder opened (as the list's A does)
			return result;
		}
		// Y on a pinned game or the Continue card launches it with netplay, as the list's Y does
		if (PAD_justReleased(BTN_Y) && !PAD_isPressed(BTN_L2) && !PAD_isPressed(BTN_R2)) {
			GameActions_netplay(Home_focusedEntry(), true);
			*dirty = true;
			return result;
		}
	}

	// Grid owns the D-pad only; every other button falls through to the list's own handlers below
	if (!home && GridView_active()) {
		bool switched = false;
		int was = top->selected;
		if (GridView_handleInput(now, dirty, &switched)) {
			if (switched)
				result.folderbgchanged = true; // switchTab already reset the resume state for the new tab
			else if (top->selected != was && top->entries->count > 0)
				readySelectedResume(top->entries->items[top->selected]);
			return result;
		}
	}

	// Carousel and Backdrop own the D-pad the same way (UP/DOWN swallowed: the row has no rows)
	if (!home && RowView_active()) {
		unsigned gen = MenuTabs_generation();
		int was = top->selected;
		if (RowView_handleInput(now, dirty)) {
			if (MenuTabs_generation() != gen)
				result.folderbgchanged = true; // switchTab already reset the resume state for the new tab
			else if (top->selected != was && top->entries->count > 0)
				readySelectedResume(top->entries->items[top->selected]);
			return result;
		}
	}

	// Minimal owns UP/DOWN and A (its open band first); LEFT/RIGHT and the shoulders fall through, as the List's
	if (!home && MinView_active()) {
		int was = top->selected;
		MinViewInput r = MinView_handleInput(now, dirty);
		if (r == MINVIEW_OPEN && top->entries->count > 0) {
			int depth = stack->count;
			openSelected(&result, dirty);
			// a folder opened into another Minimal list: its name flies into the title instead of the slide
			if (MinView_afterOpen(!startgame && stack->count > depth))
				result.animdir = ANIM_NONE;
			return result;
		}
		if (r == MINVIEW_HANDLED) {
			if (top->selected != was && top->entries->count > 0)
				readySelectedResume(top->entries->items[top->selected]);
			return result;
		}
	}

	int selected = top->selected;
	int total = home ? 0 : top->entries->count;
	int row_count = GameList_rowCount();

	if (!home && tap_menu && !ContextMenu_isOpen()) {
		// the options menu for the selected row (none on an empty page: the page's own rows)
		if (OptionsMenu_openForRow(total > 0 ? top->entries->items[selected] : NULL))
			*dirty = true;
		return result;
	} else if (tap_select) {
		result.screen = SCREEN_GAMESWITCHER;
		GameSwitcher_resetSelection();
		result.animdir = SLIDE_UP;
		*dirty = true;
		GFX_clearLayers(LAYER_SCROLLTEXT);
		ScrollText_clear(&list_scroll);
		return result;
	} else if (HAS_FN_KEYS && !gl_simple_mode &&
			   (PAD_justPressed(BTN_FN1) || PAD_justPressed(BTN_FN2))) {
		// F1/F2 tool shortcuts (Brick family): launch the assigned tool pak
		// from anywhere in normal browsing. Unassigned key or a tool that got
		// uninstalled since it was assigned = no-op.
		const char* rel = PAD_justPressed(BTN_FN1) ? CFG_getFn1Tool() : CFG_getFn2Tool();
		if (rel[0]) {
			char pak_path[MAX_PATH];
			char launch_path[MAX_PATH];
			snprintf(pak_path, sizeof(pak_path), "%s%s", SDCARD_PATH, rel);
			snprintf(launch_path, sizeof(launch_path), "%s/launch.sh", pak_path);
			if (exists(launch_path)) {
				startgame = true;
				openPakInPlace(pak_path);
			}
		}
		return result;
	} else if (stack->count == 1 && (PAD_justPressed(BTN_LEFT) || PAD_justPressed(BTN_RIGHT))) {
		// Root, List style: LEFT/RIGHT switch tabs like L1/R1 (fresh press only, so holding doesn't cycle)
		switchTab(PAD_justPressed(BTN_LEFT) ? -1 : 1, &result, dirty);
		return result;
	} else if (total > 0) {
		// one row; a held key stops at the edge, a fresh press wraps
		if (PAD_justRepeated(BTN_UP))
			ListWindow_step(total, row_count, -1, PAD_justPressed(BTN_UP), &selected, &top->start, &top->end);
		else if (PAD_justRepeated(BTN_DOWN))
			ListWindow_step(total, row_count, 1, PAD_justPressed(BTN_DOWN), &selected, &top->start, &top->end);
		// page jump in game lists only (the root's LEFT/RIGHT switch tabs above; a held one does nothing)
		if (stack->count > 1 && PAD_justRepeated(BTN_LEFT))
			ListWindow_page(total, row_count, -1, &selected, &top->start, &top->end);
		else if (stack->count > 1 && PAD_justRepeated(BTN_RIGHT))
			ListWindow_page(total, row_count, 1, &selected, &top->start, &top->end);
	}

	// L1/R1 at the root switch tabs (no repeat); in lists they jump by letter
	int shoulder = stack->count == 1 ? shoulderTabDelta(show_setting) : 0;
	if (shoulder) {
		switchTab(shoulder, &result, dirty);
		return result;
	}

	// L2/R2 jump by letter in every list, the main menu's roots too; L1/R1 as well in a pushed list
	int letter = trigger_letter;
	if (!letter && stack->count > 1)
		letter = shoulderLetterDelta(show_setting);
	if (letter && total > 0) {
		// the previous or next letter's first row (a list built without groups, a collection's games in file order or
		// Recents, has none: no jump)
		int i = ((Entry*)top->entries->items[selected])->alpha + letter;
		if (i >= 0 && i < top->alphas.count) {
			selected = top->alphas.items[i];
			if (total > row_count)
				ListWindow_selectAtTop(total, row_count, selected, &top->start, &top->end);
		}
	}

	if (selected != top->selected) {
		top->selected = selected;
		*dirty = true;
	}

	Entry* entry = total > 0 ? top->entries->items[top->selected] : NULL;

	if (*dirty && total > 0)
		readySelectedResume(entry); // once per selection change, not once per dirty frame

	if (total > 0 && resume.can_resume && PAD_justReleased(BTN_RESUME) &&
		!PAD_isPressed(BTN_L2) && !PAD_isPressed(BTN_R2)) {
		resume.should_resume = true;
		Entry_open(entry);
		resume.should_resume = false; // as openSelected: never left set when nothing launched
		*dirty = true;
	}
	// Y launches netplay-capable ROMs with netplay (works at root for
	// pinned games too: START opens search at root)
	else if (total > 0 && PAD_justReleased(BTN_Y) && !PAD_isPressed(BTN_L2) &&
			 !PAD_isPressed(BTN_R2) && GameEntry_netplayCapable(entry)) {
		GameActions_netplay(entry, false);
		*dirty = true;
	}
	// START to search at root (pin/unpin lives in the context menu): the results slide in as a game list.
	// Use a tap, not a raw release: holding START + volume is the color-temp
	// combo (BTN_MOD_COLORTEMP), and that release must not open search.
	else if (stack->count == 1 && tap_start) {
		if (Search_open()) {
			result.animdir = SLIDE_LEFT;
			result.folderbgchanged = true;
			GFX_clearLayers(LAYER_SCROLLTEXT);
			ScrollText_clear(&list_scroll);
			if (top->entries->count > 0)
				readyResume(top->entries->items[top->selected]);
		}
		*dirty = true;
		return result;
	}
	// START in the results closes them again, as B
	else if (tap_start && searchShown()) {
		leaveList(&result, dirty);
		return result;
	} else if (total > 0 && PAD_justPressed(BTN_A)) {
		openSelected(&result, dirty);
	} else if (PAD_justPressed(BTN_B) && stack->count > 1) {
		*dirty = true;
		if (MinView_active() && !searchShown()) { // back into a Minimal list: the title drops into its row
			// instead of the slide (Search's title has no row to drop into)
			MinView_beforeBack();
			leaveList(&result, dirty);
			if (MinView_afterBack())
				result.animdir = ANIM_NONE;
		} else if (!RowView_beginExit()) // a Backdrop list with a picture closes when its fade-out ends
			leaveList(&result, dirty);
	}

	return result;
}
