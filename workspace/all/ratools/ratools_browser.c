#include "ratools_browser.h"

#include <libgen.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <rcheevos/rc_api_runtime.h> // RC_ACHIEVEMENT_TYPE_*

#include "api.h"
#include "defines.h"
#include "image_load.h"
#include "ra_offline.h" // RA_Offline_getGameRomPath
#include "ra_badge_path.h"
#include "ra_paths.h"
#include "ratools_data.h"
#include "utils.h"
#include "ui_detailcard.h"
#include "ui_image.h"
#include "ui_menubar.h"
#include "ui_richlistview.h"

// The game's badge folder (ra_badge_path.h): in the console folder of the rom it was last played or
// downloaded from (rom.txt), or the fallback folder when there is no record or that rom is gone. Empty for
// game id 0, which has no badges.
static void rat_badge_dir(const RAT_Game* game, char* buf, size_t n) {
	char rom_path[1024];
	struct stat st;
	if (!RA_Offline_getGameRomPath(game->hash, rom_path, sizeof(rom_path)) || stat(rom_path, &st) != 0)
		rom_path[0] = '\0';
	RA_BadgePath_dir(RA_BADGE_CACHE_DIR, rom_path, game->game_id, buf, n);
}

// One badge file in a folder from rat_badge_dir(); empty (loads no image) when there is no folder
static void rat_badge_path(const char* badge_dir, const char* badge_name, bool locked, char* buf, size_t n) {
	RA_BadgePath_inDir(badge_dir, badge_name, locked, buf, n);
}

// A game's picture for its round thumbnail, from its recorded rom path.
static bool rat_game_art_path(const char* game_hash, char* out, size_t out_size) {
	char rom_path[512];
	if (!RA_Offline_getGameRomPath(game_hash, rom_path, sizeof(rom_path)))
		return false;

	ROM_findThumbArt(rom_path, out, out_size);
	return true; // a missing file just means no image (loader returns NULL)
}

// ---------------- achievement detail (one achievement) ----------------

typedef struct {
	const char* badge_dir;
	const RAT_Achievement* achs;
	// the badge last asked for, kept until the achievement or its size changes
	SDL_Surface* badge;
	int badge_idx, badge_size;
	int shown; // the achievement the card was last filled for
} RatDetailCtx;

static SDL_Surface* rat_detail_badge(void* vctx, int size) {
	RatDetailCtx* c = vctx;
	if (c->badge_idx == c->shown && c->badge_size == size)
		return c->badge;
	if (c->badge)
		SDL_FreeSurface(c->badge);
	const RAT_Achievement* a = &c->achs[c->shown];
	char bp[1024];
	rat_badge_path(c->badge_dir, a->badge_name, a->state == RAT_ACH_LOCKED, bp, sizeof(bp));
	c->badge = UI_loadRoundedImage(bp, size, size / 2);
	if (!c->badge) {
		rat_badge_path(c->badge_dir, a->badge_name, a->state != RAT_ACH_LOCKED, bp, sizeof(bp));
		c->badge = UI_loadRoundedImage(bp, size, size / 2);
	}
	c->badge_idx = c->shown;
	c->badge_size = size;
	return c->badge;
}

// The badge, the name, the description and the info lines: points, state, unlock rate, type.
static void rat_detail_fill(void* vctx, int i, UIDetailCard* out) {
	RatDetailCtx* c = vctx;
	const RAT_Achievement* a = &c->achs[i];
	c->shown = i;

	static char info[4][96];
	int n = 0;
	snprintf(info[n++], sizeof(info[0]), a->points == 1 ? "1 point" : "%u points", a->points);
	// locked or not is the achievement's state (as the badge); the time only dates an unlock
	if (a->state != RAT_ACH_LOCKED) {
		const char* pending = a->state == RAT_ACH_PENDING ? " (pending sync)" : "";
		if (a->unlock_time > 0) {
			struct tm tm;
			localtime_r(&a->unlock_time, &tm);
			char tbuf[64];
			strftime(tbuf, sizeof(tbuf), "%B %d %Y, %I:%M%p", &tm);
			snprintf(info[n++], sizeof(info[0]), "Unlocked %s%s", tbuf, pending);
		} else {
			snprintf(info[n++], sizeof(info[0]), "Unlocked%s", pending);
		}
	} else {
		snprintf(info[n++], sizeof(info[0]), "Locked");
	}
	if (a->rarity > 0)
		snprintf(info[n++], sizeof(info[0]), "%.2f%% unlock rate", a->rarity);
	const char* type_str = NULL;
	switch (a->type) {
	case RC_ACHIEVEMENT_TYPE_MISSABLE:
		type_str = "Missable";
		break;
	case RC_ACHIEVEMENT_TYPE_PROGRESSION:
		type_str = "Progression";
		break;
	case RC_ACHIEVEMENT_TYPE_WIN:
		type_str = "Win Condition";
		break;
	default:
		break;
	}
	if (type_str)
		snprintf(info[n++], sizeof(info[0]), "%s", type_str);

	out->picture = rat_detail_badge;
	out->ctx = c;
	out->heading = a->title;
	out->body = a->description;
	for (int k = 0; k < n; k++)
		out->info[k] = info[k];
	out->info_count = n;
}

