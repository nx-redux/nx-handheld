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
#include "ui_buttonhintbar.h"
#include "utils.h"
#include "ui_list.h"
#include "ui_image.h"
#include "ui_menubar.h"
#include "ui_emptystate.h"
#include "ui_font.h"
#include "ui_list_layout.h"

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

// Wrap text into at most max_lines lines (the last one ellipsized) in buf; lines[] points into buf. Returns the
// line count (0 for empty text).
static int rat_wrap_lines(TTF_Font* f, const char* text, int max_w, int max_lines, char* buf, size_t n,
						  char** lines) {
	if (!f || !text || !text[0])
		return 0;
	snprintf(buf, n, "%s", text);
	GFX_wrapText(f, buf, max_w, max_lines);
	int count = 0;
	char* cur = buf;
	while (cur && count < max_lines) {
		lines[count++] = cur;
		char* nl = strchr(cur, '\n');
		if (nl) {
			*nl = '\0';
			cur = nl + 1;
		} else {
			cur = NULL;
		}
	}
	return count;
}

// Draw lines centred on the screen, each in a line box of box px (the glyphs centred in it). Returns the y
// under the last box.
static int rat_draw_lines(SDL_Surface* screen, TTF_Font* f, char** lines, int count, int box, SDL_Color color,
						  int y) {
	for (int i = 0; i < count; i++) {
		SDL_Surface* s = f ? GFX_renderText(f, lines[i], color) : NULL;
		if (s) {
			SDL_BlitSurface(s, NULL, screen,
							&(SDL_Rect){(screen->w - s->w) / 2, y + (box - TTF_FontHeight(f)) / 2});
			SDL_FreeSurface(s);
		}
		y += box;
	}
	return y;
}

#define RAT_DETAIL_INFO_MAX 4
#define RAT_DETAIL_DESC_LINES 8

