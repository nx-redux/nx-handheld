// Artwork Manager: the screens and the main loop.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <pthread.h>

#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "ui_emptystate.h"
#include "ui_loadingoverlay.h"
#include "ui_menubar.h"
#include "ui_modal.h"
#include "ui_splash.h"
#include "ui_quitrequest.h"
#include "ui_list.h"
#include "ui_listview.h"
#include "utils.h"
#include "file_ops.h"

#include "scraper_api.h"
#include "scraper_sources.h"
#include "scraper_core.h"
#include "scraper_fetch.h"
#include "scraper_internal.h"

// ============================================
// Global State
// ============================================

SDL_Surface* screen = NULL;
ScreenState current_screen = SCREEN_MAIN_MENU;

ListView systems_view = {0};
static char systems_badge_buf[64];
static char systems_label_buf[340]; // "<name> (<tag>)" for the current row

ListView roms_view = {0};

static ListView progress_view;

// ============================================
// Status Text Helpers
// ============================================

static const char* scrapeStatusText(ScrapeStatus status) {
	switch (status) {
	case SCRAPE_STATUS_IDLE:
		return "Queued";
	case SCRAPE_STATUS_SEARCHING:
		return "Searching...";
	case SCRAPE_STATUS_DOWNLOADING:
		return "Downloading...";
	case SCRAPE_STATUS_SAVING:
		return "Saving...";
	case SCRAPE_STATUS_COMPOSITING:
		return "Building mix...";
	case SCRAPE_STATUS_DONE:
		return "Done";
	case SCRAPE_STATUS_NOT_FOUND:
		return "Not Found";
	case SCRAPE_STATUS_ERROR:
		return "Error";
	}
	return "";
}

static const char* romStatusLabel(ROMEntry* rom) {
	ScrapeStatus status;
	bool queued = getROMQueueStatus(rom->path, &status);
	if (rom->has_artwork && (!queued || ScrapeQueue_isTerminal(status))) {
		// Complete only when both stored images are present; otherwise name the missing one, so it is clear
		// what a re-scrape would add.
		if (rom->has_screenshot && rom->has_boxart)
			return "Done";
		if (!rom->has_screenshot)
			return "No screenshot";
		return "No box art";
	}
	return queued ? scrapeStatusText(status) : NULL;
}

// ============================================
// SCREEN_MAIN_MENU
// ============================================

static ListView main_menu_view;
static const char* main_menu_items[] = {"Library", "Progress", "Optimize images", "Settings"};
#define MAIN_MENU_COUNT ((int)(sizeof(main_menu_items) / sizeof(main_menu_items[0])))
static char progress_badge_buf[32];

static void main_menu_get_row(void* ctx, int i, bool selected,
							  ListViewRow* out) {
	(void)ctx;
	(void)selected;
	out->label = main_menu_items[i];
	if (i == 1) {
		int done, total, failed;
		queueGetStats(&done, &total, &failed);
		if (total > 0) {
			snprintf(progress_badge_buf, sizeof(progress_badge_buf), "%d/%d",
					 done, total);
			out->annotation = progress_badge_buf;
		}
	}
}

static void renderMainMenu(void) {
	GFX_clear(screen);
	ListView* v = &main_menu_view;
	v->title = "Artwork Manager";
	v->font = font.large;
	v->count = MAIN_MENU_COUNT;
	v->get_row = main_menu_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)main_menu_items;
	v->hint_pairs = (char*[]){"B", "EXIT", "A", "OPEN", NULL};
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// SCREEN_SYSTEMS (full-mode ListView; in-pill %d/%d badge)
// ============================================

static void systems_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	(void)selected;
	SystemEntry* sys = &systems[i];
	// Show "Game Boy (GB)": the display name (sort prefix already stripped in
	// Scraper_extractDisplayName) with the emulator tag kept, so the console is
	// identifiable without the numeric sort prefix.
	if (sys->tag[0])
		snprintf(systems_label_buf, sizeof(systems_label_buf), "%s (%s)",
				 sys->name, sys->tag);
	else
		snprintf(systems_label_buf, sizeof(systems_label_buf), "%s", sys->name);
	out->label = systems_label_buf;
	if (sys->supported)
		snprintf(systems_badge_buf, sizeof(systems_badge_buf), "%d/%d",
				 sys->scraped_count, sys->rom_count);
	else
		snprintf(systems_badge_buf, sizeof(systems_badge_buf), "Unsupported");
	out->badge = systems_badge_buf;
}

