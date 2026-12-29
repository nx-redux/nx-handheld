/*
 * extras.elf — the Xtras catalog: browse curated games/tools, install
 * on-device. Entries live in ./catalog/<id>/{meta.txt,install.sh,files/}.
 * Games install into "Roms/Xtra Games (EXTRAS)"; tools into Tools/ - except
 * where an entry's install.sh targets somewhere else entirely (e.g. an
 * emulator pak installed into Emus/), flagged per-entry via meta.txt's done_msg.
 */

#include <pthread.h> // background latest-release check thread
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h> // mkdir (state dir)
#include <unistd.h>

#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "ui_buttonhintbar.h"
#include "ui_confirmdialog.h"
#include "ui_list.h"
#include "ui_listview.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_splash.h"
#include "ui_tabbar.h"
#include "extras_internal.h"

// wrap_text()'s output buffer
#define DESC_LINE_MAX 160
#define DESC_MAX_LINES 16

SDL_Surface* screen = NULL;
char pak_dir[MAX_PATH] = {0};

// --- list screen --------------------------------------------------------

// GAMES/TOOLS tabs (D-pad LEFT/RIGHT). TAB_CATEGORY ties each tab back to AddonEntry.category,
// TAB_LABEL is what gets drawn on the tab strip (UI_renderTabBar).
typedef enum { TAB_GAMES,
			   TAB_TOOLS,
			   TAB_COUNT } AddonTab;
static const char* const TAB_CATEGORY[TAB_COUNT] = {"GAME", "TOOL"};
static const char* const TAB_LABEL[TAB_COUNT] = {"GAMES", "TOOLS"};

// One tab's rows, in display order: every not-installed entry first (own
// group, no header), then installed entries with a newer upstream release
// (the "Update Available" header), then the rest of the installed entries
// (the "Installed" header) - headers are drawn separately by the renderer
// when it reaches each group's start index. Rebuilt on tab switch, after
// any install/uninstall, and when the background latest-check completes, so
// it always reflects current installed/latest state; entries[] itself keeps
// the category+name order of catalog_load's qsort.
typedef struct {
	int indices[MAX_ENTRIES]; // entries[] index for each row, in display order
	int count;				  // total rows in this tab
	int update_start;		  // indices[update_start..installed_start) is the "Update Available" group
	int installed_start;	  // indices[installed_start..count) is the "Installed" group; == count if none installed
} TabRows;

static void build_tab_rows(AddonTab tab, TabRows* rows) {
	rows->count = 0;
	for (int i = 0; i < entry_count; i++)
		if (!strcmp(entries[i].category, TAB_CATEGORY[tab]) && !entries[i].installed[0])
			rows->indices[rows->count++] = i;
	rows->update_start = rows->count;
	for (int i = 0; i < entry_count; i++)
		if (!strcmp(entries[i].category, TAB_CATEGORY[tab]) && entry_update_available(&entries[i]))
			rows->indices[rows->count++] = i;
	rows->installed_start = rows->count;
	for (int i = 0; i < entry_count; i++)
		if (!strcmp(entries[i].category, TAB_CATEGORY[tab]) && entries[i].installed[0] && !entry_update_available(&entries[i]))
			rows->indices[rows->count++] = i;
}

// Shared-ListView row model: the widget's rows are the TabRows
// entries PLUS synthesized section-header rows, interleaved in display
// order:
//   [not-installed...] ["Update Available"] [update...] ["Installed"] [installed...]
// A header only exists when its group is non-empty (update_start ==
// installed_start when nothing is updatable; installed_start == count when
// nothing is current). The widget's `selected` and every ListViewAction
// index are WIDGET-row indices - convert with extras_widget_to_entry /
// extras_entry_to_widget at the A-press and every relocate-after-regroup
// site; headers themselves are never selectable (the widget skips them).
static int extras_h1(const TabRows* r) { // header before the update group?
	return r->update_start < r->installed_start ? 1 : 0;
}
static int extras_h2(const TabRows* r) { // header before the installed group?
	return r->installed_start < r->count ? 1 : 0;
}
static int extras_widget_count(const TabRows* r) {
	return r->count + extras_h1(r) + extras_h2(r);
}
static int extras_h1_pos(const TabRows* r) {
	return r->update_start;
}
static int extras_h2_pos(const TabRows* r) {
	return r->installed_start + extras_h1(r);
}
// widget row -> TabRows entry index (-1 for a header row)
static int extras_widget_to_entry(const TabRows* r, int wi) {
	if (extras_h1(r) && wi == extras_h1_pos(r))
		return -1;
	if (extras_h2(r) && wi == extras_h2_pos(r))
		return -1;
	int ei = wi;
	if (extras_h1(r) && wi > extras_h1_pos(r))
		ei--;
	if (extras_h2(r) && wi > extras_h2_pos(r))
		ei--;
	return ei;
}
// TabRows entry index -> widget row
static int extras_entry_to_widget(const TabRows* r, int ei) {
	int wi = ei;
	if (extras_h1(r) && ei >= r->update_start)
		wi++;
	if (extras_h2(r) && ei >= r->installed_start)
		wi++;
	return wi;
}

