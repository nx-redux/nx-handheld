// Home's Grid drawn (home.c builds it: the items, the focus, the page's scroll): each tile's cached card at the
// scroll, crossfading between looks, with the selection ring; the name line under the top row, rendered into a
// surface of its own when its text changes; the grounds and fades laid over the tiles. tileText, an item's name and
// reason, is the Carousel caption's too.

#include "home_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "config.h"
#include "defines.h"
#include "home_bar.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_name.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "home_strip.h"
#include "ui_fade.h"
#include "ui_font.h"
#include "ui_scale.h"
#include "ui_text_sizes.h"
#include "view_common.h"

// A Grid tile's card.
static CardKind gridCardKind(const HomeTile* t) {
	switch (t->kind) {
	case HOME_TILE_GAME:
		return CARD_GAME;
	case HOME_TILE_SHELF:
		return CARD_SHELF;
	case HOME_TILE_MONTH:
		return CARD_MONTH;
	case HOME_TILE_MOST:
		return CARD_MOST;
	default:
		return cont ? CARD_CONTINUE : CARD_PICK;
	}
}

// Tile i's look with the selection on sel (on_bar: the bar's tools hold the focus, so no grid row does): a game
// picture's grey level (Appearance > Unselected art; game art only), This month lit while selected, Pick a game lit.
static int gridLook(int i, int sel, bool on_bar) {
	CardKind k = gridCardKind(&grid.tiles[i]);
	bool selected = !on_bar && i == sel;
	if (k == CARD_PICK)
		return 1;
	if (k == CARD_MONTH)
		return selected;
	bool in_row = !on_bar && sel >= 0 && sel < grid.n && grid.row[i] == grid.row[sel];
	return HomeGrid_artLevel(CFG_getUnselectedArt(), selected, in_row);
}

// Tile i at the page's scroll, inside dst's clip rect: its look, crossfading from the look it had before the last
// move while that fades (every tile whose look changed: the one selected, the one left, the rows gaining or losing
// the selection's row), and the ring on the selection. The size is rounded unscrolled, so a scroll never changes it
// (a new size would be composed again).
static void drawGridTile(SDL_Surface* dst, int i, float scroll, bool ring_on) {
	HomeRect pr = grid.tiles[i].r;
	int x0 = (int)lroundf(pr.x), w = (int)lroundf(pr.x + pr.w) - x0;
	int h = (int)lroundf(pr.y + pr.h) - (int)lroundf(pr.y);
	SDL_Rect r = {x0, (int)lroundf(pr.y - scroll), w, h};
	int reach = (int)(HOMEGRID_RING_OUT_DP * pxPerDp() + 0.5f);
	const SDL_Rect* clip = &dst->clip_rect;
	if (w <= 0 || h <= 0 || r.y + h + reach <= clip->y || r.y - reach >= clip->y + clip->h)
		return;
	CardKind kind = gridCardKind(&grid.tiles[i]);
	int ref = grid.tiles[i].ref;
	float p = sel_tw.active ? tweenProgress(&sel_tw, SEL_MS) : 1.0f;
	int look = gridLook(i, grid_sel, bar_focus);
	int old = p < 1.0f ? gridLook(i, grid_prev, grid_prev_bar) : look;
	bool sel_now = !bar_focus && i == grid_sel, sel_was = p < 1.0f && !grid_prev_bar && i == grid_prev;
	float ring_a = sel_now && sel_was ? 1.0f : sel_now ? p
										   : sel_was   ? 1.0f - p
													   : 0.0f;
	if (ring_on && ring_a > 0.0f)
		GridDraw_ring(dst, r, (int)(ring_a * 255 + 0.5f), cardRadius(kind));
	if (old != look) {
		GridDraw_blitOver(dst, cachedCard(kind, ref, w, h, look), cachedCard(kind, ref, w, h, old), r, (int)(p * 255 + 0.5f),
						  0, cardRadius(kind));
		return;
	}
	GridDraw_blit(dst, cachedCard(kind, ref, w, h, look), r, 255, cardRadius(kind));
}

// The top row as nextui drew it this frame (its words and icons on clear pixels), kept to lay back over the scrolled
// grid's ground: the tiles run on under the row.
static SDL_Surface* top_row = NULL;

static void topRowSave(SDL_Surface* dst, int h) {
	if (h <= 0 || h > dst->h || dst->format->BytesPerPixel != 4)
		return;
	if (top_row && (top_row->w != dst->w || top_row->h != h)) {
		SDL_FreeSurface(top_row);
		top_row = NULL;
	}
	if (!top_row)
		top_row = SDL_CreateRGBSurfaceWithFormat(0, dst->w, h, 32, dst->format->format);
	if (!top_row)
		return;
	for (int y = 0; y < h; y++)
		memcpy((Uint8*)top_row->pixels + y * top_row->pitch, (Uint8*)dst->pixels + y * dst->pitch, dst->w * 4);
}

