#include "artfetch.h"

#include "api.h"
#include "defines.h"
#include "utils.h"
#include "ui_confirmdialog.h"
#include "ui_list.h"
#include "ui_loadingoverlay.h"
#include "wifi.h"
#include "autoart.h"
#include "gameentry.h"
#include "gameinfo.h"
#include "gamelist.h"
#include "gamelist_text.h"
#include "homeart.h"
#include "imgloader.h"
#include "launcher.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static const char* ART_FETCH_EXCLUDED_TAGS[] = {"PORTS", "CUSTOM", NULL};

static bool artFetchTagExcluded(const char* tag) {
	for (int i = 0; ART_FETCH_EXCLUDED_TAGS[i]; i++)
		if (strcasecmp(tag, ART_FETCH_EXCLUDED_TAGS[i]) == 0)
			return true;
	return false;
}

// Resolve art-fetch details for `entry`. rom_to_hash/out_png/tag are MAX_PATH
// buffers. Returns true iff eligible: a ROM or folder-game whose console tag is
// not excluded. out_png follows nxredux art conventions:
//   flat rom:    <console>/.media/<rom-basename>.png
//   folder game: <console>/.media/<game-folder-name>.png
bool ArtFetch_target(Entry* entry, char* rom_to_hash, char* out_png, char* tag) {
	if (!entry)
		return false;

	char game_file[MAX_PATH];
	if (entry->type == ENTRY_ROM) {
		snprintf(rom_to_hash, MAX_PATH, "%s", entry->path);
	} else if (GameEntry_folderGame(entry, game_file)) {
		snprintf(rom_to_hash, MAX_PATH, "%s", game_file);
	} else {
		return false;
	}

	getEmuName(entry->path, tag); // Roms/<Console (TAG)>/... -> "TAG" (or folder name)
	if (tag[0] == '\0' || artFetchTagExcluded(tag))
		return false;

	// out_png follows GameList_render's thumbnail-path derivation exactly (see
	// ROM_mediaArtPath) for BOTH flat and folder entries, so the fetched art lands
	// where the list looks for it.
	ROM_mediaArtPath(entry->path, out_png, MAX_PATH);
	return true;
}

#define ARTFETCH_STATUS_PATH "/tmp/nextui_artfetch.status"
#define ARTFETCH_TIMEOUT_MS 120000 // up to 4 downloads plus composing the mix
#define ARTFETCH_RESULT_MS 1500
#define ARTFETCH_PENDING 4					 // cancelled fetches still watched for their art
#define ARTFETCH_PENDING_MS (10 * 60 * 1000) // how long one is watched before it is given up
#define ARTFETCH_POLL_MS 1000

// Each fetch's own status file (this nextui's pid and a count): a cancelled or timed-out scraper is left running and
// still writes its file, which must not be read as a later fetch's.
static void artFetchStatusPath(char* out, size_t size) {
	static unsigned run = 0;
	// an earlier nextui's parked fetches are watched by no one (it quit on a launch): their files go
	char mine[32];
	snprintf(mine, sizeof(mine), "nextui_artfetch.status.%d.", (int)getpid());
	DIR* dh = opendir("/tmp");
	if (dh) {
		struct dirent* dp;
		while ((dp = readdir(dh))) {
			if (prefixMatch("nextui_artfetch.status.", dp->d_name) && !prefixMatch(mine, dp->d_name)) {
				char stale[MAX_PATH];
				snprintf(stale, sizeof(stale), "/tmp/%s", dp->d_name);
				unlink(stale);
			}
		}
		closedir(dh);
	}
	snprintf(out, size, "%s.%d.%u", ARTFETCH_STATUS_PATH, (int)getpid(), ++run);
}

// A fetch's art landed: drop every cached copy of the game's pictures.
void ArtFetch_landed(const char* rom, const char* out_png) {
	// the List's thumbnails, each in both compose modes (the root .media picture, the screenshot, box art, and List
	// art's mix, 2D box art, wheel and 3D box art) and the Carousel, Grid and Backdrop pictures (HomeArt, which may
	// hold a placeholder or a miss for it)
	char variant[MAX_PATH];
	thumbCacheInvalidate(out_png);
	if (ROM_cartLabelPath(rom, variant, sizeof(variant)))
		thumbCacheInvalidate(variant); // a .p8.png cart's label, shown until now
	ROM_displayArtPath(rom, ART_TYPE_SCREENSHOT, false, variant, sizeof(variant));
	thumbCacheInvalidate(variant);
	ROM_displayArtPath(rom, ART_TYPE_BOXART, false, variant, sizeof(variant));
	thumbCacheInvalidate(variant);
	const int fitted[] = {GAME_LIST_ART_MIX, GAME_LIST_ART_BOXART2D, GAME_LIST_ART_WHEEL, GAME_LIST_ART_BOXART3D};
	for (int i = 0; i < (int)(sizeof(fitted) / sizeof(fitted[0])); i++) {
		ROM_findListArt(rom, fitted[i], variant, sizeof(variant)); // a miss names the screenshot
		thumbCacheInvalidate(variant);
	}
	static const char* extra_variants[] = {"hero", "landscape"};
	for (size_t i = 0; i < sizeof(extra_variants) / sizeof(extra_variants[0]); i++) {
		if (ROM_findArtVariant(rom, extra_variants[i], variant, sizeof(variant)))
			thumbCacheInvalidate(variant);
	}
	HomeArt_forget(rom);
	GameInfo_forget(rom);
	GameList_forgetListArt();
}