typedef struct {
	const TabRows* rows;
} ExtrasListCtx;
static ExtrasListCtx extras_ctx;
static ListView extras_view;

// No name suffixes or badges: the group an entry sits in already says whether
// it is installed or has an update.
static void extras_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)selected;
	const TabRows* r = ((ExtrasListCtx*)ctx)->rows;
	if (extras_h1(r) && i == extras_h1_pos(r)) {
		out->is_header = true;
		out->label = "Update Available";
		return;
	}
	if (extras_h2(r) && i == extras_h2_pos(r)) {
		out->is_header = true;
		out->label = "Installed";
		return;
	}
	AddonEntry* e = &entries[r->indices[extras_widget_to_entry(r, i)]];
	out->label = e->name;
	if (!e->compatible)
		out->annotation = "Not available";
}

// Tab bar/menu bar chrome stays app-drawn (title=NULL keeps the widget out
// of the menu bar); the list band starts where the tab bar ends, passed via
// list_y_override. list_id = TAB_LABEL[active_tab] gives each tab a static
// identity, so a tab switch snaps the glide/marquee inside the widget.
static void render_extras_list(SDL_Surface* screen, AddonTab active_tab, const TabRows* rows) {
	UI_renderMenuBar(screen, "Xtras");
	ListLayout layout = UI_calcListLayout(screen);
	// Function-scope arrays: hint_pairs must outlive the UI_listViewRender
	// call below, so a branch-scoped compound literal would be UB (see
	// ui_listview.h).
	char* hints_full[] = {"LEFT/RIGHT", "TAB", "B", "EXIT", "A", "DETAILS", NULL};
	char* hints_empty[] = {"LEFT/RIGHT", "TAB", "B", "EXIT", NULL};

	extras_ctx.rows = rows;
	extras_view.title = NULL;
	extras_view.font = font.large;
	extras_view.count = extras_widget_count(rows);
	extras_view.get_row = extras_get_row;
	extras_view.ctx = &extras_ctx;
	extras_view.list_id = TAB_LABEL[active_tab];
	extras_view.empty_title = "Nothing here yet";
	extras_view.list_y_override = UI_renderTabBar(screen, &layout, TAB_LABEL, TAB_COUNT, active_tab);
	extras_view.list_anchor_top = true; // the rows right under the tabs (their top margin strip between)
	// On an empty tab the centered empty-state buttons carry the hints and the
	// bottom hint bar is dropped.
	extras_view.empty_btn_pairs = rows->count ? NULL : hints_empty;
	extras_view.hint_pairs = rows->count ? hints_full : NULL;
	UI_listViewRender(&extras_view, screen);
}

static int run_detail(AddonEntry* e); // returns 1 if install state changed