// Shelf game ref's reason as home_name reads it: its shelf, its play time and when it was last played.
void shelfNameIn(int ref, HomeNameIn* in) {
	const HomeShelfGame* g = HomeShelves_game(&shelf_cands, shelf_items[ref]);
	int shelf = shelf_items[ref].shelf;
	in->kind = shelf == HOME_SHELF_MOST_PLAYED ? HOMENAME_MOST_PLAYED
			   : shelf == HOME_SHELF_PICK_UP   ? HOMENAME_PICK_UP
											   : HOMENAME_NOT_STARTED;
	in->seconds = g ? g->seconds : 0;
	in->last = g ? g->last : 0;
}

// An item's text (not a tool's): its name, why it is on Home and, for a game, its console; *path its game's (NULL:
// none, the cards' but Most played's).
void tileText(const HomeTile* t, char* name, size_t nsize, char* reason, size_t rsize, char* console,
			  size_t csize, const char** path_out) {
	name[0] = reason[0] = console[0] = '\0';
	*path_out = NULL;
	HomeNameIn in = {0};
	in.time_shown = CFG_getInfoTime(INFO_PAGE_HOME);
	const char* path = NULL;
	HomeStats st;
	switch (t->kind) {
	case HOME_TILE_CONTINUE:
		if (cont) {
			snprintf(name, nsize, "%s", View_displayName(cont));
			in.kind = HOMENAME_CONTINUE;
			path = cont->path;
		} else {
			snprintf(name, nsize, "%s", HOMENAME_WELCOME);
			in.kind = HOMENAME_PICK;
			in.count = shelf_cands.games > 0 ? shelf_cands.games : -1;
		}
		break;
	case HOME_TILE_GAME:
		if (t->ref < 0 || t->ref >= ngames)
			return;
		snprintf(name, nsize, "%s", View_displayName(games[t->ref]));
		in.kind = HOMENAME_PIN;
		path = games[t->ref]->path;
		break;
	case HOME_TILE_SHELF:
		if (t->ref < 0 || t->ref >= nshelf)
			return;
		snprintf(name, nsize, "%s", View_displayName(shelf_games[t->ref]));
		shelfNameIn(t->ref, &in);
		path = shelf_games[t->ref]->path;
		break;
	case HOME_TILE_MONTH:
		currentStats(&st);
		snprintf(name, nsize, "This month");
		in.kind = HOMENAME_MONTH;
		if (st.ready) {
			in.days_played = HomeStats_daysPlayed(&st);
			in.days_so_far = st.today + 1;
		}
		break;
	case HOME_TILE_MOST:
		currentStats(&st);
		if (st.ready && st.ntop > 0)
			HomeStrip_cleanTitle(st.top[0].title, name, nsize);
		else
			snprintf(name, nsize, PENDING);
		in.kind = HOMENAME_MOST_CARD;
		path = most_entry ? most_entry->path : NULL;
		break;
	case HOME_TILE_ALL: // the card says what it holds
		snprintf(name, nsize, "All games");
		return;
	case HOME_TILE_TOOL:
		return;
	}
	HomeName_reason(&in, time(NULL), reason, rsize);
	if (path)
		HomeName_console(path, ROMS_PATH, console, csize);
	*path_out = path;
}

// The name line's text, from the focused item (or the bar's tool, or "+N"): the name, the reason and, for a game, its
// console.
static void nameLineText(char* name, size_t nsize, char* reason, size_t rsize, char* console, size_t csize) {
	name[0] = reason[0] = console[0] = '\0';
	if (bar_focus) {
		HomeNameIn in = {0};
		int t = HomeBar_tool(&bar, bar_place);
		if (t >= 0 && t < ntools) {
			snprintf(name, nsize, "%s", View_displayName(tools[t]));
			in.kind = HOMENAME_TOOL;
		} else {
			snprintf(name, nsize, "Pinned tools");
			in.kind = HOMENAME_MORE_TOOLS;
			in.count = bar.more;
		}
		HomeName_reason(&in, time(NULL), reason, rsize);
		return;
	}
	const HomeTile* t = focusedTile();
	const char* path;
	if (t)
		tileText(t, name, nsize, reason, rsize, console, csize, &path);
}

static SDL_Surface* name_surf = NULL;
static Uint32 name_key = 0;

