/*
 * options.elf — pre-launch emulator options editor and emulator picker.
 *
 * Five modes, one binary (the CLI shape Tasks 4/5 script against):
 *
 *   options.elf --json J --ini I --game NAME
 *       Global mode. Edits the device-wide emulator config (flycast's
 *       emu.cfg) in place, exactly like the in-game overlay's Options screen.
 *
 *   options.elf --json J --ini I --override O --game NAME
 *       Per-game mode. The INI is read for the baseline only; edits land in a
 *       minimal per-game override file that carries just the diff (see
 *       opts_override.h). Rows that differ from the global value are marked
 *       with a leading "* ".
 *
 *   options.elf --json J --minarch-dir D [--minarch-game NAME]
 *               [--minarch-system P] [--minarch-default P] --game NAME
 *       Minarch mode. Edits minarch's layered flat cfg files (see
 *       opts_minarch.h): global edits land in D/minarch[-$DEVICE].cfg,
 *       --minarch-game switches to the full-snapshot per-game file. Mutually
 *       exclusive with --ini/--override.
 *
 *   options.elf --launch --json J --ini I --override O --game NAME
 *       Launch mode. Per-game mode's storage on one flat page: every item of
 *       every visible section, then a "Launch" row and "Reset to Global".
 *       Saves on the way out either way; exits 3 when the user picked Launch
 *       (the caller then starts the game), 0 on B. Needs --override; exclusive
 *       with --pick/--minarch-dir. A pak's launch_options.sh drives it.
 *
 *   options.elf --pick --entry NAME PATH [--entry NAME PATH ...]
 *       Emulator picker. Prints the chosen PATH on stdout and nothing else,
 *       exit 0; exit 1 when the user backs out.
 *
 * Exit codes: 0 save-and-exit (or a picked entry), 1 picker cancelled / config
 * could not be loaded, 2 usage error, 3 launch mode's Launch row (after saving).
 */

#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h> // strcasecmp, for the picker's alphabetical sort
#include <unistd.h>

#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "emu_overlay_cfg.h"
#include "opts_launch.h"
#include "opts_minarch.h"
#include "opts_override.h"
#include "opts_rows.h"
#include "settings_menu.h"		 // the Settings app's rows and page engine (../settings)
#include "settings_rows_model.h" // the description rules (SR_descRedundant, SR_descFirstSentence)
#include "display_helper.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_splash.h"
#include "ui_quitrequest.h"

// --entry pairs accepted in picker mode; extras are reported and dropped.
// A card carrying every minarch EXTRAS pak plus DC/N64 plus the 7 BASE paks
// offers 39 entries (seen in the field 2026-07-31 — the BASE paks, appended
// last by Emulator Settings.pak, were all silently dropped at 32), so the
// cap needs real headroom above the worst known card.
#define MAX_PICK_ENTRIES 64
// A row's name: an item's "* " + label (the Settings rows cut a long one to fit)
#define ROW_TEXT_MAX 256
// How long a terminal message stays up before the process moves on (ms).
#define OPTS_MESSAGE_MS 2000

// EmuOvlConfig is ~2 MB at this binary's raised limits (32 sections x 64
// items x a ~1 KB item — see the Makefile's -DEMU_OVL_MAX_* line; value
// lists live on the heap, sized to actual content) and the two state
// structs another ~20 KB. None of that belongs on any stack, and as BSS it
// costs nothing until touched: zero-fill pages are only committed on write,
// and this is a standalone process that lives for one edit session and
// exits.
static EmuOvlConfig cfg;
static OptsOverrideState st;
static OptsMinarchState mst;

static SDL_Surface* screen = NULL;

//////////////////////////////////
// Screens: the Settings app's rows and page engine (settings_menu), as Settings, Artwork Manager and
// RetroAchievements draw them
//////////////////////////////////