// Fetches cancelled (B) or timed out while their scraper runs on: watched from the game list (ArtFetch_poll) so their
// art shows once it lands. The oldest gives way to a new one.
static struct {
	bool on;
	unsigned long since;
	char status[MAX_PATH], rom[MAX_PATH], out_png[MAX_PATH];
} artfetch_pending[ARTFETCH_PENDING];

static void artFetchPark(const char* status, const char* rom, const char* out_png, unsigned long now) {
	int slot = 0;
	for (int i = 0; i < ARTFETCH_PENDING; i++) {
		if (!artfetch_pending[i].on) {
			slot = i;
			break;
		}
		if (artfetch_pending[i].since < artfetch_pending[slot].since)
			slot = i;
	}
	if (artfetch_pending[slot].on)
		unlink(artfetch_pending[slot].status);
	artfetch_pending[slot].on = true;
	artfetch_pending[slot].since = now;
	snprintf(artfetch_pending[slot].status, MAX_PATH, "%s", status);
	snprintf(artfetch_pending[slot].rom, MAX_PATH, "%s", rom);
	snprintf(artfetch_pending[slot].out_png, MAX_PATH, "%s", out_png);
}

// Once a second: a parked fetch that finished drops its game's cached art (and redraws), one that failed or ran too
// long is let go; either way its status file goes.
void ArtFetch_poll(unsigned long now, bool* dirty) {
	static unsigned long last = 0;
	if (now - last < ARTFETCH_POLL_MS)
		return;
	last = now;
	for (int i = 0; i < ARTFETCH_PENDING; i++) {
		if (!artfetch_pending[i].on)
			continue;
		char status[32] = "";
		getFile(artfetch_pending[i].status, status, sizeof(status));
		char* nl = strchr(status, '\n');
		if (nl)
			*nl = '\0';
		bool done = strcmp(status, "done") == 0;
		if (done) {
			ArtFetch_landed(artfetch_pending[i].rom, artfetch_pending[i].out_png);
			*dirty = true;
		}
		if (done || strcmp(status, "notfound") == 0 || strcmp(status, "error") == 0 ||
			now - artfetch_pending[i].since > ARTFETCH_PENDING_MS) {
			unlink(artfetch_pending[i].status);
			artfetch_pending[i].on = false;
		}
	}
}

// Fit a game name onto one line of the modal title (font.large), ellipsizing
// when it's wider than the modal (the loading overlay assumes a single-line
// title, so an unbounded name would wrap into the subtitle). UTF-8 aware.
static int artFetchMeasure(void* ctx, const char* utf8) {
	(void)ctx;
	int w = 0;
	GFX_measureText(font.large, utf8, &w, NULL);
	return w;
}

static void artFetchTitle(const char* name, char* out, size_t out_size) {
	GameListText_fitTitle(name, out, out_size, screen->w - 2 * UI_listTextX(), artFetchMeasure, NULL); // margin to margin
}

typedef struct {
	const char* title;
	const char* subtitle;
} ArtFetchNoticeCtx;

static void artFetchNotice_render(SDL_Surface* screen, void* vctx) {
	ArtFetchNoticeCtx* ctx = vctx;
	GFX_clear(screen);
	UI_renderLoadingOverlay(screen, ctx->title, ctx->subtitle);
}

static int artFetchNotice_handle(void* vctx) {
	(void)vctx;
	return PAD_justPressed(BTN_B) ? 0 : UI_MODAL_CONTINUE;
}

// Blocking notice shown on the same modal for up to ARTFETCH_RESULT_MS (B
// dismisses early). Used for the pre-flight "no WiFi" message.
static void artFetchNotice(const char* game_name, const char* subtitle) {
	char title[256];
	artFetchTitle(game_name, title, sizeof(title));
	ArtFetchNoticeCtx ctx = {title, subtitle};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = artFetchNotice_render,
		.handle = artFetchNotice_handle,
		.ctx = &ctx,
		.quit_flag = NULL,
		.timeout_ms = ARTFETCH_RESULT_MS,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);
	GFX_clearLayers(LAYER_ALL);
}