// The widget owns the selection (extras_view.selected): a WIDGET-row index
// scoped to the ACTIVE tab's rows-plus-headers, so every read/write below goes
// through extras_widget_to_entry/extras_entry_to_widget. Switching tabs resets
// it via UI_listViewReset. The ListView's LEFT/RIGHT page-jump is opted out via
// no_lr_paging so one press never both flips the tab and pages the fresh list.
static void run_list(void) {
	AddonTab active_tab = TAB_GAMES;
	TabRows rows;
	build_tab_rows(active_tab, &rows);
	// Wire the provider before the first HandleInput (which runs before the
	// first render this frame) so header-skip probes see real rows.
	extras_ctx.rows = &rows;
	extras_view.get_row = extras_get_row;
	extras_view.ctx = &extras_ctx;
	// D-pad LEFT/RIGHT is claimed for the tab switch below, so the
	// widget's LEFT/RIGHT page-jump must not also fire on the same press.
	// Both tabs are short lists; UP/DOWN wrap covers traversal.
	extras_view.no_lr_paging = true;
	UI_listViewReset(&extras_view, extras_widget_count(&rows), TAB_LABEL[active_tab]);
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_LEFT) || PAD_justPressed(BTN_RIGHT)) {
			active_tab = (active_tab == TAB_GAMES) ? TAB_TOOLS : TAB_GAMES;
			build_tab_rows(active_tab, &rows);
			UI_listViewReset(&extras_view, extras_widget_count(&rows), TAB_LABEL[active_tab]);
			dirty = true;
		}
		// Background latest-check finished: pull the fresh caches into
		// entries[] and regroup - rows may shuffle into/out of the "Update
		// Available" group, so keep the selection at the same (clamped)
		// entry position rather than letting it dangle past the
		// (unchanged-length, but regrouped) list. Reset-then-assign: the
		// widget count may change even when rows.count doesn't (headers
		// appear/disappear with their groups).
		if (latest_check_done) {
			latest_check_done = 0;
			int sel_entry = extras_widget_to_entry(&rows, extras_view.selected);
			// Internal entries keep their catalog version: a .latest cache
			// left from when one was repo-tracked (PortMaster) is stale.
			for (int i = 0; i < entry_count; i++)
				if (!entries[i].version_internal)
					read_latest(&entries[i]);
			build_tab_rows(active_tab, &rows);
			if (sel_entry < 0)
				sel_entry = 0;
			if (sel_entry >= rows.count)
				sel_entry = rows.count ? rows.count - 1 : 0;
			UI_listViewReset(&extras_view, extras_widget_count(&rows), TAB_LABEL[active_tab]);
			if (rows.count)
				extras_view.selected = extras_entry_to_widget(&rows, sel_entry);
			dirty = true;
		}
		ListViewAction act = UI_listViewHandleInput(&extras_view);
		if (act.type == LISTVIEW_BACK)
			break;
		if (act.type == LISTVIEW_ACTIVATED) {
			// act.index is a widget row; ACTIVATED is never a header row.
			AddonEntry* e = &entries[rows.indices[extras_widget_to_entry(&rows, act.index)]];
			// A long entry name's marquee band (LAYER_SCROLLTEXT) must not
			// bleed over the detail screen.
			GFX_clearLayers(LAYER_SCROLLTEXT);
			if (run_detail(e)) {
				// The entry just acted on may move from the not-installed
				// group to Installed (or back) once rows are rebuilt below
				// - re-locate it by id so the selection stays on the same
				// entry instead of landing on whatever unrelated row now
				// occupies the same index in the regrouped list.
				// Reset-then-assign, as everywhere a regroup moves rows.
				char id[64];
				snprintf(id, sizeof(id), "%s", e->id);
				catalog_load();
				build_tab_rows(active_tab, &rows);
				int found = 0;
				for (int i = 0; i < rows.count; i++) {
					if (!strcmp(entries[rows.indices[i]].id, id)) {
						found = i;
						break;
					}
				}
				UI_listViewReset(&extras_view, extras_widget_count(&rows), TAB_LABEL[active_tab]);
				if (rows.count)
					extras_view.selected = extras_entry_to_widget(&rows, found);
			}
			dirty = true;
		}
		if (UI_statusBarChanged())
			dirty = true;
		if (UI_listViewBusy(&extras_view))
			dirty = true;
		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (dirty) {
			GFX_clear(screen);
			render_extras_list(screen, active_tab, &rows);
			GFX_flip(screen);
			dirty = false;
		} else {
			UI_listViewTickIdle(&extras_view);
			GFX_sync();
		}
	}
}

// X on an installed entry: confirm before uninstalling. UI_confirmModal's
// trailing PAD_poll()+PAD_reset() (reset_pad=true) keeps the confirming A or
// cancelling B press from leaking into run_detail's own PAD_justPressed
// checks next frame.
static bool run_confirm_dialog(const char* title, const char* subtitle) {
	return UI_confirmModal(screen, title, subtitle, NULL, false, true);
}

// --- detail screen ----------------------------------------------------

