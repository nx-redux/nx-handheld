#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <msettings.h>

#include "defines.h"
#include "api.h"
#include "cheatdb_data.h"
#include "archive_util.h"
#include "card_space.h"
#include "file_ops.h"
#include "file_util.h"
#include "ui_confirmdialog.h"
#include "ui_listview.h"
#include "ui_menubar.h"
#include "ui_message.h"
#include "ui_progressmodal.h"
#include "ui_quitrequest.h"
#include "ui_splash.h"
#include "wget_fetch.h"
#include "ca_bundle.h"

#define TITLE "Cheat Database"

static SDL_Surface* screen = NULL;
static CheatdbPaths P;

// ---- download-with-progress ----------------------------------------------
static WgetDownloadJob dl;

// One frame before a step that blocks: nothing polls input until it is over, so no cancel hint.
static void show_step(const char* status, int pct) {
	UI_renderProgressFrame(screen, &(UIProgressFrame){.tool = TITLE, .status = status, .progress = pct});
	GFX_flip(screen);
}

static bool download_poll(void* ctx, UIProgressFrame* f) {
	(void)ctx;
	static char speed[32];
	if (dl.done)
		return true;
	wget_format_speed(dl.speed, speed, sizeof(speed));
	f->tool = TITLE;
	f->status = "Downloading cheat database...";
	f->detail = speed;
	f->progress = dl.progress;
	f->cancellable = true;
	return false;
}

static void download_cancel(void* ctx) {
	(void)ctx;
	dl.cancel = true;
}

static const char* card_path(void) {
	return getenv("SDCARD_PATH") ? getenv("SDCARD_PATH") : "/mnt/SDCARD";
}

// The free space a download needs on this card. False when the card can't be asked.
static bool space_needed(uint64_t* bytes, char* text, size_t n) {
	uint64_t cluster = 0;
	if (!card_cluster_bytes(card_path(), &cluster))
		return false;
	*bytes = Cheatdb_needBytes(&P, cluster);
	card_space_format(*bytes, text, n);
	return true;
}

// The download's scratch folder (the zip and its extraction) goes once the install ends, however it ends.
static void remove_tmpdir(void) {
	FileOps_removeTree(P.tmpdir);
}

// remote_date: the zip's Last-Modified when the caller already asked for it,
// else NULL. Returns true on a completed install, false on cancel/failure
// (message shown).
static bool do_download(const char* remote_date) {
	uint64_t need = 0, avail = 0;
	char need_text[32];
	if (space_needed(&need, need_text, sizeof(need_text)) && fs_avail_bytes(card_path(), &avail) && avail < need) {
		char msg[128];
		snprintf(msg, sizeof(msg), "Not enough space: the %d MB download\nneeds %s free on this card",
				 CHEATDB_ZIP_MB, need_text);
		UI_showMessage(screen, msg, 4000);
		return false;
	}
	FileOps_removeTree(P.tmpdir);
	mkdir_p_mode(P.tmpdir, 0755);

	if (!wget_job_start(&dl, CHEATDB_URL, P.zip, -1)) {
		UI_showMessage(screen, "Download failed to start", 3000);
		return false;
	}

	UI_runProgressLoop(screen, download_poll, download_cancel, NULL, NULL);
	wget_job_join(&dl);
	if (dl.cancel || dl.result < 0) {
		remove_tmpdir();
		if (!dl.cancel)
			UI_showMessage(screen, "Download failed (check WiFi)", 3000);
		return false;
	}

	if (!Archive_test(P.unzip, P.zip) || !Cheatdb_listArchive(&P)) {
		remove_tmpdir();
		UI_showMessage(screen, "Downloaded archive is corrupt", 3000);
		return false;
	}

	// An update starts clean: only the manifest names the old database's files,
	// so one the new archive no longer has could never be removed later.
	bool update = Cheatdb_installed(&P);
	if (update)
		show_step("Removing old cheats...", -1);
	Cheatdb_removeAll(&P);

	for (int i = 0; i < CHEATDB_MAP_COUNT; i++) {
		char dest[700];
		snprintf(dest, sizeof(dest), "%s/%s", P.cheats_dir, CHEATDB_MAP[i].tag);
		char status[128];
		snprintf(status, sizeof(status), "Installing %s (%d/%d)", CHEATDB_MAP[i].tag, i + 1, CHEATDB_MAP_COUNT);
		show_step(status, (i + 1) * 100 / CHEATDB_MAP_COUNT);
		// The manifest first: it lists only what the card doesn't hold yet, so hand-made cheats stay out.
		if (Cheatdb_appendManifest(&P, CHEATDB_MAP[i].folder, dest) != 0 ||
			Cheatdb_extractFolder(&P, CHEATDB_MAP[i].folder, dest) != 0) { // no version is written, so the update check offers it again
			remove_tmpdir();
			// A failed update keeps what it has: the old database is already gone.
			if (!update) {
				show_step("Install failed, cleaning up...", -1);
				Cheatdb_removeAll(&P);
			}
			UI_showMessage(screen, "Install failed (is the card full?)", 3000);
			return false;
		}
	}

	char lm[128];
	if (remote_date)
		snprintf(lm, sizeof(lm), "%s", remote_date);
	else if (Cheatdb_remoteLastModified(nx_ca_bundle_path(), lm, sizeof(lm)) <= 0)
		snprintf(lm, sizeof(lm), "installed");
	Cheatdb_writeDbVersion(&P, lm);
	remove_tmpdir();
	UI_showMessage(screen, "Done. Open a game and see Options > Cheats.", 2500);
	return true;
}