// The name line under the top row, rendered into its own surface when its text changes. Two lines (the small screen):
// the name in the accent on its row over the reason in grey; one line: the name, then " · " and the console and the
// reason in grey at the name's size, the name keeping at least half the room when both don't fit (HomeName_fit), the
// facts then whole or the reason alone.
static void drawNameLine(SDL_Surface* dst) {
	char name[256], reason[128], console[128];
	nameLineText(name, sizeof(name), reason, sizeof(reason), console, sizeof(console));
	UIDevice dev = UIScale_deviceIndex(UI_DEVICE_NAME);
	int name_px = (int)TextPx_for(TEXT_HOME_NAME, dev), reason_px = (int)TextPx_for(TEXT_HOME_REASON, dev);
	bool two = grid.reason_row > 0;
	int top = (int)lroundf(grid.name_top), h = (int)lroundf(grid.name_foot) - top;
	int x = Home_edgePx(), room = dst->w - 2 * x;
	if (h <= 0 || room <= 0)
		return;
	SDL_Color acc = cardBg(true);
	Uint32 key = 2166136261u;
	key = fnvStr(key, name);
	key = fnvStr(key, reason);
	key = fnvStr(key, console);
	int v[6] = {name_px, reason_px, dst->w, h, two, (int)accentRgb()};
	key = View_fnv(key, v, sizeof(v));
	if (!name_surf || name_key != key || name_surf->w != dst->w || name_surf->h != h) {
		if (name_surf && (name_surf->w != dst->w || name_surf->h != h)) {
			SDL_FreeSurface(name_surf);
			name_surf = NULL;
		}
		if (!name_surf)
			name_surf = SDL_CreateRGBSurfaceWithFormat(0, dst->w, h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!name_surf)
			return;
		SDL_FillRect(name_surf, NULL, 0);
		char line[LINE_MAX];
		int name_row = (int)lroundf(grid.name_row);
		TTF_Font* f = UIFont_getPx(name_px, false);
		if (two) {
			ellipsize(f, name, line, room);
			drawInLine(name_surf, f, line, acc, x, 0, name_row);
			f = UIFont_getPx(reason_px, false);
			ellipsize(f, reason, line, room);
			drawInLine(name_surf, f, line, C_GREY, x, name_row, (int)lroundf(grid.reason_row));
		} else if (f) {
			char facts[256];
			if (console[0] && reason[0])
				snprintf(facts, sizeof(facts), "%s%s%s", console, HOMENAME_SEP, reason);
			else
				snprintf(facts, sizeof(facts), "%s", console[0] ? console : reason);
			const char* short_facts = reason[0] ? reason : facts;
			int sep_w = textW(f, HOMENAME_SEP);
			HomeNameFit fit = HomeName_fit(textW(f, name), sep_w, facts[0] ? textW(f, facts) : 0,
										   short_facts[0] ? textW(f, short_facts) : 0, room);
			ellipsize(f, name, line, fit.name_w);
			drawInLine(name_surf, f, line, acc, x, 0, name_row);
			int nx = x + textW(f, line);
			if (fit.facts_w > 0 && facts[0]) {
				drawInLine(name_surf, f, HOMENAME_SEP, C_GREY, nx, 0, name_row);
				ellipsize(f, fit.whole ? facts : short_facts, line, fit.facts_w);
				drawInLine(name_surf, f, line, C_GREY, nx + sep_w, 0, name_row);
			}
		}
		name_key = key;
	}
	GridDraw_overPremul(name_surf, dst, 0, top);
}

void gridSurfacesFree(void) {
	if (top_row)
		SDL_FreeSurface(top_row);
	top_row = NULL;
	if (name_surf)
		SDL_FreeSurface(name_surf);
	name_surf = NULL;
	name_key = 0;
}

// The Grid: the tiles at the page's scroll, running on under the top and bottom rows to the screen's edges. Scrolled,
// black at 90% over everything above the name line's foot (the top row's words laid back over it) and the smoothstep
// top fade under it; with more below, the bottom fade over the view's end; with the bottom row dropped, black at 90%
// under the view (the bottom row's own ground is renderHints').
void gridRender(SDL_Surface* dst) {
	float scroll = currentScroll();
	bool scrolled = scroll > 0.5f;
	int name_top = (int)lroundf(grid.name_top), name_foot = (int)lroundf(grid.name_foot);
	int view_bottom = (int)lroundf(grid.view_bottom), fade = (int)lroundf(grid.fade);
	if (scrolled)
		topRowSave(dst, name_top);
	int clip_top = scrolled ? 0 : name_top; // at rest nothing reaches above the name line
	SDL_SetClipRect(dst, &(SDL_Rect){0, clip_top, dst->w, dst->h - clip_top});
	bool ring_on = HomeGrid_ringShown(CFG_getUnselectedArt(), CFG_getGridRing());
	for (int i = 0; i < grid.n; i++)
		drawGridTile(dst, i, scroll, ring_on);
	SDL_SetClipRect(dst, NULL);
	if (scrolled) {
		UI_dimRect(dst, &(SDL_Rect){0, 0, dst->w, name_foot}, GRIDDRAW_GROUND_ALPHA);
		if (top_row)
			GridDraw_overPremul(top_row, dst, 0, 0);
		SDL_Surface* f = fade > 0 ? UI_smoothFadeSurface(dst->w, fade, GRIDDRAW_FADE_EDGE, true) : NULL;
		if (f)
			UI_blitFade(f, NULL, dst, 0, name_foot);
	}
	drawNameLine(dst);
	if (HomeGrid_moreBelow(&grid, scroll) && fade > 0) {
		SDL_Surface* f = UI_smoothFadeSurface(dst->w, fade, GRIDDRAW_FADE_EDGE, false);
		if (f)
			UI_blitFade(f, NULL, dst, 0, view_bottom - fade);
	}
	if (!bottomRow() && view_bottom < dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, view_bottom, dst->w, dst->h - view_bottom}, GRIDDRAW_GROUND_ALPHA);
}