// Pixel-measured word-wrap for the description block below: each candidate
// line is measured with the real TTF font (TTF_SizeUTF8), never a fixed
// character count, because the two device widths (1024 tg5040 / 1280
// tg5050) fit a different number of glyphs at the same point size. A word
// wider than max_width all by itself is hard-broken character by character
// instead of being left to overflow the screen edge.
//
// Not gfx_text.c's GFX_wrapText/GFX_blitWrappedText: neither hard-breaks an
// over-width word, and blitWrappedText only center-aligns - this page is
// left-aligned under the title/metadata lines above it.
//
// Returns the number of lines written to `lines` (0 for an empty desc). If
// there's more text than max_lines holds, the last line is shortened and
// "..." appended so the truncation stays legible and still fits max_width.
static int wrap_text(TTF_Font* f, const char* text, int max_width,
					 char lines[DESC_MAX_LINES][DESC_LINE_MAX], int max_lines) {
	int n = 0;
	const char* p = text;
	while (*p == ' ')
		p++;

	while (*p && n < max_lines) {
		char cur[DESC_LINE_MAX] = "";
		bool has_word = false;
		bool hard_broke = false;

		while (*p) {
			const char* word_start = p;
			const char* q = p;
			while (*q && *q != ' ')
				q++;
			int word_len = (int)(q - word_start);
			if (word_len >= DESC_LINE_MAX)
				word_len = DESC_LINE_MAX - 1;
			char word[DESC_LINE_MAX];
			memcpy(word, word_start, word_len);
			word[word_len] = '\0';

			char trial[DESC_LINE_MAX];
			if (has_word)
				snprintf(trial, sizeof(trial), "%s %s", cur, word);
			else
				snprintf(trial, sizeof(trial), "%s", word);

			int tw, th;
			GFX_measureText(f, trial, &tw, &th);
			if (tw <= max_width) {
				snprintf(cur, sizeof(cur), "%s", trial);
				has_word = true;
				p = q;
				while (*p == ' ')
					p++;
				continue;
			}

			if (has_word) {
				// Doesn't fit after what's already on this line - leave it
				// (word_start unconsumed) for the next line to retry.
				p = word_start;
				break;
			}

			// Empty line and the word alone still doesn't fit: hard-break
			// it across as many lines as it takes.
			int lo = 0;
			while (word[lo] && n < max_lines) {
				int hi = lo + 1, last_fit = lo + 1;
				while (word[hi]) {
					int plen = hi - lo;
					if (plen >= DESC_LINE_MAX - 1)
						break;
					char piece[DESC_LINE_MAX];
					memcpy(piece, word + lo, plen);
					piece[plen] = '\0';
					int pw, ph;
					GFX_measureText(f, piece, &pw, &ph);
					if (pw > max_width)
						break;
					last_fit = hi;
					hi++;
				}
				int plen = last_fit - lo;
				if (plen <= 0)
					plen = 1; // always make progress, even if one glyph alone overflows max_width
				snprintf(lines[n], DESC_LINE_MAX, "%.*s", plen, word + lo);
				n++;
				lo += plen;
			}
			p = q;
			while (*p == ' ')
				p++;
			hard_broke = true;
			break;
		}

		if (!hard_broke && has_word && n < max_lines)
			snprintf(lines[n++], DESC_LINE_MAX, "%s", cur);
	}

	// Overflow: more text remains than max_lines could hold - ellipsize the
	// last line drawn so the cut is visually obvious.
	while (*p == ' ')
		p++;
	if (*p && n > 0) {
		char* last = lines[n - 1];
		int len = (int)strlen(last);
		while (len > 0) {
			char trial[DESC_LINE_MAX];
			snprintf(trial, sizeof(trial), "%.*s...", len, last);
			int tw, th;
			GFX_measureText(f, trial, &tw, &th);
			if (tw <= max_width) {
				// `trial` already holds the winning "<prefix>..." string -
				// copy it in rather than re-running "%.*s..." with `last`
				// as both the snprintf destination and a source argument
				// (undefined behavior; -Wrestrict catches the self-alias).
				snprintf(last, DESC_LINE_MAX, "%s", trial);
				break;
			}
			len--;
		}
		if (len == 0)
			snprintf(last, DESC_LINE_MAX, "...");
	}

	return n;
}