// Runs the engine on `root` until B on it, MENU + SELECT, or *stop. `back`: B's hint on the first page. `frame`, when
// set, runs after each frame's input (the rows' values to the schema and back); true asks for a redraw.
static void run_pages(SettingsPage* root, const char* back, const char* quit_prompt, bool (*frame)(void),
					  const bool* stop) {
	settings_menu_init();
	settings_menu_set_root_back(back);
	settings_menu_push(root);
	if (frame)
		frame();

	bool done = false, dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!done) {
		GFX_startFrame();
		PAD_poll();
		bool req_quit = false;
		UI_handleQuitRequest(screen, &req_quit, &dirty, quit_prompt, NULL); // MENU + SELECT, as the other tools
		if (req_quit)
			break;
		bool quit = false;
		settings_menu_handle_input(&quit, &dirty); // B on the first page: quit
		if (frame && frame())
			dirty = true;
		if (quit || (stop && *stop))
			done = true;
		SDL_Surface* ns = DisplayHelper_getReinitScreen(); // tg5050: a modal may have re-created the display
		if (ns) {
			screen = ns;
			dirty = true;
		}
		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty && !done) {
			GFX_clear(screen);
			settings_menu_render(screen, show_setting);
			GFX_flip(screen);
			dirty = false;
		} else
			GFX_sync();
	}
	while (settings_menu_current()) // B or a stop may leave pages pushed: the next run starts clean
		settings_menu_pop();
}

//////////////////////////////////
// Picker
//////////////////////////////////

/*
 * stdout is the picker's return channel, so it has to stay clean. GFX_init,
 * InitSettings and the platform layer all log with plain printf, and the
 * picker's caller (Emulator Settings.pak) reads this process's stdout — park the real stdout on a
 * spare descriptor and point fd 1 at stderr until there is an answer to print.
 * Returns the saved descriptor, or -1 when the redirect could not be set up
 * (in which case nothing was changed and no restore is needed).
 *
 * FD_CLOEXEC on the saved descriptor is not hygiene, it is the fix for a hang.
 * The caller captures us in a command substitution
 * (Emulator Settings.pak/launch.sh: CHOSEN="$(options.elf --pick ...)"), so
 * `saved` is the write end of that pipe, and the shell's read only returns at
 * EOF — i.e. when every copy of the write end is closed. On tg5050,
 * InitSettings() below calls SetRawFanSpeed(-2), which runs
 * system("…/fancontrol normal &") (tg5050/libmsettings/msettings.c, SetRawFanSpeed).
 * That trailing & leaves a daemon alive after we exit, and without CLOEXEC it
 * inherits `saved` and holds the pipe open forever: the picker exits 0, the
 * chosen path is printed, and Tools -> Emulator Settings still hangs on a black
 * screen waiting for EOF. tg5040 ships no fan daemon, which is the only reason
 * it ever worked there. Set it the moment the dup succeeds, so no exec between
 * here and stdout_restore can leak it, whatever a platform decides to spawn.
 *
 * fd 1 and fd 2 are inherited by those children too, and are deliberately left
 * alone: launch.sh points stderr at a log file, so a daemon holding it open
 * blocks nothing. Only a pipe end can stall the capture.
 */
static int stdout_park(void) {
	int saved = dup(STDOUT_FILENO);
	if (saved < 0)
		return -1;
	fcntl(saved, F_SETFD, FD_CLOEXEC);
	if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0) {
		close(saved);
		return -1;
	}
	return saved;
}

static void stdout_restore(int saved) {
	if (saved < 0)
		return;
	fflush(stdout);
	dup2(saved, STDOUT_FILENO);
	close(saved);
}

// The picker's page and its answer, for picker_choose (an on_press takes no arguments)
static SettingsPage* picker_page;
static int* picker_chosen;
static bool* picker_picked;
static void picker_choose(void) {
	*picker_chosen = picker_page->selected; // every row shows: the visible index is the entry's
	*picker_picked = true;
}