static void renderSystemList(void) {
	GFX_clear(screen);
	// Function-scope arrays: hint_pairs must outlive the UI_listViewRender
	// call below, so a branch-scoped compound literal would be UB (see
	// ui_listview.h).
	char* hints_full[] = {"B", "BACK", "Y", "QUEUE ALL", "A", "OPEN", NULL};
	char* hints_empty[] = {"B", "BACK", NULL};
	ListView* v = &systems_view;
	v->title = "Artwork Manager | Library";
	v->font = font.large;
	v->count = system_count;
	v->get_row = systems_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)systems;
	v->empty_title = "No systems found";
	v->empty_subtitle = "Add ROMs to your SD card";
	if (system_count > 0)
		v->hint_pairs = hints_full;
	else
		v->hint_pairs = hints_empty;
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// SCREEN_ROMS
// ============================================

static int roms_reach = 0; // one screen of rows

// A row's status is a walk through the queue. The list also asks for rows it only passes over (a wrap, a letter
// jump), so only those within a screen of the selection, which any drawn row is, get theirs.
static void roms_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	(void)selected;
	out->label = roms[i].label;
	out->annotation = abs(i - roms_view.selected) <= roms_reach ? romStatusLabel(&roms[i]) : NULL;
}

static void renderROMList(void) {
	GFX_clear(screen);

	SystemEntry* sys = &systems[systems_view.selected];
	UI_renderMenuBarPage(screen, "Artwork Manager", sys->name);

	// Function-scope arrays: hint_pairs must outlive the UI_listViewRender call (see ui_listview.h).
	char* hints_full[] = {"B", "BACK", "Y", "QUEUE ALL", "A", "QUEUE", NULL};
	char* hints_empty[] = {"B", "BACK", NULL};
	ListView* v = &roms_view;
	v->title = NULL; // the bar above names the system
	v->font = font.large;
	v->count = rom_count;
	v->get_row = roms_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)sys;
	v->empty_title = "No ROMs found";
	v->hint_pairs = rom_count > 0 ? hints_full : hints_empty;
	roms_reach = UI_calcListLayout(screen).items_per_page;
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// SCREEN_PROGRESS
// ============================================

// The queue's rows as they stood when the frame was drawn (copied under the queue's lock)
typedef struct {
	char filename[256];
	char sys_name[128];
	const char* status;
} ProgressRow;
static ProgressRow* progress_rows = NULL;
static int progress_rows_cap = 0;
static int progress_rows_n = 0;
static char progress_annotation_buf[192];

// The selected row names its system before its status; the others show the status alone.
static void progress_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	if (i < 0 || i >= progress_rows_n) {
		out->label = "";
		return;
	}
	const ProgressRow* r = &progress_rows[i];
	out->label = r->filename;
	if (selected && r->sys_name[0]) {
		snprintf(progress_annotation_buf, sizeof(progress_annotation_buf), "%s - %s", r->sys_name, r->status);
		out->annotation = progress_annotation_buf;
	} else {
		out->annotation = r->status;
	}
}