// Same loop idiom as run_list (GFX_startFrame/PAD_poll/PWR_update with a
// persisted show_setting/UI_statusBarChanged/GFX_flip|GFX_sync) rather than a
// bare PAD_poll spin, so the brightness/volume indicator and status bar keep
// working on this screen too.
static int run_detail(AddonEntry* e) {
	bool dirty = true;
	bool changed = false;
	IndicatorType show_setting = INDICATOR_NONE;
	while (1) {
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B))
			break;
		if (PAD_justPressed(BTN_A)) {
			if (!e->compatible) {
				char msg[128];
				snprintf(msg, sizeof(msg), "Not available on %s", PLAT_getModel());
				UI_showMessage(screen, msg, EXTRAS_MESSAGE_MS);
			} else {
				const char* err = preflight(e);
				if (err) {
					UI_showMessage(screen, err, EXTRAS_MESSAGE_MS);
				} else {
					if (run_install(e) == 0) {
						changed = true;
						// Internal entries: extras.c owns the version marker (the
						// install.sh does not write it). Write our catalog version
						// on success so the entry reads as up to date.
						if (e->version_internal && e->version[0]) {
							char state_dir[MAX_PATH];
							xtras_state_dir(state_dir, sizeof(state_dir));
							mkdir(state_dir, 0755);
							char mpath[MAX_PATH];
							snprintf(mpath, sizeof(mpath), "%s/%s.version", state_dir, e->id);
							FILE* mf = fopen(mpath, "w");
							if (mf) {
								fprintf(mf, "%s\n", e->version);
								fclose(mf);
							}
						}
						// Refresh e->installed from the marker for this open page.
						e->installed[0] = '\0';
						read_installed(e);
					}
				}
			}
			dirty = true;
		}
		// X/UNINSTALL is guarded on installed[0] only (not compatible): in
		// SP1 no incompatible entry can ever reach the installed state, so
		// this branch is unreachable for them. Anything that lets an entry's
		// tag flip to incompatible while installed must decide whether to keep
		// uninstall available, or block it to match the hidden hint, before
		// this assumption is relied on.
		if (PAD_justPressed(BTN_X) && e->installed[0]) {
			if (run_confirm_dialog("Uninstall?",
								   e->uninstall_msg[0] ? e->uninstall_msg
													   : "Saves and ROMs are kept - reinstall to play again.")) {
				if (run_uninstall(e) == 0) {
					changed = true;
					// Same refresh as the install path above: a successful
					// uninstall leaves no marker, so this reads back as "not
					// installed" and the detail page shows uninstalled right
					// away instead of on the next list visit.
					e->installed[0] = '\0';
					read_installed(e);
				}
			}
			dirty = true;
		}
		if (UI_statusBarChanged())
			dirty = true;
		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (dirty) {
			GFX_clear(screen);
			UI_renderMenuBarPage(screen, "Xtras", e->name);
			ListLayout layout = UI_calcListLayout(screen);
			int x = UI_listTextX(); // under the title's first letter
			int y = layout.list_y;

			// Title: the same font a selectable list row uses, so the
			// detail page reads as a continuation of the entry just picked
			// rather than a smaller/different "settings row" treatment.
			SDL_Surface* title = GFX_renderText(font.large, e->name, COLOR_WHITE);
			if (title) {
				SDL_BlitSurface(title, NULL, screen, &(SDL_Rect){x, y, 0, 0});
				y += title->h;
				SDL_FreeSurface(title);
			} else {
				y += TTF_FontHeight(font.large);
			}
			y += SCALE1(4);

			// Metadata block, two compact dim lines:
			//   GAME  ·  ~40 MB   (needs 2.4 GB free on this card, with a file count)
			//   Installed v0.1.75  ·  Latest v0.1.76
			// Release tags are shown verbatim - upstreams differ on the "v"
			// prefix. The Latest segment appears only once the background
			// check has cached a value.
			char meta_lines[2][192];
			char need[32];
			if (entry_need_text(e, need, sizeof(need)))
				snprintf(meta_lines[0], sizeof(meta_lines[0]), "%s  \xC2\xB7  needs %s free on this card",
						 e->category, need);
			else
				snprintf(meta_lines[0], sizeof(meta_lines[0]), "%s  \xC2\xB7  ~%d MB",
						 e->category, e->size_mb);
			int voff;
			if (!e->compatible)
				voff = snprintf(meta_lines[1], sizeof(meta_lines[1]),
								"Not available on %s", PLAT_getModel());
			else if (e->installed[0])
				voff = snprintf(meta_lines[1], sizeof(meta_lines[1]),
								"Installed %s", e->installed);
			else
				voff = snprintf(meta_lines[1], sizeof(meta_lines[1]),
								"Not installed");
			if (e->compatible && e->latest[0] && voff < (int)sizeof(meta_lines[1]))
				snprintf(meta_lines[1] + voff, sizeof(meta_lines[1]) - voff,
						 "  \xC2\xB7  Latest %s", e->latest);
			for (int i = 0; i < 2; i++) {
				SDL_Surface* meta_surf = GFX_renderText(font.small, meta_lines[i], COLOR_GRAY);
				if (meta_surf) {
					SDL_BlitSurface(meta_surf, NULL, screen, &(SDL_Rect){x, y, 0, 0});
					y += meta_surf->h;
					SDL_FreeSurface(meta_surf);
				} else {
					y += TTF_FontHeight(font.small);
				}
				y += SCALE1(2);
			}
			y += SCALE1(6);

			// The description takes whatever room is left above the hint bar
			// (UI_calcListLayout already reserves that gap).
			int desc_bottom = layout.list_y + layout.list_h;
			int line_h = TTF_FontHeight(font.tiny) + SCALE1(2);
			int max_lines = line_h > 0 ? (desc_bottom - y) / line_h : 0;
			if (max_lines > DESC_MAX_LINES)
				max_lines = DESC_MAX_LINES;
			if (max_lines < 0)
				max_lines = 0;

			char desc_lines[DESC_MAX_LINES][DESC_LINE_MAX];
			int n = wrap_text(font.tiny, e->desc, screen->w - 2 * x, desc_lines, max_lines); // margin to margin
			for (int i = 0; i < n; i++) {
				SDL_Surface* s = GFX_renderText(font.tiny, desc_lines[i], COLOR_GRAY);
				if (s) {
					SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){x, y, 0, 0});
					SDL_FreeSurface(s);
				}
				y += line_h;
			}

			// X/UNINSTALL only once an entry is installed; hint-bar order is
			// the repo convention (B first, middle buttons next, A last -
			// matches every other X-hint call site, e.g. minarch's
			// ma_menu_options.c "B" "BACK" "X" "CLEAR" "A" "SET"). A's verb tracks
			// the update state - UPDATE, REINSTALL and INSTALL all run the
			// same install.sh (it always installs the latest release); only
			// the wording differs.
			if (!e->compatible)
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
			else if (e->installed[0])
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK",
														 "X", "UNINSTALL", "A",
														 entry_update_available(e) ? "UPDATE" : "REINSTALL", NULL});
			else
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK",
														 "A", "INSTALL", NULL});
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	return changed ? 1 : 0;
}