// Full page for one achievement (LIST-LAYOUT §10.6 "Achievement page"): the standard page title
// ("RetroAchievements | <game>" + " (u/t)"), then a centred column: the badge, 10 dp, the name (headline,
// bold), 4 dp, the description (secondary, white), 8 dp, the info lines (points, state, unlock rate, type;
// secondary, grey), lines 1.2 x their size. The text keeps its size and the badge takes the height left, 40 to
// 96 dp; only if even a 40 dp badge doesn't fit does the page scroll (UP/DOWN). LEFT/RIGHT flips between
// achievements, B goes back. All from the offline cache. Returns the achievement shown last (the list
// selects it).
static int rat_show_achievement_detail(SDL_Surface* screen, const char* badge_dir, RAT_Achievement* achs, int count,
									   int start, const char* title, const char* suffix) {
	int i = start;
	int offset = 0; // scroll offset when the column doesn't fit
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	int show = 1;
	SDL_Surface* cached_badge = NULL;
	int cached_badge_idx = -1;
	int cached_badge_size = 0;
	while (show) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justPressed(BTN_B)) {
			show = 0;
		} else if (PAD_justPressed(BTN_LEFT) || PAD_justRepeated(BTN_LEFT)) {
			i = (i - 1 + count) % count;
			offset = 0;
			dirty = true;
		} else if (PAD_justPressed(BTN_RIGHT) || PAD_justRepeated(BTN_RIGHT)) {
			i = (i + 1) % count;
			offset = 0;
			dirty = true;
		} else if (PAD_justRepeated(BTN_UP) && offset > 0) {
			offset -= UI_textRolePx(UI_TEXT_SECONDARY);
			if (offset < 0)
				offset = 0;
			dirty = true;
		} else if (PAD_justRepeated(BTN_DOWN)) {
			offset += UI_textRolePx(UI_TEXT_SECONDARY); // clamped below
			dirty = true;
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			RAT_Achievement* a = &achs[i];

			GFX_clear(screen);
			UI_renderMenuBarAt(screen, title, suffix, NULL, -1, true, false);

			// the band: the title's letters to the hint icons, 16 dp in (the detail-page margin); scroll fades over
			// its top and bottom
			int strip = NX_DP(16);
			int band_top = UI_pageTitleBandTop() + strip;
			int band_bottom = UI_buttonHintIconTop(screen->h) - strip;
			int band_h = band_bottom - band_top;
			int text_w = screen->w - 2 * NX_DP(24);

			// the text column (each role's font fetched where it's measured; UIFont pointers stay valid while
			// only these two sizes are in use)
			int name_box = (int)(UI_textRolePx(UI_TEXT_HEADLINE) * 1.2f + 0.5f);
			int sec_box = (int)(UI_textRolePx(UI_TEXT_SECONDARY) * 1.2f + 0.5f);
			char name_buf[256], desc_buf[512];
			char* name_lines[2];
			char* desc_lines[RAT_DETAIL_DESC_LINES];
			int n_name = rat_wrap_lines(UI_textRole(UI_TEXT_HEADLINE, true), a->title, text_w, 2, name_buf,
										sizeof(name_buf), name_lines);
			int n_desc = rat_wrap_lines(UI_textRole(UI_TEXT_SECONDARY, false), a->description, text_w,
										RAT_DETAIL_DESC_LINES, desc_buf, sizeof(desc_buf), desc_lines);

			char info[RAT_DETAIL_INFO_MAX][96];
			int n_info = 0;
			snprintf(info[n_info++], sizeof(info[0]), a->points == 1 ? "1 point" : "%u points", a->points);
			// locked or not is the achievement's state (as the badge below); the time only dates an unlock
			if (a->state != RAT_ACH_LOCKED) {
				const char* pending = a->state == RAT_ACH_PENDING ? " (pending sync)" : "";
				if (a->unlock_time > 0) {
					struct tm tm;
					localtime_r(&a->unlock_time, &tm);
					char tbuf[64];
					strftime(tbuf, sizeof(tbuf), "%B %d %Y, %I:%M%p", &tm);
					snprintf(info[n_info++], sizeof(info[0]), "Unlocked %s%s", tbuf, pending);
				} else {
					snprintf(info[n_info++], sizeof(info[0]), "Unlocked%s", pending);
				}
			} else {
				snprintf(info[n_info++], sizeof(info[0]), "Locked");
			}
			if (a->rarity > 0)
				snprintf(info[n_info++], sizeof(info[0]), "%.2f%% unlock rate", a->rarity);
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
				snprintf(info[n_info++], sizeof(info[0]), "%s", type_str);

			int text_h = NX_DP(10) + n_name * name_box;
			if (n_desc)
				text_h += NX_DP(4) + n_desc * sec_box;
			text_h += NX_DP(8) + n_info * sec_box;

			int badge_size = UI_detailBadgeSize(band_h, text_h, NX_DP(40), NX_DP(96));
			int total_h = badge_size + text_h;
			int max_offset = total_h > band_h ? total_h - band_h : 0;
			if (offset > max_offset)
				offset = max_offset;
			int y = total_h <= band_h ? band_top + (band_h - total_h) / 2 : band_top - offset;

			SDL_Rect old_clip;
			SDL_GetClipRect(screen, &old_clip);
			SDL_SetClipRect(screen, &(SDL_Rect){0, band_top, screen->w, band_h});

			if (cached_badge_idx != i || cached_badge_size != badge_size) {
				if (cached_badge) {
					SDL_FreeSurface(cached_badge);
					cached_badge = NULL;
				}
				char bp[1024];
				rat_badge_path(badge_dir, a->badge_name, a->state == RAT_ACH_LOCKED, bp, sizeof(bp));
				cached_badge = UI_loadRoundedImage(bp, badge_size, badge_size / 2);
				if (!cached_badge) {
					rat_badge_path(badge_dir, a->badge_name, a->state != RAT_ACH_LOCKED, bp, sizeof(bp));
					cached_badge = UI_loadRoundedImage(bp, badge_size, badge_size / 2);
				}
				cached_badge_idx = i;
				cached_badge_size = badge_size;
			}
			if (cached_badge)
				SDL_BlitSurface(cached_badge, NULL, screen, &(SDL_Rect){(screen->w - badge_size) / 2, y});
			y += badge_size + NX_DP(10);

			y = rat_draw_lines(screen, UI_textRole(UI_TEXT_HEADLINE, true), name_lines, n_name, name_box,
							   COLOR_WHITE, y);
			TTF_Font* sec = UI_textRole(UI_TEXT_SECONDARY, false);
			if (n_desc)
				y = rat_draw_lines(screen, sec, desc_lines, n_desc, sec_box, COLOR_WHITE, y + NX_DP(4));
			char* info_lines[RAT_DETAIL_INFO_MAX];
			for (int k = 0; k < n_info; k++)
				info_lines[k] = info[k];
			rat_draw_lines(screen, sec, info_lines, n_info, sec_box, COLOR_GRAY, y + NX_DP(8));

			SDL_SetClipRect(screen, &old_clip);
			if (max_offset > 0)
				UI_renderScrollFades(screen, 0, band_top, screen->w, band_h, offset > 0, offset < max_offset);

			if (count > 1)
				UI_renderButtonHintBar(screen, (char*[]){"LEFT/RIGHT", "PREV/NEXT", "B", "BACK", NULL});
			else
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	if (cached_badge)
		SDL_FreeSurface(cached_badge);
	return i;
}