// Returns 0 with *out_path pointing into argv when an entry was chosen,
// 1 when the user backed out, 2 when there was nothing to pick.
static int run_picker(int argc, char** argv, const char** out_path) {
	const char* names[MAX_PICK_ENTRIES];
	const char* paths[MAX_PICK_ENTRIES];
	int count = 0;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--entry") != 0 || i + 2 >= argc)
			continue;
		if (count < MAX_PICK_ENTRIES) {
			names[count] = argv[i + 1];
			paths[count] = argv[i + 2];
			count++;
		} else {
			fprintf(stderr, "options: ignoring --entry '%s' (max %d)\n", argv[i + 1], MAX_PICK_ENTRIES);
		}
		i += 2;
	}

	// main rejects this before GFX_init; kept so the loop below can never run
	// with an empty list (PAD_navigateMenu would divide the cursor by nothing).
	if (count == 0)
		return 2;

	// Alphabetical, case-insensitive. Entries arrive in the caller's glob
	// order — SD paks first, then BASE paks appended by Emulator
	// Settings.pak — which puts "Game Boy Advance" after "Virtual Boy";
	// sorting here keeps every caller consistent without shell-side gymnastics.
	for (int i = 1; i < count; i++) {
		const char* n = names[i];
		const char* p = paths[i];
		int j = i - 1;
		while (j >= 0 && strcasecmp(names[j], n) > 0) {
			names[j + 1] = names[j];
			paths[j + 1] = paths[j];
			j--;
		}
		names[j + 1] = n;
		paths[j + 1] = p;
	}

	// a page of the emulators, A opens one (the tool's first level: B exits)
	static SettingsPage page;
	static SettingItem items[MAX_PICK_ENTRIES];
	static int chosen;
	static bool picked;
	chosen = -1;
	picked = false;
	for (int i = 0; i < count; i++) {
		items[i] = (SettingItem)ITEM_BUTTON_INIT(names[i], NULL, NULL);
		items[i].on_press = picker_choose;
	}
	memset(&page, 0, sizeof(page));
	page.title = "Emulator Settings";
	page.items = items;
	page.item_count = count;
	page.max_items = count;
	page.dynamic_start = -1;
	page.is_list = 1;
	picker_page = &page;
	picker_chosen = &chosen;
	picker_picked = &picked;
	run_pages(&page, "EXIT", "Exit Emulator Settings?", NULL, &picked);
	if (!picked || chosen < 0 || chosen >= count)
		return 1;
	*out_path = paths[chosen];
	return 0;
}

//////////////////////////////////
// Editing
//////////////////////////////////

static bool minarch_mode;

// Per-game mode: back to the console value. Global mode: back to the default;
// for minarch that is the pak's tuning, reached by taking the keys out of the
// user's console file rather than writing values over it.
static void reset_section(int s, bool per_game) {
	if (!per_game) {
		if (minarch_mode)
			opts_minarch_reset_section(&cfg, &mst, s);
		else
			emu_ovl_cfg_reset_section_to_defaults(&cfg.sections[s]);
		return;
	}
	for (int i = 0; i < cfg.sections[s].item_count; i++)
		cfg.sections[s].items[i].staged_value = st.global_value[s][i];
}

static void clear_all_overrides(void) {
	for (int s = 0; s < cfg.section_count; s++)
		reset_section(s, true);
}

// Staged items that still differ from the global baseline, i.e. what
// opts_write_override would put in the file.
static int count_overrides(void) {
	int n = 0;
	for (int s = 0; s < cfg.section_count; s++)
		for (int i = 0; i < cfg.sections[s].item_count; i++)
			if (cfg.sections[s].items[i].staged_value != st.global_value[s][i])
				n++;
	return n;
}

// The row's left column: the schema label, with a leading "* " when the row
// overrides the global value.
static void row_label(const EmuOvlItem* item, bool overridden, char* out, int out_size) {
	snprintf(out, out_size, "%s%s", overridden ? "* " : "", item->label);
}