int main(int argc, char* argv[]) {
	(void)argc;
	char* slash = strrchr(argv[0], '/');
#ifdef NX_DESKTOP
	// the desktop app runs the binary from its bundle, with cwd = the pak dir in the
	// SD folder (launch.sh's cd): the catalog is there, not next to argv[0]
	slash = NULL;
#endif
	if (slash) {
		snprintf(pak_dir, sizeof(pak_dir), "%.*s", (int)(slash - argv[0]), argv[0]);
	} else
		getcwd(pak_dir, sizeof(pak_dir));

	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, "Xtras");

	PWR_pinToCores(CPU_CORE_EFFICIENCY);
	InitSettings();
	PAD_init();
	PWR_init();
	PWR_disableSleep();
	PWR_disableAutosleep();
	PWR_disablePowerOff();

	catalog_load();

	// Snapshot the tracked entries for the release-check thread (its own
	// comment explains why it must not read entries[] directly), then fire
	// it. Detached: it owns no UI and the file-based handoff means nothing
	// joins on it; if it outlives an early quit the process teardown reaps
	// it. Creation failure just raises the done flag so run_list never
	// waits on a sweep that isn't coming.
	check_count = 0;
	for (int i = 0; i < entry_count; i++) {
		if (entries[i].version_internal || !entries[i].repo[0])
			continue;
		snprintf(check_items[check_count].id, sizeof(check_items[0].id), "%s", entries[i].id);
		snprintf(check_items[check_count].repo, sizeof(check_items[0].repo), "%s", entries[i].repo);
		check_count++;
	}
	pthread_t latest_thread;
	if (pthread_create(&latest_thread, NULL, latest_check_thread, NULL) == 0)
		pthread_detach(latest_thread);
	else
		latest_check_done = 1;

	run_list();

	PWR_enablePowerOff();
	PWR_enableSleep();
	PWR_enableAutosleep();
	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();
	return 0;
}