// ---------------- achievements screen (one game) ----------------

// The rich-row layout shared by the achievements list and the games list (LIST-LAYOUT §10.2): 1.5 x pill rows
// rounded to whole rows in the band under the title, half-row margin strips.
static ListLayout rat_rich_layout(SDL_Surface* screen) {
	ListLayout layout = UI_calcListLayout(screen);
	int row_h = UI_listFitRowHeight(layout.avail_bottom - layout.avail_top, SCALE1(PILL_SIZE) * 3 / 2);
	UI_listLayoutSetRowHeight(&layout, row_h, 0);
	if (layout.items_per_page < 1)
		layout.items_per_page = 1;
	return layout;
}

// Draw one rich row: the capsule (selected), the round thumbnail, the title and the second line (in color).
static void rat_render_rich_row(SDL_Surface* screen, const ListLayout* layout, SDL_Surface* thumb,
								const char* title, const char* sub, SDL_Color sub_color, int y, bool sel) {
	RichRowPos pos = UI_renderRichRow(screen, layout, title, sub, y, sel);
	if (thumb)
		SDL_BlitScaled(thumb, NULL, screen, &(SDL_Rect){pos.image_x, pos.image_y, pos.image_size, pos.image_size});
	// the full title: the text clip (UI_renderListItemText) cuts it at the capsule's text end
	TTF_Font* title_font = UIFont_getPx(pos.title_px, false);
	if (title_font)
		UI_renderListItemText(screen, NULL, title, title_font, pos.text_x, pos.title_y, pos.text_max_width, sel);
	TTF_Font* second_font = UIFont_getPx(pos.second_px, false);
	SDL_Surface* s = second_font ? GFX_renderText(second_font, sub, sel ? UI_getListTextColor(true) : sub_color) : NULL;
	if (s) {
		SDL_Rect src = {0, 0, s->w > pos.text_max_width ? pos.text_max_width : s->w, s->h};
		SDL_BlitSurface(s, &src, screen, &(SDL_Rect){pos.text_x, pos.second_y});
		SDL_FreeSurface(s);
	}
}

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

// The round thumbnails of a list, decoded as they are needed: a row's before it is drawn, the others one per idle
// frame, so opening a long list doesn't wait for all of them.
typedef struct {
	SDL_Surface** surfs;
	bool* tried; // a missing picture is looked for once
	int count;
	int next; // every row before it was tried
	SDL_Surface* (*load)(const void* ctx, int i);
	const void* ctx;
} RatThumbs;

static void rat_thumbs_init(RatThumbs* t, int count, SDL_Surface* (*load)(const void* ctx, int i), const void* ctx) {
	*t = (RatThumbs){.count = count, .load = load, .ctx = ctx};
	if (count <= 0)
		return;
	t->surfs = calloc(count, sizeof(*t->surfs));
	t->tried = calloc(count, sizeof(*t->tried));
}