// One option on a row: its choices (built once), the row it is on (NULL when none shows it), the choice the row was
// last given (a press since moves current_idx off it) and the row's name ("* " + label when it overrides).
typedef struct {
	SettingItem* row;
	OptsChoices ch;
	bool ch_built;
	int shown_idx;
	char name[ROW_TEXT_MAX];
	char short_desc[ROW_TEXT_MAX]; // the description's first sentence, under the row when the whole one doesn't fit
} OptsBinding;
static OptsBinding bind[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS];
static bool rows_per_game;

// Puts option (s, i) on `row`: a CYCLE row over its choices (a switch, segments, stepped numbers or a picker as the
// Settings rows decide); a value only when it offers nothing to choose. Its description: none when it only says the
// label again; under the row when it fits, else in the X card with the first sentence under the row.
static void bind_row(SettingItem* row, int s, int i) {
	EmuOvlItem* item = &cfg.sections[s].items[i];
	OptsBinding* b = &bind[s][i];
	if (!b->ch_built) {
		opts_choices(item, &b->ch);
		b->ch_built = true;
	}
	b->row = row;
	b->shown_idx = -1;
	snprintf(b->name, sizeof(b->name), "%s", item->label);
	const char* desc = item->description[0] && !SR_descRedundant(item->label, item->description)
						   ? item->description
						   : NULL;
	SR_descFirstSentence(desc, b->short_desc, sizeof(b->short_desc));
	if (b->ch.count > 0)
		*row = (SettingItem)ITEM_CYCLE_INIT(b->name, desc, b->ch.labels, b->ch.count, b->ch.values, NULL, NULL, NULL);
	else {
		*row = (SettingItem)ITEM_STATIC_INIT(b->name, desc, NULL);
		emu_ovl_cfg_format_value(item, item->staged_value, row->display_text, sizeof(row->display_text));
	}
	row->desc_short = b->short_desc[0] ? b->short_desc : NULL;
}

static void unbind_all(void) {
	for (int s = 0; s < cfg.section_count; s++)
		for (int i = 0; i < cfg.sections[s].item_count; i++)
			bind[s][i].row = NULL;
}

// A row the user changed since the last sync: its value staged. True when any moved.
static bool rows_to_staged(void) {
	bool moved = false;
	for (int s = 0; s < cfg.section_count; s++)
		for (int i = 0; i < cfg.sections[s].item_count; i++) {
			OptsBinding* b = &bind[s][i];
			if (!b->row || b->row->type != ITEM_CYCLE || b->row->current_idx == b->shown_idx)
				continue;
			int k = b->row->current_idx;
			if (k >= 0 && k < b->ch.count && cfg.sections[s].items[i].staged_value != b->ch.values[k]) {
				cfg.sections[s].items[i].staged_value = b->ch.values[k];
				moved = true;
			}
			b->shown_idx = k;
		}
	return moved;
}

// Every row from the staged values: the choice shown and the "* " of an override.
static void staged_to_rows(void) {
	for (int s = 0; s < cfg.section_count; s++)
		for (int i = 0; i < cfg.sections[s].item_count; i++) {
			OptsBinding* b = &bind[s][i];
			if (!b->row)
				continue;
			const EmuOvlItem* item = &cfg.sections[s].items[i];
			row_label(item, rows_per_game && item->staged_value != st.global_value[s][i], b->name, sizeof(b->name));
			if (b->row->type == ITEM_CYCLE) {
				b->shown_idx = opts_choice_index(&b->ch, item->staged_value);
				b->row->current_idx = b->shown_idx;
			}
		}
}

// The editor: the sections (a gated one only while its condition holds) and, per game, Clear all overrides; each
// section a page of its options and its reset row. The schema's options_hint is each page's description.
static SettingsPage ed_root;
static SettingItem ed_root_items[EMU_OVL_MAX_SECTIONS + 1];
static int ed_root_section[EMU_OVL_MAX_SECTIONS + 1]; // the section behind each row, -1 the clear row
static char ed_clear_name[64];
static SettingsPage ed_page[EMU_OVL_MAX_SECTIONS];
static SettingItem ed_items[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS + 1];
static char ed_title[EMU_OVL_MAX_SECTIONS][2 * EMU_OVL_MAX_STR + 4];