static void renderProgress(void) {
	GFX_clear(screen);

	// Done rows leave the queue on their own (only the done count stays), so
	// the list holds what is waiting, in progress or failed
	pthread_mutex_lock(&queue_mutex);
	int count = scrape_queue.count;
	int done = 0, total = 0, failed = 0;
	ScrapeQueue_stats(&scrape_queue, &done, &total, &failed);

	if (count == 0) {
		pthread_mutex_unlock(&queue_mutex);
		progress_rows_n = 0;
		UI_listViewReset(&progress_view, 0, &scrape_queue);
		progress_view.input_pending = false; // the list isn't drawn, so nothing else clears it: the page would never idle
		UI_renderMenuBar(screen, "Artwork Manager | Progress");
		char sub[64];
		if (done > 0)
			snprintf(sub, sizeof(sub), "%d scraped", done);
		UI_renderEmptyState(screen, "Queue is empty",
							done > 0 ? sub : "Add ROMs from Library", NULL);
		GFX_flip(screen);
		return;
	}

	// Kept between frames and grown with the queue
	if (count > progress_rows_cap) {
		ProgressRow* grown = realloc(progress_rows, (size_t)count * sizeof(ProgressRow));
		if (!grown) {
			pthread_mutex_unlock(&queue_mutex);
			GFX_flip(screen);
			return;
		}
		progress_rows = grown;
		progress_rows_cap = count;
	}
	for (int i = 0; i < count; i++) {
		const ScrapeQueueItem* q = &scrape_queue.items[i];
		char* base = removeExtension(q->filename);
		snprintf(progress_rows[i].filename, sizeof(progress_rows[i].filename), "%s", base ? base : q->filename);
		if (base)
			free(base);
		snprintf(progress_rows[i].sys_name, sizeof(progress_rows[i].sys_name), "%s", q->system_name);
		progress_rows[i].status = scrapeStatusText(q->status);
	}
	progress_rows_n = count;
	pthread_mutex_unlock(&queue_mutex);

	// the counts ride in the page's name: "Artwork Manager | Progress 3 / 10"
	char page[96];
	if (failed > 0)
		snprintf(page, sizeof(page), "Progress %d / %d, %d failed", done, total, failed);
	else
		snprintf(page, sizeof(page), "Progress %d / %d", done, total);
	UI_renderMenuBarPage(screen, "Artwork Manager", page);

	char* hints[] = {"B", "BACK", NULL};
	ListView* v = &progress_view;
	v->title = NULL;
	v->font = font.large;
	v->count = count;
	v->get_row = progress_get_row;
	v->ctx = NULL;
	v->list_id = (const void*)&scrape_queue;
	v->hint_pairs = hints;
	// rows vanish as they finish: keep the cursor on the list
	if (v->selected >= count)
		v->selected = count - 1;
	if (v->scroll >= count)
		v->scroll = count - 1;
	UI_listViewRender(v, screen);
	GFX_flip(screen);
}

// ============================================
// Action Helpers
// ============================================

typedef struct {
	const char* title;
	const char* subtitle;
	SDL_Surface* page; // the page under the overlay (NULL if it could not be copied)
} NoticeCtx;

static void notice_render(SDL_Surface* dst, void* vctx) {
	NoticeCtx* ctx = vctx;
	// the overlay is translucent: from the clean page each time, or a redraw (a wake) would darken it again
	if (ctx->page)
		SDL_BlitSurface(ctx->page, NULL, dst, NULL);
	UI_renderLoadingOverlay(dst, ctx->title, ctx->subtitle);
}

static int notice_handle(void* vctx) {
	(void)vctx;
	return UI_MODAL_CONTINUE; // held for its time: no button closes it
}

// An overlay over the page on screen for hold_ms, with the power button and sleep alive.
void showNotice(const char* title, const char* subtitle, uint32_t hold_ms) {
	NoticeCtx ctx = {title, subtitle, SDL_ConvertSurface(screen, screen->format, 0)};
	if (ctx.page)
		SDL_SetSurfaceBlendMode(ctx.page, SDL_BLENDMODE_NONE);
	UI_ModalOpts opts = {
		.screen = screen,
		.render = notice_render,
		.handle = notice_handle,
		.ctx = &ctx,
		.quit_flag = &app_quit,
		.timeout_ms = hold_ms,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);
	if (ctx.page)
		SDL_FreeSurface(ctx.page);
}

// Show the "no network" overlay for a fixed dwell.
static void showNoNetworkOverlay(void) {
	showNotice("No Network", "Connect to WiFi first", 1500);
}

// Report how many ROMs were queued (or that nothing needed queuing).
static void reportQueued(int added) {
	if (added > 0) {
		char msg[64];
		snprintf(msg, sizeof(msg), "Queued %d ROMs", added);
		showNotice("Queued", msg, 1000);
	} else {
		showNotice("Nothing to queue", "All ROMs already queued or scraped", 1000);
	}
}

// ============================================
// Main
// ============================================