typedef struct {
	unsigned long start;
	char stage[16];
	const char* result; // terminal/cancel message once set
	unsigned long result_until;
	const char* title;
	const char* out_png;
	const char* rom;	// the entry's path: HomeArt's key for its pictures
	const char* status; // this fetch's status file (artFetchStatusPath)
	bool landed;		// "done" was read: the art is in
} ArtFetchModalCtx;

static void artFetchModal_render(SDL_Surface* screen, void* vctx) {
	ArtFetchModalCtx* ctx = vctx;
	const char* sub = ctx->result;
	if (!sub) {
		if (strcmp(ctx->stage, "searching") == 0)
			sub = "Searching...";
		else if (strcmp(ctx->stage, "downloading") == 0)
			sub = "Downloading...";
		else if (strcmp(ctx->stage, "saving") == 0)
			sub = "Adding art...";
		else if (strcmp(ctx->stage, "compositing") == 0)
			sub = "Building mix...";
		else
			sub = "Starting...";
	}
	GFX_clear(screen);
	UI_renderLoadingOverlay(screen, ctx->title, sub);
}

static int artFetchModal_handle(void* vctx) {
	ArtFetchModalCtx* ctx = vctx;
	unsigned long now = SDL_GetTicks();

	if (!ctx->result) {
		if (PAD_justPressed(BTN_B)) {
			ctx->result = "Cancelled";
		} else {
			char status[32] = "";
			getFile((char*)ctx->status, status, sizeof(status));
			char* nl = strchr(status, '\n');
			if (nl)
				*nl = '\0';

			if (strcmp(status, "done") == 0) {
				ArtFetch_landed(ctx->rom, ctx->out_png);
				ctx->landed = true;
				ctx->result = "Artwork added";
			} else if (strcmp(status, "notfound") == 0) {
				ctx->result = "No art found";
			} else if (strcmp(status, "error") == 0) {
				ctx->result = "Art fetch failed";
			} else if (now - ctx->start > ARTFETCH_TIMEOUT_MS) {
				ctx->result = "Art fetch timed out";
			} else if (status[0] && strcmp(status, ctx->stage) != 0) {
				snprintf(ctx->stage, sizeof(ctx->stage), "%s", status);
				return UI_MODAL_DIRTY;
			}
		}
		if (ctx->result) {
			ctx->result_until = now + ARTFETCH_RESULT_MS;
			return UI_MODAL_DIRTY;
		}
	} else if (now >= ctx->result_until) {
		return 0;
	}
	return UI_MODAL_CONTINUE;
}

// Blocking box-art fetch modal. Shows staged progress while the spawned scraper
// runs, polling the status file each frame; B cancels (the background scraper is
// left to finish on its own, watched by ArtFetch_poll so its art shows if it lands).
// On "done" the thumbnail cache is invalidated so the game list reloads the new
// art when the modal closes (nextui.c marks the list dirty after OptionsMenu_run).
static void artFetchModal(const char* game_name, const char* rom, const char* out_png, const char* status) {
	char title[256];
	artFetchTitle(game_name, title, sizeof(title));
	ArtFetchModalCtx ctx = {
		.start = SDL_GetTicks(),
		.stage = "starting",
		.title = title,
		.out_png = out_png,
		.rom = rom,
		.status = status,
	};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = artFetchModal_render,
		.handle = artFetchModal_handle,
		.ctx = &ctx,
		.quit_flag = NULL,
		.timeout_ms = 0,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);

	// a fetch that ended on its own result is over; a cancelled or timed-out one may still land its art
	char last[32] = "";
	getFile((char*)status, last, sizeof(last));
	if (ctx.landed || strncmp(last, "notfound", 8) == 0 || strncmp(last, "error", 5) == 0)
		unlink(status);
	else
		artFetchPark(status, rom, out_png, SDL_GetTicks());
	GFX_clearLayers(LAYER_ALL);
}

// Fetch art: spawn the scraper for this rom behind a blocking progress modal
void ArtFetch_run(Entry* entry) {
	if (entry) {
		char af_rom[MAX_PATH], af_out[MAX_PATH], af_tag[MAX_PATH];
		if (!ArtFetch_target(entry, af_rom, af_out, af_tag))
			return;
		if (!Wifi_isConnected()) {
			artFetchNotice(entry->name, "Connect to WiFi to fetch art");
			return;
		}
		char status[MAX_PATH];
		artFetchStatusPath(status, sizeof(status));
		AutoArt_stop();
		putFile(status, "starting");
		openArtFetch(af_rom, af_out, af_tag, status);
		artFetchModal(entry->name, entry->path, af_out, status); // blocking modal until done/cancel/timeout
	}
}