static void ed_page_init(SettingsPage* page, const char* title, SettingItem* items, int count) {
	memset(page, 0, sizeof(*page));
	page->title = title;
	page->items = items;
	page->item_count = count;
	page->max_items = count;
	page->dynamic_start = -1;
	page->desc = cfg.options_hint[0] ? cfg.options_hint : NULL;
}

static void ed_refresh(void) {
	staged_to_rows();
	for (int r = 0; r < ed_root.item_count; r++) {
		int s = ed_root_section[r];
		if (s >= 0)
			ed_root_items[r].visible = emu_ovl_cfg_section_visible(&cfg, s) ? 1 : 0;
	}
	snprintf(ed_clear_name, sizeof(ed_clear_name), "Clear all overrides (%d)", count_overrides());
	settings_page_settle(&ed_root); // a section that hid itself: the cursor onto a row still shown
}

static bool ed_frame(void) {
	if (!rows_to_staged())
		return false;
	ed_refresh(); // a plugin choice can show or hide sections; the "* " and the count follow
	return true;
}

// The section page on screen: back to the global value (per game) or the schema's defaults
static void ed_reset_section(void) {
	SettingsPage* p = settings_menu_current();
	if (p < ed_page || p >= ed_page + cfg.section_count)
		return;
	reset_section((int)(p - ed_page), rows_per_game);
	ed_refresh();
}

static void ed_clear_all(void) {
	clear_all_overrides();
	ed_refresh();
}

// Runs until B on the section list. Nothing here touches the SD card: every
// edit moves staged_value only, and the single write happens in save_edits().
static void run_editor(const char* title, bool per_game) {
	rows_per_game = per_game;
	int n = 0;
	for (int s = 0; s < cfg.section_count; s++) {
		EmuOvlSection* sec = &cfg.sections[s];
		int k = 0;
		for (int i = 0; i < sec->item_count; i++)
			bind_row(&ed_items[s][k++], s, i);
		ed_items[s][k] = (SettingItem)ITEM_BUTTON_INIT(per_game ? "Reset to global" : "Reset to default",
													   per_game ? "Every option on this page back to the console's value."
																: "Every option on this page back to its default.",
													   ed_reset_section);
		k++;
		snprintf(ed_title[s], sizeof(ed_title[s]), "%s | %s", title, sec->name);
		ed_page_init(&ed_page[s], ed_title[s], ed_items[s], k);

		ed_root_items[n] = (SettingItem)ITEM_SUBMENU_INIT(sec->name, NULL, &ed_page[s]);
		ed_root_section[n++] = s;
	}
	if (per_game) {
		// the count is this row's feedback: clearing changes no value on this page
		ed_root_items[n] = (SettingItem)ITEM_BUTTON_INIT(ed_clear_name, "Every option of this game back to the "
																		"console's value.",
														 ed_clear_all);
		ed_root_section[n++] = -1;
	}
	ed_page_init(&ed_root, title, ed_root_items, n);
	ed_root.desc = NULL;
	ed_refresh();
	run_pages(&ed_root, "BACK", "Exit Emulator Settings?", ed_frame, NULL); // B: back to the emulator list
	rows_to_staged();
	unbind_all();
}

// Launch page: every item of every visible section (per game, so the "* " marker is on), then Launch and Reset to
// global. Re-collected when an edit flips a visible_when gate.
#define LAUNCH_MAX_ITEMS (EMU_OVL_MAX_ITEMS - 1)
static int launch_sec[LAUNCH_MAX_ITEMS];
static int launch_item[LAUNCH_MAX_ITEMS];
static int launch_count = 0;
static SettingsPage launch_page;
static SettingItem launch_items[LAUNCH_MAX_ITEMS + 2];
static bool launch_chosen;

