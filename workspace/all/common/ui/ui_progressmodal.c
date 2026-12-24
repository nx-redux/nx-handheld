#include "ui_progressmodal.h"
#include "ui_buttonhintbar.h"
#include "ui_downloadprogress.h"
#include "ui_menubar.h"
#include "api.h"

#include <stdio.h>
#include <string.h>

void UI_renderProgressFrame(SDL_Surface* screen, const UIProgressFrame* f) {
	GFX_clear(screen);
	if (f->tool && f->page && f->page[0])
		UI_renderMenuBarPage(screen, f->tool, f->page);
	else if (f->tool)
		UI_renderMenuBar(screen, f->tool);
	UI_renderDownloadProgress(screen, &(UIDownloadProgress){.status = f->status ? f->status : "",
															.detail = f->detail ? f->detail : "",
															.progress = f->progress < 0 ? 0 : f->progress,
															.show_bar = f->progress >= 0});
	if (f->cancellable)
		UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", NULL});
}

// What the last drawn frame showed, to tell a frame that needs no redraw
typedef struct {
	char status[160];
	char detail[160];
	int progress;
	bool cancellable;
} ProgressShown;

static bool progress_changed(const ProgressShown* shown, const UIProgressFrame* f) {
	return shown->progress != f->progress || shown->cancellable != f->cancellable ||
		   strncmp(shown->status, f->status ? f->status : "", sizeof(shown->status) - 1) != 0 ||
		   strncmp(shown->detail, f->detail ? f->detail : "", sizeof(shown->detail) - 1) != 0;
}

bool UI_runProgressLoop(SDL_Surface* screen, UIProgressPoll poll, void (*on_cancel)(void* ctx), void* ctx,
						const volatile bool* quit_flag) {
	bool dirty = true, cancelled = false, quit = false;
	IndicatorType ind = INDICATOR_NONE;
	ProgressShown shown = {.progress = -2};
	while (1) {
		if (quit_flag && *quit_flag) {
			quit = true;
			break;
		}
		GFX_startFrame();
		PAD_poll();

		UIProgressFrame f = {.progress = -1};
		if (poll(ctx, &f))
			break;
		if (f.cancellable && !cancelled && PAD_justPressed(BTN_B)) {
			cancelled = true;
			if (on_cancel)
				on_cancel(ctx);
		}

		PWR_update(&dirty, &ind, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (progress_changed(&shown, &f))
			dirty = true;

		if (dirty) {
			UI_renderProgressFrame(screen, &f);
			GFX_flip(screen);
			snprintf(shown.status, sizeof(shown.status), "%s", f.status ? f.status : "");
			snprintf(shown.detail, sizeof(shown.detail), "%s", f.detail ? f.detail : "");
			shown.progress = f.progress;
			shown.cancellable = f.cancellable;
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	PAD_poll();
	PAD_reset();
	return !cancelled && !quit;
}