// Full page for one achievement (LIST-LAYOUT §10.6 "Achievement page"), titled "RetroAchievements | <game>" +
// " (u/t)", all from the offline cache. LEFT/RIGHT flips between achievements. Returns the one shown last (the list
// selects it).
static int rat_show_achievement_detail(SDL_Surface* screen, const char* badge_dir, RAT_Achievement* achs, int count,
									   int start, const char* title, const char* suffix) {
	RatDetailCtx ctx = {.badge_dir = badge_dir, .achs = achs, .badge_idx = -1};
	int last = UI_runTextDetailModal(screen, &(UITextDetailOpts){
												 .title = title,
												 .suffix = suffix,
												 .count = count,
												 .start = start,
												 .fill = rat_detail_fill,
												 .ctx = &ctx,
											 });
	if (ctx.badge)
		SDL_FreeSurface(ctx.badge);
	return last;
}

// ---------------- achievements screen (one game) ----------------

// Load a rich row's round thumbnail (NULL when missing): centre-cropped, over a neutral dark disc so art with
// transparent areas (mix images) still fills the circle, with an anti-aliased mask on the final surface. Image_load:
// a game's art may be a WebP; the badges are PNGs.
static SDL_Surface* rat_load_thumb(const char* path, int size) {
	SDL_Surface* raw = Image_load(path);
	if (!raw)
		return NULL;
	SDL_Surface* thumb = UI_circleThumbFromSurface(raw, size, (SDL_Color){0x26, 0x26, 0x26, 255});
	SDL_FreeSurface(raw);
	return thumb;
}

typedef struct {
	const char* badge_dir;
	const RAT_Achievement* achs;
	int size;
	UIThumbCache badges;
} RatAchList;

static SDL_Surface* rat_load_badge(void* ctx, int i) {
	const RatAchList* c = ctx;
	const RAT_Achievement* a = &c->achs[i];
	char p[1024];
	// unlocked/pending show the colored badge, locked the grey one
	rat_badge_path(c->badge_dir, a->badge_name, a->state == RAT_ACH_LOCKED, p, sizeof(p));
	SDL_Surface* badge = rat_load_thumb(p, c->size);
	if (!badge) { // fall back to the other variant if only one is cached
		rat_badge_path(c->badge_dir, a->badge_name, a->state != RAT_ACH_LOCKED, p, sizeof(p));
		badge = rat_load_thumb(p, c->size);
	}
	return badge;
}

static void rat_ach_row(void* ctx, int i, UIRichListRow* out) {
	RatAchList* c = ctx;
	const RAT_Achievement* a = &c->achs[i];
	static char sub[64];
	const char* state_txt = "Locked";
	SDL_Color state_col = {150, 150, 150, 255};
	if (a->state == RAT_ACH_UNLOCKED) {
		state_txt = "Unlocked";
		state_col = (SDL_Color){130, 220, 130, 255};
	} else if (a->state == RAT_ACH_PENDING) {
		state_txt = "Pending sync";
		state_col = (SDL_Color){255, 200, 80, 255};
	}
	snprintf(sub, sizeof(sub), "%s - %u pts", state_txt, a->points);
	out->title = a->title;
	out->spans[0] = (UIRichSpan){sub, state_col}; // row 2 in the achievement's state color
	out->thumb = UI_thumbCacheGet(&c->badges, i);
}