static void launch_choose(void) {
	launch_chosen = true;
}

static void launch_build(void);

static void launch_reset(void) {
	// every collected item belongs to a visible section and every item of a visible section is collected, so this
	// reverts exactly the rows on screen
	for (int s = 0; s < cfg.section_count; s++)
		if (emu_ovl_cfg_section_visible(&cfg, s))
			reset_section(s, true);
	launch_build(); // the revert can close a gate and drop rows: the cursor stays on Reset
	launch_page.selected = launch_page.item_count - 1;
}

static void launch_build(void) {
	// the row the cursor is on, to find again after the rows change
	int sel = launch_page.selected, sel_s = -1, sel_i = -1;
	if (launch_page.items && sel >= 0 && sel < launch_count) {
		sel_s = launch_sec[sel];
		sel_i = launch_item[sel];
	}
	unbind_all();
	launch_count = opts_launch_collect(&cfg, launch_sec, launch_item, LAUNCH_MAX_ITEMS);
	int n = 0;
	for (int r = 0; r < launch_count; r++)
		bind_row(&launch_items[n++], launch_sec[r], launch_item[r]);
	launch_items[n++] = (SettingItem)ITEM_BUTTON_INIT("Launch", "Start the game with these options.", launch_choose);
	launch_items[n++] =
		(SettingItem)ITEM_BUTTON_INIT("Reset to global", "Every option back to the console's value.", launch_reset);
	int keep = launch_page.selected;
	launch_page.items = launch_items;
	launch_page.item_count = n;
	launch_page.max_items = n;
	launch_page.selected = keep < n ? keep : n - 1;
	for (int r = 0; r < launch_count; r++)
		if (launch_sec[r] == sel_s && launch_item[r] == sel_i)
			launch_page.selected = r;
	staged_to_rows();
}

static bool launch_frame(void) {
	if (!rows_to_staged())
		return false;
	launch_build();
	return true;
}

// --launch mode: one flat item page, no section list. Like run_editor it
// only moves staged values; main saves on the way out. Returns true when the
// user picked Launch, false on B or MENU+SELECT.
static bool run_launch_page(const char* title) {
	static char page_title[EMU_OVL_MAX_STR + 32];
	snprintf(page_title, sizeof(page_title), "%s | Launch options", title);
	rows_per_game = true;
	launch_chosen = false;
	memset(&launch_page, 0, sizeof(launch_page));
	launch_page.title = page_title;
	launch_page.dynamic_start = -1;
	launch_page.desc = cfg.options_hint[0] ? cfg.options_hint : NULL;
	launch_build();
	launch_page.selected = 0;
	run_pages(&launch_page, "BACK", "Exit Launch Options?", launch_frame, &launch_chosen);
	rows_to_staged();
	unbind_all();
	return launch_chosen;
}

// The one and only write, on the way out. Per cursor move would mean an SD
// card write per D-pad press.
static void save_edits(bool per_game, const char* ini_path, const char* override_path) {
	if (per_game) {
		// Writes the staged-vs-global diff, or unlinks the file when there is
		// none; syncs on its own.
		if (opts_write_override(&cfg, &st, override_path) < 0) {
			fprintf(stderr, "options: failed to write override %s\n", override_path);
			UI_showMessage(screen, "Failed to save - check SD card", OPTS_MESSAGE_MS);
			return;
		}
		opts_commit(&cfg, &st);
		return;
	}

	// Global mode. emu_ovl_cfg_write_ini/has_changes/apply_staged all dispatch
	// on item->dirty, and this editor moves staged_value without setting it
	// (opts_commit does the same flagging for the per-game path), so flag what
	// actually moved first. The call order below is the in-game overlay's on
	// close — flycast.patch's write_config_if_dirty(): has_changes -> write_ini
	// -> apply_staged. The patch's cfgSaveBool/cfgSaveInt step between the last
	// two has no counterpart here: flycast is not running yet, so there is no
	// in-memory cfgdb to keep in sync, and it loads this file on start-up.
	for (int s = 0; s < cfg.section_count; s++) {
		for (int i = 0; i < cfg.sections[s].item_count; i++) {
			EmuOvlItem* item = &cfg.sections[s].items[i];
			if (item->staged_value != item->current_value)
				item->dirty = true;
		}
	}

	if (!emu_ovl_cfg_has_changes(&cfg))
		return;

	if (emu_ovl_cfg_write_ini(&cfg, ini_path) < 0) {
		fprintf(stderr, "options: failed to write ini %s\n", ini_path);
		UI_showMessage(screen, "Failed to save - check SD card", OPTS_MESSAGE_MS);
		return;
	}
	emu_ovl_cfg_apply_staged(&cfg);
	sync();
}