static SDL_Surface* rat_thumbs_get(RatThumbs* t, int i) {
	if (!t->surfs || !t->tried)
		return NULL;
	if (!t->tried[i]) {
		t->tried[i] = true;
		t->surfs[i] = t->load(t->ctx, i);
	}
	return t->surfs[i];
}

static void rat_thumbs_idle(RatThumbs* t) {
	while (t->tried && t->next < t->count && t->tried[t->next])
		t->next++;
	if (t->next < t->count)
		rat_thumbs_get(t, t->next);
}

static void rat_thumbs_free(RatThumbs* t) {
	for (int i = 0; t->surfs && i < t->count; i++)
		if (t->surfs[i])
			SDL_FreeSurface(t->surfs[i]);
	free(t->surfs);
	free(t->tried);
}

typedef struct {
	const char* badge_dir;
	const RAT_Achievement* achs;
	int size;
} RatBadgeCtx;

static SDL_Surface* rat_load_badge(const void* ctx, int i) {
	const RatBadgeCtx* c = ctx;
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

typedef struct {
	const RAT_Game* games;
	int size;
} RatArtCtx;

static SDL_Surface* rat_load_game_art(const void* ctx, int i) {
	const RatArtCtx* c = ctx;
	char art_path[1024];
	if (!rat_game_art_path(c->games[i].hash, art_path, sizeof(art_path)))
		return NULL;
	return rat_load_thumb(art_path, c->size);
}

static void rat_show_achievements(SDL_Surface* screen, const RAT_Game* game) {
	RAT_Achievement* achs = NULL;
	int count = RAT_loadAchievements(game, &achs);
	RAT_sortAchievements(achs, count); // honour the sort-order setting

	// No description area (LIST-LAYOUT §10.2): the rows fill the band and A opens the achievement's page
	ListLayout layout = rat_rich_layout(screen);
	int rows_visible = layout.items_per_page;
	int thumb_size = UI_richRowImageSize(layout.item_h);

	char badge_dir[1024];
	rat_badge_dir(game, badge_dir, sizeof(badge_dir));
	RatBadgeCtx badge_ctx = {badge_dir, achs, thumb_size};
	RatThumbs badges;
	rat_thumbs_init(&badges, count, rat_load_badge, &badge_ctx);

	const SDL_Color col_state_unlocked = {130, 220, 130, 255};
	const SDL_Color col_state_pending = {255, 200, 80, 255};
	const SDL_Color col_state_locked = {150, 150, 150, 255};

	int selected = 0, scroll = 0;

	// "RetroAchievements | <game>" with the never-truncated " (u/t)" suffix: only the game title ellipsizes
	char header_title[192];
	char header_count[32];
	UI_pageTitle(header_title, sizeof(header_title), "RetroAchievements", game->title);
	snprintf(header_count, sizeof(header_count), " (%d/%d)", game->unlocked, game->total);

	bool quit = false, dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!quit) {
		GFX_startFrame();
		PAD_poll();

		// wrap around at both ends, like every other list in the firmware
		if (PAD_justRepeated(BTN_DOWN) && count > 0) {
			selected = (selected + 1) % count;
			dirty = true;
		}
		if (PAD_justRepeated(BTN_UP) && count > 0) {
			selected = (selected - 1 + count) % count;
			dirty = true;
		}
		if (PAD_justPressed(BTN_B))
			quit = true;
		if (PAD_justPressed(BTN_A) && count > 0) {
			// LEFT/RIGHT on the page moves the list too: B returns to the last viewed
			selected = rat_show_achievement_detail(screen, badge_dir, achs, count, selected, header_title,
												   header_count);
			PAD_reset(); // the B that closed the detail view is still latched
			dirty = true;
		}

		scroll = UI_scrollKeepClear(selected, scroll, rows_visible, count); // a row clear of the scroll fades

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			GFX_clear(screen);
			UI_renderMenuBarAt(screen, header_title, header_count, NULL, -1, true, false);

			for (int r = 0; r < rows_visible && scroll + r < count; r++) {
				int i = scroll + r;
				int y = layout.list_y + r * layout.item_h;
				const char* state_txt =
					achs[i].state == RAT_ACH_UNLOCKED ? "Unlocked" : achs[i].state == RAT_ACH_PENDING ? "Pending sync"
																									  : "Locked";
				SDL_Color state_col =
					achs[i].state == RAT_ACH_UNLOCKED ? col_state_unlocked : achs[i].state == RAT_ACH_PENDING ? col_state_pending
																											  : col_state_locked;
				char sub[64];
				snprintf(sub, sizeof(sub), "%s - %u pts", state_txt, achs[i].points);
				// row 2 in the achievement's state color
				rat_render_rich_row(screen, &layout, rat_thumbs_get(&badges, i), achs[i].title, sub, state_col, y,
									i == selected);
			}

			UI_renderScrollIndicatorsAt(screen, &layout, scroll, rows_visible, count);

			if (count == 0)
				UI_renderEmptyState(screen, "No achievements cached",
									"Data downloads when this game is played online", NULL);

			if (count > 0)
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "DETAILS", NULL});
			GFX_flip(screen);
			dirty = false;
		} else {
			rat_thumbs_idle(&badges);
			GFX_sync();
		}
	}

	rat_thumbs_free(&badges);
	free(achs);
}