static void rat_show_achievements(SDL_Surface* screen, const RAT_Game* game) {
	RAT_Achievement* achs = NULL;
	int count = RAT_loadAchievements(game, &achs);
	RAT_sortAchievements(achs, count); // honour the sort-order setting

	char badge_dir[1024];
	rat_badge_dir(game, badge_dir, sizeof(badge_dir));
	RatAchList list = {.badge_dir = badge_dir, .achs = achs, .size = UI_richListViewThumbSize(UI_RICHLIST_FIT, screen)};
	UI_thumbCacheInit(&list.badges, count, rat_load_badge, &list);

	// "RetroAchievements | <game>" with the never-truncated " (u/t)" suffix: only the game title ellipsizes
	char header_title[192];
	char header_count[32];
	UI_pageTitle(header_title, sizeof(header_title), "RetroAchievements", game->title);
	snprintf(header_count, sizeof(header_count), " (%d/%d)", game->unlocked, game->total);

	// No description area (LIST-LAYOUT §10.2): the rows fill the band and A opens the achievement's page
	char* hints[] = {"B", "BACK", "A", "DETAILS", NULL};
	UIRichListView view = {
		.get_row = rat_ach_row,
		.ctx = &list,
		.empty_title = "No achievements cached",
		.empty_subtitle = "Data downloads when this game is played online",
		.hint_pairs = hints,
	};
	UI_richListViewReset(&view, count, achs);

	bool quit = false, dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!quit) {
		GFX_startFrame();
		PAD_poll();

		ListViewAction act = UI_richListViewHandleInput(&view);
		if (act.type == LISTVIEW_BACK) {
			quit = true;
		} else if (act.type == LISTVIEW_ACTIVATED) {
			// LEFT/RIGHT on the page moves the list too: B returns to the last viewed
			view.selected = rat_show_achievement_detail(screen, badge_dir, achs, count, act.index, header_title,
														header_count);
			dirty = true;
		}
		if (UI_richListViewBusy(&view))
			dirty = true;

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			GFX_clear(screen);
			UI_renderMenuBarAt(screen, header_title, header_count, NULL, -1, true, false);
			UI_richListViewRender(&view, screen);
			GFX_flip(screen);
			dirty = false;
		} else {
			UI_richListViewTickIdle(&view);
			UI_thumbCacheTickIdle(&list.badges);
			GFX_sync();
		}
	}

	UI_thumbCacheFree(&list.badges);
	free(achs);
}

// ---------------- games list ----------------

typedef struct {
	const RAT_Game* games;
	int size;
	UIThumbCache arts;
} RatGameList;

static SDL_Surface* rat_load_game_art(void* ctx, int i) {
	const RatGameList* c = ctx;
	char art_path[1024];
	if (!rat_game_art_path(c->games[i].hash, art_path, sizeof(art_path)))
		return NULL;
	return rat_load_thumb(art_path, c->size);
}

static void rat_game_row(void* ctx, int i, UIRichListRow* out) {
	RatGameList* c = ctx;
	const RAT_Game* g = &c->games[i];
	static char sub[96];
	SDL_Color col = {180, 180, 180, 255};
	if (g->pending > 0) {
		snprintf(sub, sizeof(sub), "%d/%d unlocked - %d pending sync", g->unlocked, g->total, g->pending);
		col = (SDL_Color){255, 200, 80, 255}; // yellow while sync is pending
	} else {
		snprintf(sub, sizeof(sub), "%d/%d unlocked", g->unlocked, g->total);
	}
	out->title = g->title;
	out->spans[0] = (UIRichSpan){sub, col};
	out->thumb = UI_thumbCacheGet(&c->arts, i);
}

void RATBrowser_run(SDL_Surface* screen) {
	RAT_Game* games = NULL;
	int count = RAT_listGames(&games);

	RatGameList list = {.games = games, .size = UI_richListViewThumbSize(UI_RICHLIST_FIT, screen)};
	UI_thumbCacheInit(&list.arts, count, rat_load_game_art, &list);

	char* hints[] = {"B", "BACK", "A", "OPEN", NULL};
	UIRichListView view = {
		.title = "RetroAchievements | Games",
		.get_row = rat_game_row,
		.ctx = &list,
		.empty_title = "No cached games",
		.empty_subtitle = "Play online once or download game data in Settings",
		.hint_pairs = hints,
	};
	UI_richListViewReset(&view, count, games);

	bool quit = false, dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!quit) {
		GFX_startFrame();
		PAD_poll();

		ListViewAction act = UI_richListViewHandleInput(&view);
		if (act.type == LISTVIEW_BACK) {
			quit = true;
		} else if (act.type == LISTVIEW_ACTIVATED) {
			rat_show_achievements(screen, &games[act.index]);
			dirty = true;
		}
		if (UI_richListViewBusy(&view))
			dirty = true;

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			GFX_clear(screen);
			UI_richListViewRender(&view, screen);
			GFX_flip(screen);
			dirty = false;
		} else {
			UI_richListViewTickIdle(&view);
			UI_thumbCacheTickIdle(&list.arts);
			GFX_sync();
		}
	}

	UI_thumbCacheFree(&list.arts);
	free(games);
}
