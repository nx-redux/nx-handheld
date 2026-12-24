#include <stdio.h>
#include <unistd.h>
#include <stdbool.h>
#include <msettings.h>

#include "defines.h"
#include "config.h"
#include "api.h"
#include "image_load.h"
#include "ui_confirmdialog.h"
#include "ui_image.h"
#include "ui_menubar.h"
#include "ui_richlistview.h"
#include "ui_splash.h"
#include "ui_quitrequest.h"
#include "utils.h"

#include <sqlite3.h>
#include <gametimedb.h>

static SDL_Surface* screen;
static PlayActivities* play_activities;

static UIThumbCache thumbs;

// Row's game picture, round (NULL when there is none).
static SDL_Surface* loadRomImage(void* ctx, int row) {
	(void)ctx;
	char* image_path = play_activities->play_activity[row]->rom->image_path;
	if (!exists(image_path))
		return NULL;

	SDL_Surface* img = Image_load(image_path);
	if (!img)
		return NULL;
	SDL_Surface* thumb = UI_circleThumbFromSurface(img, UI_richListViewThumbSize(UI_RICHLIST_WIDE, screen),
												   (SDL_Color){TRIAD_DARK_GRAY, 255});
	SDL_FreeSurface(img);
	return thumb;
}

static void get_row(void* ctx, int i, UIRichListRow* out) {
	(void)ctx;
	static char rom_name[255];
	static char total[25];
	static char average[25];
	static char plays[25];
	static const SDL_Color name_color = {TRIAD_WHITE, 255};

	PlayActivity* entry = play_activities->play_activity[i];
	cleanName(rom_name, entry->rom->name);
	serializeTime(total, entry->play_time_total);
	serializeTime(average, entry->play_time_average);
	snprintf(plays, sizeof(plays), "%d", entry->play_count);

	out->title = rom_name;
	out->title_color = &name_color;
	out->thumb = UI_thumbCacheGet(&thumbs, i);
	// values in light gray, lowercase labels in muted gray
	const char* details[] = {total, " total  ·  ", average, " avg  ·  ", plays, entry->play_count == 1 ? " play" : " plays"};
	for (int k = 0; k < 6; k++)
		out->spans[k] = (UIRichSpan){details[k], k % 2 == 0 ? COLOR_LIGHT_TEXT : COLOR_DARK_TEXT};
}

int main(int argc, char* argv[]) {
	(void)argc;
	(void)argv;
	screen = GFX_init(MODE_MAIN);
	UI_showSplashScreen(screen, "Game Time");

	InitSettings();
	PAD_init();
	PWR_init();

	setup_signal_handlers();

	play_activities = play_activity_find_all();
	LOG_debug("found %d roms\n", play_activities->count);

	UI_thumbCacheInit(&thumbs, play_activities->count, loadRomImage, NULL);
	char* hints[] = {"B", "EXIT", "X", "DELETE", NULL};
	static UIRichListView view = {
		.style = UI_RICHLIST_WIDE,
		.get_row = get_row,
		.empty_title = "No play activity",
		.empty_subtitle = "Play some games to track your time",
		.fallback_asset = ASSET_GAMEPAD,
		.ellipsis = true,
	};
	view.hint_pairs = hints;
	UI_richListViewReset(&view, play_activities->count, &view);

	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!app_quit) {
		GFX_startFrame();
		PAD_poll();
		// MENU + SELECT exits (same combo as in-game and the other pak tools).
		bool req_quit = false;
		UI_handleQuitRequest(screen, &req_quit, &dirty, "Exit Game Tracker?", NULL);
		if (req_quit)
			app_quit = true;

		ListViewAction act = UI_richListViewHandleInput(&view);
		if (act.type == LISTVIEW_BACK) {
			app_quit = true;
		} else if (act.type == LISTVIEW_BUTTON && act.btn == BTN_X && act.index >= 0) {
			ROM* rom = play_activities->play_activity[act.index]->rom;
			char rom_name[255];
			cleanName(rom_name, rom->name);
			if (UI_confirmModal(screen, "Delete Record?", rom_name, &app_quit, false, true)) {
				play_activity_delete(rom->id);

				// reload the list; free images before the activities they index
				UI_thumbCacheFree(&thumbs);
				free_play_activities(play_activities);
				play_activities = play_activity_find_all();
				UI_thumbCacheInit(&thumbs, play_activities->count, loadRomImage, NULL);
				view.count = play_activities->count; // the render keeps the selection on a row
			}
			dirty = true;
		}
		if (UI_richListViewBusy(&view))
			dirty = true;

		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			GFX_clear(screen);

			char title[256] = "Game Time";
			if (view.count > 0) {
				char play_time_total_formatted[255];
				serializeTime(play_time_total_formatted, play_activities->play_time_total);
				snprintf(title, sizeof(title), "Game Time: %s", play_time_total_formatted);
			}
			view.title = title;
			UI_richListViewRender(&view, screen);

			GFX_flip(screen);
			dirty = false;
		} else {
			// the thumbnails aren't decoded ahead here (UI_thumbCacheTickIdle): each reads a full-size screenshot
			UI_richListViewTickIdle(&view);
			GFX_sync();
		}
	}

	UI_thumbCacheFree(&thumbs);
	free_play_activities(play_activities);

	QuitSettings();
	PWR_quit();
	PAD_quit();
	GFX_quit();

	return EXIT_SUCCESS;
}