// ---------------- games list ----------------

void RATBrowser_run(SDL_Surface* screen) {
	RAT_Game* games = NULL;
	int count = RAT_listGames(&games);

	ListLayout layout = rat_rich_layout(screen);
	int rows_visible = layout.items_per_page;
	int thumb_size = UI_richRowImageSize(layout.item_h);

	RatArtCtx art_ctx = {games, thumb_size};
	RatThumbs arts;
	rat_thumbs_init(&arts, count, rat_load_game_art, &art_ctx);

	const SDL_Color col_sub = {180, 180, 180, 255};
	const SDL_Color col_pending = {255, 200, 80, 255};

	int selected = 0, scroll = 0;

	bool quit = false, dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	while (!quit) {
		GFX_startFrame();
		PAD_poll();

		// wrap around at both ends, like every other list in the firmware
		if (PAD_justRepeated(BTN_DOWN) && count > 0) {
			selected = (selected + 1) % count;
			dirty = true;
		}
		if (PAD_justRepeated(BTN_UP) && count > 0) {
			selected = (selected - 1 + count) % count;
			dirty = true;
		}
		if (PAD_justPressed(BTN_B))
			quit = true;
		if (PAD_justPressed(BTN_A) && count > 0) {
			rat_show_achievements(screen, &games[selected]);
			dirty = true;
		}

		scroll = UI_scrollKeepClear(selected, scroll, rows_visible, count); // a row clear of the scroll fades

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			GFX_clear(screen);
			UI_renderMenuBar(screen, "RetroAchievements | Games");

			for (int r = 0; r < rows_visible && scroll + r < count; r++) {
				int i = scroll + r;
				int y = layout.list_y + r * layout.item_h;
				char sub[96];
				if (games[i].pending > 0)
					snprintf(sub, sizeof(sub), "%d/%d unlocked - %d pending sync",
							 games[i].unlocked, games[i].total, games[i].pending);
				else
					snprintf(sub, sizeof(sub), "%d/%d unlocked", games[i].unlocked, games[i].total);
				// row 2 yellow while sync is pending
				rat_render_rich_row(screen, &layout, rat_thumbs_get(&arts, i), games[i].title, sub,
									games[i].pending > 0 ? col_pending : col_sub, y, i == selected);
			}

			UI_renderScrollIndicatorsAt(screen, &layout, scroll, rows_visible, count);

			if (count == 0)
				UI_renderEmptyState(screen, "No cached games",
									"Play online once or download game data in Settings", NULL);
			else
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "OPEN", NULL});
			GFX_flip(screen);
			dirty = false;
		} else {
			rat_thumbs_idle(&arts);
			GFX_sync();
		}
	}

	rat_thumbs_free(&arts);
	free(games);
}
