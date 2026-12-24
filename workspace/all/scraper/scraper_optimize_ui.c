// Artwork Manager's Optimize images: the confirm, the worker thread and its progress page.
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "defines.h"
#include "api.h"
#include "ui_confirmdialog.h"
#include "ui_loadingoverlay.h"
#include "ui_progressmodal.h"
#include "utils.h"

#include "scraper_names.h"
#include "scraper_optimize.h"
#include "scraper_internal.h"

// ---- Optimize images ------------------------------------------------------
// Rewrites the downloaded screenshots, box art and 2D box art already on the card as
// 256-colour PNGs (scraper_optimize.c; the root .media pictures are left alone)
// on a worker thread, one file at a time, while UI_runProgressLoop draws the
// progress page; B asks the worker to stop after the file in hand (each file is
// replaced by a tmp + rename, so a stop never leaves one half-written).

typedef struct {
	OptimizeList list;
	volatile int index; // file the worker is on
	volatile bool cancel, done;
	int optimized, already, no_gain, failed;
	long long saved;
} OptimizeJob;

static OptimizeJob optimize_job;

static void* optimize_thread_func(void* arg) {
	OptimizeJob* job = arg;
	for (int i = 0; i < job->list.count && !job->cancel; i++) {
		job->index = i;
		long long saved = 0;
		switch (Optimize_file(job->list.paths[i], &saved)) {
		case OPTIMIZE_DONE:
			job->optimized++;
			job->saved += saved;
			break;
		case OPTIMIZE_ALREADY:
			job->already++;
			break;
		case OPTIMIZE_NO_GAIN:
			job->no_gain++;
			break;
		case OPTIMIZE_FAILED:
			job->failed++;
			break;
		}
	}
	job->done = true;
	return NULL;
}

// The system a path belongs to, as the Library names it: the Roms folder name
// with its tag and sort prefix dropped ("1) Game Boy (GB)" -> "Game Boy").
static void optimizeSystemName(const char* path, char* out, int out_size) {
	out[0] = '\0';
	size_t root_len = strlen(ROMS_PATH);
	if (strncmp(path, ROMS_PATH "/", root_len + 1) != 0)
		return;
	const char* folder = path + root_len + 1;
	const char* slash = strchr(folder, '/');
	char dirname[256];
	snprintf(dirname, sizeof(dirname), "%.*s", slash ? (int)(slash - folder) : (int)strlen(folder), folder);
	Scraper_extractDisplayName(dirname, out, out_size);
}

static bool optimize_poll(void* ctx, UIProgressFrame* f) {
	OptimizeJob* job = ctx;
	static char status[300], detail[64]; // read after the return
	if (job->done)
		return true;
	if (app_quit)
		job->cancel = true;

	int total = job->list.count;
	int i = job->index;
	char system[256] = "";
	if (i >= 0 && i < total)
		optimizeSystemName(job->list.paths[i], system, sizeof(system));
	if (job->cancel)
		snprintf(status, sizeof(status), "Stopping...");
	else if (system[0])
		snprintf(status, sizeof(status), "Optimizing %s", system);
	else
		snprintf(status, sizeof(status), "Optimizing images");
	snprintf(detail, sizeof(detail), "%d of %d", i + 1, total);

	f->tool = "Artwork Manager | Optimize images";
	f->status = status;
	f->detail = detail;
	f->progress = total > 0 ? i * 100 / total : 0;
	f->cancellable = !job->cancel;
	return false;
}

static void optimize_cancel(void* ctx) {
	((OptimizeJob*)ctx)->cancel = true;
}

// Confirm, then convert every art PNG under Roms. Refuses while the scrape
// queue is working (the scraper thread writes art into the same folders).
void optimizeImagesFlow(void) {
	if (queueIsBusy()) {
		showNotice("Scrape in progress", "Wait for the queue to finish", 1500);
		return;
	}

	if (!UI_confirmModal(screen, "Optimize images?",
						 "Shrinks the art files on the card to 256 colours. They look the same "
						 "on screen and take far less space. This can't be undone.",
						 &app_quit, false, true))
		return;

	UI_renderLoadingOverlay(screen, "Optimize images", "Finding art files...");
	GFX_flip(screen);

	OptimizeJob* job = &optimize_job;
	memset(job, 0, sizeof(*job));
	if (!Optimize_collect(ROMS_PATH, &job->list)) {
		showNotice("Optimize images", "Out of memory", 1500);
		return;
	}
	if (job->list.count == 0) {
		showNotice("Nothing to optimize", "No art files found", 1500);
		return;
	}

	pthread_t thread;
	if (pthread_create(&thread, NULL, optimize_thread_func, job) != 0) {
		Optimize_freeList(&job->list);
		showNotice("Optimize images", "Could not start", 1500);
		return;
	}

	// a long job: don't let the device doze off while it runs
	PWR_disableAutosleep();
	UI_runProgressLoop(screen, optimize_poll, optimize_cancel, job, NULL);
	pthread_join(thread, NULL);
	PWR_enableAutosleep();
	bool cancelled = job->cancel;
	Optimize_freeList(&job->list);
	if (app_quit)
		return;

	char summary[256];
	int skipped = job->already + job->no_gain;
	int n = snprintf(summary, sizeof(summary), "Optimized %d %s, saved %.1f MB. Skipped %d (already optimized or no smaller).",
					 job->optimized, job->optimized == 1 ? "file" : "files",
					 job->saved / (1024.0 * 1024.0), skipped);
	if (job->failed > 0 && n > 0 && n < (int)sizeof(summary))
		snprintf(summary + n, sizeof(summary) - n, " %d could not be read.", job->failed);
	UI_confirmModalHints(screen, cancelled ? "Optimize stopped" : "Optimize complete", summary,
						 (char*[]){"A", "OK", NULL}, &app_quit, false, true);
}