static void do_update(void) {
	show_step("Checking for updates...", -1);
	char remote[128];
	int n = Cheatdb_remoteLastModified(nx_ca_bundle_path(), remote, sizeof(remote));
	if (n <= 0) {
		UI_showMessage(screen, "Could not check (WiFi?)", 3000);
		return;
	}
	char cur[128] = {0};
	Cheatdb_readDbVersion(&P, cur, sizeof(cur));
	if (strcmp(remote, cur) == 0)
		UI_showMessage(screen, "Cheat database is up to date", 2500);
	else
		do_download(remote);
}

static void do_remove(void) {
	if (!UI_confirmModal(screen, "Remove cheat database?", "Hand-made cheats are kept.", NULL, true, true))
		return;
	Cheatdb_removeAll(&P);
	UI_showMessage(screen, "Cheat database removed", 2000);
}

// ---- the one screen --------------------------------------------------------
// The two actions while a database is installed, an empty list offering the download while none is.
static const char* const actions[] = {"Check for updates", "Remove cheat database"};
enum { ACTION_UPDATE,
	   ACTION_REMOVE,
	   ACTION_COUNT };
static char* action_hints[] = {"B", "BACK", "A", "OK", NULL};
static char* empty_btns[] = {"B", "EXIT", "A", "DOWNLOAD", NULL};
static ListView view;
static char view_title[128];
static char empty_subtitle[96];

static void action_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	(void)selected;
	out->label = actions[i];
}

// Match the list to what is on the card. The cursor stays where it is unless the list came or went.
static void refresh_view(void) {
	bool installed = Cheatdb_installed(&P);
	int count = installed ? ACTION_COUNT : 0;
	if (count != view.count)
		UI_listViewReset(&view, count, actions);
	if (installed)
		snprintf(view_title, sizeof(view_title), "%s  -  %d cheats", TITLE, Cheatdb_totalCount(&P));
	else {
		snprintf(view_title, sizeof(view_title), "%s", TITLE);
		uint64_t need = 0;
		char need_text[32];
		if (space_needed(&need, need_text, sizeof(need_text)))
			snprintf(empty_subtitle, sizeof(empty_subtitle), "%d MB download, needs %s free on this card.",
					 CHEATDB_ZIP_MB, need_text);
		else
			snprintf(empty_subtitle, sizeof(empty_subtitle), "Download it to add cheats for your games.");
	}
}

int main(int argc, char* argv[]) {
	(void)argc;
	(void)argv;
	Cheatdb_initPaths(&P);

	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, TITLE);

	PWR_pinToCores(CPU_CORE_EFFICIENCY);
	InitSettings();
	PAD_init();
	PWR_init();
	PWR_disableSleep();
	PWR_disableAutosleep();

	view.title = view_title;
	view.get_row = action_get_row;
	view.empty_title = "No cheat database installed";
	view.empty_subtitle = empty_subtitle;
	view.empty_btn_pairs = empty_btns;
	view.hint_pairs = action_hints;
	view.no_lr_paging = true;
	UI_listViewReset(&view, 0, actions);
	refresh_view();

	bool quit = false;
	bool dirty = true;
	IndicatorType ind = INDICATOR_NONE;
	while (!quit) {
		GFX_startFrame();
		PAD_poll();
		// MENU + SELECT exits (same combo as in-game and the other pak tools).
		UI_handleQuitRequest(screen, &quit, &dirty, "Exit Cheat Database?", NULL);
		if (quit)
			break;

		ListViewAction act = UI_listViewHandleInput(&view);
		if (act.type == LISTVIEW_BACK)
			break;
		bool download = act.type == LISTVIEW_BUTTON && act.btn == BTN_A; // A on the empty list
		if (download || act.type == LISTVIEW_ACTIVATED) {
			if (download)
				do_download(NULL);
			else if (act.index == ACTION_UPDATE)
				do_update();
			else
				do_remove();
			refresh_view();
			dirty = true;
		}

		PWR_update(&dirty, &ind, NULL, NULL);
		if (UI_statusBarChanged() || UI_listViewBusy(&view))
			dirty = true;
		if (dirty) {
			GFX_clear(screen);
			UI_listViewRender(&view, screen);
			GFX_flip(screen);
			dirty = false;
		} else {
			UI_listViewTickIdle(&view);
			GFX_sync();
		}
	}

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();
	return 0;
}