//////////////////////////////////
// main
//////////////////////////////////

int main(int argc, char* argv[]) {
	const char* json_path = NULL;
	const char* ini_path = NULL;
	const char* override_path = NULL;
	const char* game_name = NULL;
	const char* minarch_dir = NULL;
	const char* minarch_game = NULL;
	const char* minarch_system = NULL;
	const char* minarch_default = NULL;
	const char* minarch_preset = NULL;
	const char* minarch_rom = NULL;
	const char* minarch_tag = NULL;
	bool pick = false;
	bool launch_mode = false;
	int entry_count = 0;

	for (int i = 1; i < argc; i++) {
		const char* arg = argv[i];
		bool has_value = (i + 1 < argc);

		if (strcmp(arg, "--pick") == 0) {
			pick = true;
		} else if (strcmp(arg, "--launch") == 0) {
			launch_mode = true;
		} else if (strcmp(arg, "--json") == 0 && has_value) {
			json_path = argv[++i];
		} else if (strcmp(arg, "--ini") == 0 && has_value) {
			ini_path = argv[++i];
		} else if (strcmp(arg, "--override") == 0 && has_value) {
			override_path = argv[++i];
		} else if (strcmp(arg, "--game") == 0 && has_value) {
			game_name = argv[++i];
		} else if (strcmp(arg, "--minarch-dir") == 0 && has_value) {
			minarch_dir = argv[++i];
		} else if (strcmp(arg, "--minarch-game") == 0 && has_value) {
			minarch_game = argv[++i];
		} else if (strcmp(arg, "--minarch-system") == 0 && has_value) {
			minarch_system = argv[++i];
		} else if (strcmp(arg, "--minarch-default") == 0 && has_value) {
			minarch_default = argv[++i];
		} else if (strcmp(arg, "--minarch-preset") == 0 && has_value) {
			minarch_preset = argv[++i];
		} else if (strcmp(arg, "--minarch-rom") == 0 && has_value) {
			minarch_rom = argv[++i];
		} else if (strcmp(arg, "--minarch-tag") == 0 && has_value) {
			minarch_tag = argv[++i];
		} else if (strcmp(arg, "--entry") == 0 && i + 2 < argc) {
			entry_count++;
			i += 2; // run_picker re-walks argv for these
		} else {
			fprintf(stderr, "options: unknown or incomplete argument '%s'\n", arg);
			return 2;
		}
	}

	// The usage checks run before GFX_init: a usage error must not cost the
	// caller a black screen and a video teardown.
	if (launch_mode && (pick || minarch_dir || !override_path)) {
		fprintf(stderr, "options: --launch needs --override and excludes --pick/--minarch-dir\n");
		return 2;
	}
	if (pick && entry_count == 0) {
		fprintf(stderr, "options: --pick needs at least one '--entry NAME PATH'\n");
		return 2;
	}
	if (!pick && minarch_dir && (ini_path || override_path)) {
		fprintf(stderr, "options: --minarch-dir is exclusive with --ini/--override\n");
		return 2;
	}
	if (!pick && !minarch_dir && (!json_path || !ini_path)) {
		fprintf(stderr, "options: --json and --ini are required\n");
		return 2;
	}
	if (!pick && minarch_dir && !json_path) {
		fprintf(stderr, "options: --minarch-dir requires --json\n");
		return 2;
	}

	int saved_stdout = pick ? stdout_park() : -1;

	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, game_name ? game_name : "Emulator Settings");

	PWR_pinToCores(CPU_CORE_EFFICIENCY);
	InitSettings();
	PAD_init();
	PWR_init();

	// This process sits between the launcher and the emulator; a sleep or an
	// auto power-off here would strand the launch script.
	PWR_disableSleep();
	PWR_disableAutosleep();
	PWR_disablePowerOff();

	int exit_code = 0;
	const char* picked_path = NULL;

	if (pick) {
		exit_code = run_picker(argc, argv, &picked_path);
	} else if (minarch_dir) {
		if (emu_ovl_cfg_load(&cfg, json_path) != 0) {
			fprintf(stderr, "options: failed to load schema %s\n", json_path);
			UI_showMessage(screen, "Settings unavailable", OPTS_MESSAGE_MS);
			exit_code = 1;
		} else if (opts_minarch_load_with_preset(&cfg, &mst, &st, minarch_system, minarch_default,
												 minarch_preset, minarch_rom, minarch_tag,
												 minarch_dir, minarch_game) != 0) {
			fprintf(stderr, "options: failed to read minarch config in %s\n", minarch_dir);
			UI_showMessage(screen, "Settings unavailable", OPTS_MESSAGE_MS);
			exit_code = 1;
		} else {
			// opts_minarch_load filled st with the console baseline, so the
			// per-game markers, counts and resets below are the exact same
			// machinery the --override path uses.
			bool per_game = (minarch_game != NULL);
			minarch_mode = true;
			run_editor(game_name ? game_name : "Emulator Settings", per_game);
			if (opts_minarch_save(&cfg, &mst, &st) < 0) {
				fprintf(stderr, "options: failed to save minarch config\n");
				UI_showMessage(screen, "Failed to save - check SD card", OPTS_MESSAGE_MS);
			}
			opts_minarch_free(&mst);
			emu_ovl_cfg_free(&cfg);
		}
	} else if (emu_ovl_cfg_load(&cfg, json_path) != 0) {
		fprintf(stderr, "options: failed to load schema %s\n", json_path);
		UI_showMessage(screen, "Settings unavailable", OPTS_MESSAGE_MS);
		exit_code = 1;
	} else if (emu_ovl_cfg_read_ini(&cfg, ini_path) != 0) {
		fprintf(stderr, "options: failed to read config %s\n", ini_path);
		UI_showMessage(screen, "Settings unavailable", OPTS_MESSAGE_MS);
		exit_code = 1;
	} else {
		bool per_game = (override_path != NULL);

		// Baseline first, then layer the override on top: opts_read_override
		// rewrites current_value, so a snapshot taken after it would record
		// the overridden value as the global one and the diff would come out
		// empty.
		opts_snapshot_globals(&cfg, &st);
		if (per_game)
			opts_read_override(&cfg, &st, override_path);

		if (launch_mode) {
			// Saved on B as well as on Launch; only Launch changes the exit
			// code. A failed save still launches, with the values on disk.
			bool launch = run_launch_page(game_name ? game_name : "Launch Options");
			save_edits(true, ini_path, override_path);
			if (launch)
				exit_code = 3;
		} else {
			run_editor(game_name ? game_name : "Emulator Settings", per_game);
			save_edits(per_game, ini_path, override_path);
		}
		emu_ovl_cfg_free(&cfg);
	}

	PWR_enableSleep();
	PWR_enableAutosleep();

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();

	// After GFX_quit, so nothing the teardown logs can reach the real stdout.
	if (pick) {
		stdout_restore(saved_stdout);
		if (picked_path)
			printf("%s\n", picked_path);
	}

	return exit_code;
}