// scraper.elf --scan: print the Library exactly as the GUI would list it
// (system, tag, support, art/total) and every game it would queue. Headless,
// no video; for bug reports and device tests.
static int run_headless_scan(void) {
	ScraperPrefs_load(&scraper_prefs);
	scanSystems();
	for (int i = 0; i < system_count; i++) {
		SystemEntry* sys = &systems[i];
		printf("system\t%s\t(%s)\t%s\t%d/%d\n", sys->name, sys->tag,
			   sys->supported ? "supported" : "unsupported",
			   sys->scraped_count, sys->rom_count);
		if (!sys->supported)
			continue;
		scanROMs(sys);
		for (int r = 0; r < rom_count; r++) {
			// Trailing column reports variant completeness: the same
			// wording the game list shows, or "-" when nothing is scraped yet.
			const char* completeness = romStatusLabel(&roms[r]);
			printf("game\t%s\t%s\t%s\t%s\t%s\n", sys->tag, roms[r].label,
				   roms[r].has_artwork ? "art" : "none", roms[r].path,
				   completeness ? completeness : "-");
		}
	}
	return 0;
}

int main(int argc, char* argv[]) {
	Scraper_removeStaleTmpDirs();
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--fetch") == 0)
			return run_headless_fetch(argc, argv);
		if (strcmp(argv[i], "--worker") == 0)
			return run_headless_worker();
		if (strcmp(argv[i], "--scan") == 0)
			return run_headless_scan();
	}

	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, "Artwork Manager");

	InitSettings();
	PAD_init();
	PWR_init();
	setup_signal_handlers();
	ScraperAPI_init();
	ScraperSources_init();
	loadCredentials();
	ScraperPrefs_load(&scraper_prefs);

	mkdir_p(TMP_DIR);
	scanSystems();

	// Cold-start the main-menu ListView; selection persists across screen
	// changes thereafter (static view).
	UI_listViewReset(&main_menu_view, MAIN_MENU_COUNT, main_menu_items);

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();
		// MENU + SELECT exits (same combo as in-game and the other pak tools).
		bool req_quit = false;
		UI_handleQuitRequest(screen, &req_quit, &dirty, "Exit Artwork Manager?", NULL);
		if (req_quit)
			app_quit = true;

		// Check if background thread made progress
		if (queue_dirty) {
			queue_dirty = false;
			dirty = true;
			refreshFinishedRoms();
		}

		switch (current_screen) {
		case SCREEN_MAIN_MENU: {
			ListViewAction act = UI_listViewHandleInput(&main_menu_view);
			if (act.type == LISTVIEW_BACK) {
				app_quit = true;
				break;
			}
			if (act.type == LISTVIEW_ACTIVATED) {
				switch (act.index) {
				case 0: // Library
					current_screen = SCREEN_SYSTEMS;
					UI_listViewReset(&systems_view, system_count, systems);
					dirty = true;
					break;
				case 1: // Progress
					current_screen = SCREEN_PROGRESS;
					UI_listViewReset(&progress_view, 0, &scrape_queue);
					dirty = true;
					break;
				case 2: // Optimize images
					optimizeImagesFlow();
					dirty = true;
					break;
				case 3: // Settings
					runSettingsPage();
					dirty = true;
					break;
				}
				break;
			}

			break;
		}
		case SCREEN_SYSTEMS: {
			ListViewAction act = UI_listViewHandleInput(&systems_view);
			if (act.type == LISTVIEW_BACK) {
				// Long system names marquee on LAYER_SCROLLTEXT; the band
				// persists across screens unless cleared on the way out.
				GFX_clearLayers(LAYER_SCROLLTEXT);
				current_screen = SCREEN_MAIN_MENU;
				dirty = true;
				break;
			}
			if (act.type == LISTVIEW_ACTIVATED) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				SystemEntry* sys = &systems[act.index];
				if (!sys->supported) {
					char msg[128];
					snprintf(msg, sizeof(msg), "No artwork source maps the (%s) tag", sys->tag);
					showNotice("Unsupported system", msg, 1500);
					dirty = true;
					break;
				}
				scanROMs(sys);
				current_screen = SCREEN_ROMS;
				dirty = true;
				break;
			}
			if (act.type == LISTVIEW_BUTTON && act.btn == BTN_Y &&
				system_count > 0 && act.index >= 0) {
				if (!ScraperAPI_isOnline()) {
					showNoNetworkOverlay();
					dirty = true;
					break;
				}
				reportQueued(queueAddAllSystems());
				dirty = true;
				break;
			}

			break;
		}
		case SCREEN_ROMS: {
			roms_view.count = rom_count;
			// L1 / R1: to the previous / next first letter
			if (PAD_justPressed(BTN_L1) && UI_listViewJumpInitial(&roms_view, -1))
				dirty = true;
			if (PAD_justPressed(BTN_R1) && UI_listViewJumpInitial(&roms_view, +1))
				dirty = true;
			ListViewAction act = UI_listViewHandleInput(&roms_view);
			if (act.type == LISTVIEW_BACK) {
				GFX_clearLayers(LAYER_SCROLLTEXT); // a long name's marquee
				// The Library's count for this system, from the rows on show
				refreshFinishedRoms();
				int scraped = 0;
				for (int i = 0; i < rom_count; i++)
					if (roms[i].has_artwork)
						scraped++;
				systems[systems_view.selected].scraped_count = scraped;
				current_screen = SCREEN_SYSTEMS;
				dirty = true;
				break;
			}

			if (act.type == LISTVIEW_ACTIVATED && rom_count > 0 && act.index >= 0) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				if (!ScraperAPI_isOnline()) {
					showNoNetworkOverlay();
					dirty = true;
					break;
				}
				ROMEntry* rom = &roms[act.index];
				// a finished or failed item is queued again
				if (queueAddROM(rom, &systems[systems_view.selected], true)) {
					showNotice("Queued", rom->filename, 500);
				} else if (isROMQueued(rom->path)) {
					showNotice("Already queued", "ROM is already in the queue", 800);
				}
				dirty = true;
				break;
			}

			if (act.type == LISTVIEW_BUTTON && act.btn == BTN_Y && rom_count > 0) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				if (!ScraperAPI_isOnline()) {
					showNoNetworkOverlay();
					dirty = true;
					break;
				}
				reportQueued(queueAddAllROMs(&systems[systems_view.selected]));
				dirty = true;
				break;
			}

			break;
		}
		case SCREEN_PROGRESS: {
			pthread_mutex_lock(&queue_mutex);
			progress_view.count = scrape_queue.count;
			pthread_mutex_unlock(&queue_mutex);
			ListViewAction act = UI_listViewHandleInput(&progress_view);
			if (act.type == LISTVIEW_BACK) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				current_screen = SCREEN_MAIN_MENU;
				dirty = true;
			}
			break;
		}
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		// Selection-pill glides advance frame-by-frame, so keep redrawing
		// while the active screen's ListView pill is still travelling.
		if ((current_screen == SCREEN_MAIN_MENU &&
			 UI_listViewBusy(&main_menu_view)) ||
			(current_screen == SCREEN_SYSTEMS &&
			 UI_listViewBusy(&systems_view)) ||
			(current_screen == SCREEN_ROMS && UI_listViewBusy(&roms_view)) ||
			(current_screen == SCREEN_PROGRESS && UI_listViewBusy(&progress_view)))
			dirty = true;

		if (dirty) {
			switch (current_screen) {
			case SCREEN_MAIN_MENU:
				renderMainMenu();
				break;
			case SCREEN_SYSTEMS:
				renderSystemList();
				break;
			case SCREEN_ROMS:
				renderROMList();
				break;
			case SCREEN_PROGRESS:
				renderProgress();
				break;
			}
			dirty = false;
		} else {
			if (current_screen == SCREEN_MAIN_MENU)
				UI_listViewTickIdle(&main_menu_view);
			else if (current_screen == SCREEN_SYSTEMS)
				UI_listViewTickIdle(&systems_view);
			else if (current_screen == SCREEN_ROMS)
				UI_listViewTickIdle(&roms_view);
			else if (current_screen == SCREEN_PROGRESS)
				UI_listViewTickIdle(&progress_view);
			GFX_sync();
		}
	}

	// Cleanup: stop background thread
	if (scraper_thread_started) {
		pthread_mutex_lock(&queue_mutex);
		scraper_running = false;
		pthread_cond_signal(&queue_cond);
		pthread_mutex_unlock(&queue_mutex);
		pthread_join(scraper_thread, NULL);
	}
	ScraperSources_free();
	ScrapeQueue_free(&scrape_queue);
	free(roms);

	// Remove temp directory
	FileOps_removeTree(TMP_DIR);

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();

	return EXIT_SUCCESS;
}
