// Home's Grid drawn from a page (home.c builds Home's: the items' bands, the focus, the page's motion; a list's, a game
// list's or the Tools tab's, is built here over the current Directory's entries): each tile's cached card at the scroll,
// crossfading between looks, with the selection ring; the name line under the top row, rendered into a surface of its
// own when its text changes; the grounds and fades laid over the tiles. The page's motion (the looks' crossfade and the
// scroll) is stepped here too. tileText, an item's name and reason, is the Carousel caption's too.

#include "home_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "carousel_caption.h"
#include "carousel_draw.h"
#include "config.h"
#include "defines.h"
#include "game_grid.h"
#include "gameinfo.h"
#include "gamelist.h"
#include "grid_nameline.h"
#include "home_bar.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_name.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "home_strip.h"
#include "list_title.h"
#include "menutabs.h"
#include "ui_ease.h"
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

// Tile i's card and its ref: Home's item, or a list's entry i (a game, or on the Tools tab a tool)
static CardKind tileCard(const GridPage* pg, int i, int* ref) {
	if (pg->list) {
		*ref = i;
		return pg->tools ? CARD_TOOL : CARD_ENTRY;
	}
	*ref = grid.tiles[i].ref;
	return gridCardKind(&grid.tiles[i]);
}

// The page's tile count, tile i's rect (page px, unscrolled) and its row
static int tileCount(const GridPage* pg) {
	return pg->list ? pg->list->n : grid.n;
}

static HomeRect tileRect(const GridPage* pg, int i) {
	return pg->list ? GameGrid_rect(pg->list, i) : grid.tiles[i].r;
}

static int tileRow(const GridPage* pg, int i) {
	return pg->list ? GameGrid_row(pg->list, i) : grid.row[i];
}

// Tile i's look with the selection on sel (-1: none, the bar's tools hold the focus, so no grid row does): a game
// picture's grey level (Appearance > Unselected art; game art only), This month and a tool lit while selected, Pick a
// game lit.
static int gridLook(const GridPage* pg, int i, int sel) {
	int ref;
	CardKind k = tileCard(pg, i, &ref);
	bool selected = i == sel;
	if (k == CARD_PICK)
		return 1;
	if (k == CARD_MONTH || k == CARD_TOOL)
		return selected;
	bool in_row = sel >= 0 && sel < tileCount(pg) && tileRow(pg, i) == tileRow(pg, sel);
	return HomeGrid_artLevel(CFG_getUnselectedArt(), selected, in_row);
}

// Tile i at the page's scroll, inside dst's clip rect: its look, crossfading from the look it had before the last
// move while that fades (every tile whose look changed: the one selected, the one left, the rows gaining or losing
// the selection's row), and the ring on the selection. The size is rounded unscrolled, so a scroll never changes it
// (a new size would be composed again).
static void drawGridTile(SDL_Surface* dst, const GridPage* pg, int i, float scroll, bool ring_on) {
	HomeRect pr = tileRect(pg, i);
	int x0 = (int)lroundf(pr.x), w = (int)lroundf(pr.x + pr.w) - x0;
	int h = (int)lroundf(pr.y + pr.h) - (int)lroundf(pr.y);
	SDL_Rect r = {x0, (int)lroundf(pr.y - scroll), w, h};
	int reach = (int)(HOMEGRID_RING_OUT_DP * pxPerDp() + 0.5f);
	const SDL_Rect* clip = &dst->clip_rect;
	if (w <= 0 || h <= 0 || r.y + h + reach <= clip->y || r.y - reach >= clip->y + clip->h)
		return;
	int ref;
	CardKind kind = tileCard(pg, i, &ref);
	const Tween* look_tw = &pg->m->look;
	float p = look_tw->active ? tweenProgress(look_tw, SEL_MS) : 1.0f;
	int look = gridLook(pg, i, pg->sel);
	int old = p < 1.0f ? gridLook(pg, i, pg->prev) : look;
	bool sel_now = i == pg->sel, sel_was = p < 1.0f && i == pg->prev;
	float ring_a = sel_now && sel_was ? 1.0f : sel_now ? p
										   : sel_was   ? 1.0f - p
													   : 0.0f;
	if (ring_on && ring_a > 0.0f)
		GridDraw_ring(dst, r, (int)(ring_a * 255 + 0.5f), cardRadius(kind));
	if (old != look) {
		GridDraw_blitOver(dst, cachedCard(kind, ref, w, h, look), cachedCard(kind, ref, w, h, old), r, (int)(p * 255 + 0.5f),
						  cardRadius(kind));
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
			if (CFG_getTitlePageName(TITLE_PAGE_HOME))
				snprintf(name, nsize, "%s", View_displayName(tools[t]));
			in.kind = HOMENAME_TOOL;
		} else {
			if (CFG_getTitlePageName(TITLE_PAGE_HOME))
				snprintf(name, nsize, "Pinned tools");
			in.kind = HOMENAME_MORE_TOOLS;
			in.count = bar.more;
		}
		HomeName_reason(&in, time(NULL), reason, rsize);
		return;
	}
	const HomeTile* t = focusedTile();
	const char* path;
	if (t) {
		tileText(t, name, nsize, reason, rsize, console, csize, &path);
		if (!CFG_getTitlePageName(TITLE_PAGE_HOME))
			name[0] = '\0';
		if (!CFG_getHomeTitleConsole())
			console[0] = '\0';
	}
}

static GridNameCache name_line, list_name;

// The page title's parts as the game lists' name line shows them (Games > PAGE TITLE: Name, Count, Console): the place
// only on the Games tab's root (the top row shows it elsewhere), the console only on the Games tab (its lists mix
// consoles).
typedef struct {
	bool name, place, console;
} ListNameParts;

static ListNameParts listNameParts(void) {
	return (ListNameParts){
		.name = CFG_getTitlePageName(TITLE_PAGE_GAMES),
		.place = CFG_getTitlePageCount(TITLE_PAGE_GAMES) && (GameList_gamesRoot() || !MenuTabs_topRowKept()),
		.console = CFG_getTitleConsole() && GameList_allGamesList(),
	};
}

// The Tools tab's Grid (the root tab, or its list pushed over a tab)
static bool toolsList(void) {
	return GameList_lookTab() == MENU_TAB_TOOLS;
}

// The Tools tab's name line: the tool's name and, at the root or when the top row has no title, its place. No console.
static ListNameParts toolsNameParts(void) {
	return (ListNameParts){
		.name = CFG_getTitlePageName(TITLE_PAGE_TOOLS),
		.place = CFG_getTitlePageCount(TITLE_PAGE_TOOLS) && (stack->count == 1 || !MenuTabs_topRowKept()),
	};
}

// The Tools tab's name line, GameGrid_name's head and tail: the selected tool's name and its place ("1 / 7").
static void toolsNameText(const GridPage* pg, GameGridName* out) {
	int n = top->entries->count;
	Entry* e = pg->sel >= 0 && pg->sel < n ? top->entries->items[pg->sel] : NULL;
	ListNameParts show = toolsNameParts();
	char place[32] = "";
	if (e && show.place)
		GameList_titleParts(NULL, 0, place, sizeof(place), NULL, pg->sel + 1, n, false, true);
	GameGridNameIn in = {show.name && e ? View_displayName(e) : NULL, place, NULL, NULL};
	GameGrid_name(&in, out);
}

// A game list's name line, GameGrid_name's runs: the selection's name and place ("3 / 15"), then its console and its
// facts (the play time, else the achievements and the next goal, as the Carousel caption's header row) after their
// glyph (*glyph; NULL: none). A plain folder: its name alone.
static void listNameText(const GridPage* pg, GameGridName* out, const char** glyph) {
	int n = top->entries->count;
	Entry* e = pg->sel >= 0 && pg->sel < n ? top->entries->items[pg->sel] : NULL;
	bool game = e && GameList_selectedIsGame(e);
	ListNameParts show = listNameParts();
	char name[256], place[32] = "", console[128] = "", facts[256] = "";
	*glyph = NULL;
	if (game && show.place)
		GameList_titleParts(NULL, 0, place, sizeof(place), NULL, pg->sel + 1, n, false, true);
	if (game && show.console)
		HomeName_console(e->path, ROMS_PATH, console, sizeof(console));
	GameInfo info;
	if (game && GameInfo_pageShows(INFO_PAGE_GAMES) && GameInfo_get(e->path, &info) && // the latest request wins
		GameInfo_forPage(INFO_PAGE_GAMES, &info)) {
		InfoSeg segs[GAMEINFO_MAX_SEGS];
		int ns = GameInfo_segmentsOf(&info, segs);
		CarLine lines[CARCAP_MAX_LINES];
		CarRow row;
		row.n = CarCap_headerLine(lines, CarCap_fromSegs(segs, ns, lines), row.line);
		CarCap_rowText(&row, facts, sizeof(facts));
		*glyph = CarDraw_rowGlyph(&row);
	}
	GameGridNameIn in = {show.name && e ? GameList_entryName(e, name, sizeof(name)) : NULL, place, console, facts};
	GameGrid_name(&in, out);
}

// The name line under the top row (grid_nameline.h), from the page's edge (the Tools tab's tiles are centred in
// from it). Two rows (the small screen, and every game list): the name in the accent over the reason in grey (a game
// list's: the name and its place over the console and the facts); one row: the name, then " · " and the console and the
// reason in grey at the name's size. When they don't all fit, the name keeps at least half the room (HomeName_fit) and
// the console and reason follow whole if they fit what is left, else the reason alone. The Tools tab's one row: the
// tool's name and its place, as a game list's first row (the place whole after the name, or alone).
static void drawNameLine(SDL_Surface* dst, const GridPage* pg) {
	if (pg->b.name_row <= 0) // the frame dropped the line
		return;
	UIDevice dev = UIScale_deviceIndex(UI_DEVICE_NAME);
	int line_top = (int)lroundf(pg->b.name_top), x = Home_edgePx();
	bool in_top_row = pg->b.name_top < (float)barPx() - 0.5f;
	int full_room = dst->w - 2 * x;
	int top_room = MenuTabs_topRowRight(dst->w) - x;
	if (top_room > full_room)
		top_room = full_room;
	if (top_room < 0)
		top_room = 0;
	GridNameSpec spec = {
		.two_rows = pg->list || pg->b.reason_row > 0, // a list's head and tail (the Tools tab's second row 0 tall)
		.head_px = (int)TextPx_for(TEXT_HOME_NAME, dev),
		.body_px = (int)TextPx_for(TEXT_HOME_REASON, dev),
		.row1_h = (int)lroundf(pg->b.name_row),
		.row2_h = (int)lroundf(pg->b.reason_row),
		.x = x,
		.room = in_top_row ? top_room : full_room,
		.room2 = in_top_row ? full_room : 0,
		.w = dst->w,
		.h = (int)lroundf(pg->b.name_foot) - line_top,
		.accent = cardBg(true),
	};
	char name[256], reason[128], console[128], facts[256];
	GameGridName list_text;
	if (pg->tools) {
		toolsNameText(pg, &list_text);
		spec.head = list_text.head;
		spec.tail = list_text.tail;
	} else if (pg->list) {
		listNameText(pg, &list_text, &spec.glyph);
		spec.head = list_text.head;
		spec.tail = list_text.tail;
		spec.lead = list_text.lead;
		spec.body = list_text.facts;
	} else {
		nameLineText(name, sizeof(name), reason, sizeof(reason), console, sizeof(console));
		if (console[0] && reason[0])
			snprintf(facts, sizeof(facts), "%s%s%s", console, HOMENAME_SEP, reason);
		else
			snprintf(facts, sizeof(facts), "%s", console[0] ? console : reason);
		spec.head = name;
		spec.body = spec.facts_short = reason;
		spec.facts = facts;
	}
	SDL_Surface* s = GridName_surface(pg->list ? &list_name : &name_line, &spec);
	if (s)
		GridDraw_overPremul(s, dst, 0, line_top);
}

void gridSurfacesFree(void) {
	if (top_row)
		SDL_FreeSurface(top_row);
	top_row = NULL;
	GridName_free(&name_line);
	GridName_free(&list_name);
}

void gridMotionFocus(GridMotion* m, float target) {
	tweenStart(&m->look);
	if (fabsf(target - m->to) > 0.001f) {
		m->from = gridMotionScroll(m);
		m->to = target;
		tweenStart(&m->scroll);
		if (!m->scroll.active)
			m->from = m->to;
	}
}

void gridMotionSnap(GridMotion* m, float target) {
	m->scroll.active = m->look.active = false;
	m->from = m->to = target;
}

float gridMotionScroll(const GridMotion* m) {
	if (!m->scroll.active)
		return m->to;
	return m->from + (m->to - m->from) * UI_easeStandard(tweenProgress(&m->scroll, HOMEGRID_SCROLL_MS));
}

bool gridMotionTick(GridMotion* m) {
	bool scrolled = tweenTick(&m->scroll, HOMEGRID_SCROLL_MS);
	bool looked = tweenTick(&m->look, SEL_MS);
	if (scrolled && !m->scroll.active)
		m->from = m->to;
	return scrolled || looked;
}

// A Grid page: the tiles at its scroll, running on under the top and bottom rows to the screen's edges. Scrolled,
// black at 90% over everything above the name line's foot (the top row's words laid back over it) and the smoothstep
// top fade under it; with more below, the bottom fade over the view's end; with the bottom row dropped, black at 90%
// under the view (the bottom row's own ground is renderHints').
void gridRender(SDL_Surface* dst, const GridPage* pg) {
	float scroll = gridMotionScroll(pg->m);
	bool scrolled = scroll > 0.5f;
	int name_top = (int)lroundf(pg->b.name_top), name_foot = (int)lroundf(pg->b.name_foot);
	int view_bottom = (int)lroundf(pg->b.view_bottom), fade = (int)lroundf(pg->b.fade);
	int bar_h = barPx();
	if (scrolled)
		topRowSave(dst, name_top > bar_h ? name_top : bar_h);
	int clip_top = scrolled ? 0 : name_foot; // at rest nothing reaches above the name line
	SDL_SetClipRect(dst, &(SDL_Rect){0, clip_top, dst->w, dst->h - clip_top});
	bool ring_on = HomeGrid_ringShown(CFG_getUnselectedArt(), CFG_getGridRing());
	int n = tileCount(pg), first = 0, last = n - 1;
	if (pg->list) { // a list of any length: only the rows in view
		int r0, r1;
		GameGrid_rows(pg->list, scroll, 0, (float)dst->h, &r0, &r1);
		first = r0 * pg->list->across;
		last = (r1 + 1) * pg->list->across - 1;
		if (last > n - 1)
			last = n - 1;
		cardCacheListTiles(last - first + 1);
	}
	for (int i = first; i <= last; i++)
		drawGridTile(dst, pg, i, scroll, ring_on);
	SDL_SetClipRect(dst, NULL);
	if (scrolled) {
		UI_dimRect(dst, &(SDL_Rect){0, 0, dst->w, name_foot}, GRIDDRAW_GROUND_ALPHA);
		if (top_row)
			GridDraw_overPremul(top_row, dst, 0, 0);
		SDL_Surface* f = fade > 0 ? UI_smoothFadeSurface(dst->w, fade, GRIDDRAW_FADE_EDGE, true) : NULL;
		if (f)
			UI_blitFade(f, NULL, dst, 0, name_foot);
	}
	drawNameLine(dst, pg);
	if (HomeGrid_moreBelowEnd(scroll, pg->scroll_end) && fade > 0) {
		SDL_Surface* f = UI_smoothFadeSurface(dst->w, fade, GRIDDRAW_FADE_EDGE, false);
		if (f)
			UI_blitFade(f, NULL, dst, 0, view_bottom - fade);
	}
	if (!pg->bottom_row && view_bottom < dst->h)
		UI_dimRect(dst, &(SDL_Rect){0, view_bottom, dst->w, dst->h - view_bottom}, GRIDDRAW_GROUND_ALPHA);
}

///////////////////////////////////////
// A list's page (a game list's, the Tools tab's: one is drawn at a time)

static GridMotion list_motion;
static int list_sel = -1, list_prev = -1; // the focus and the tile the looks crossfade from; -1: none drawn yet

void Home_listGrid(const SDL_Surface* dst, int n, GameGrid* out) {
	// by the settings alone, never the selection's facts, so a move never shifts the tiles
	bool top_empty = !MenuTabs_topRowKept();
	if (toolsList()) { // one row: the tool's name and place
		ListNameParts show = toolsNameParts();
		HomeGridFrame f = {dst->w, dst->h, pxPerDp(), pxPerSp(), Home_edgePx(), BAR_HEIGHT,
						   MenuTabs_bottomBar() ? BAR_HEIGHT : 0, false, false, !show.name && !show.place, top_empty};
		GameGrid_computeTools(&f, n, out);
		return;
	}
	ListNameParts show = listNameParts();
	bool games_tab = GameList_allGamesList();
	bool has_info = CFG_getInfoTime(INFO_PAGE_GAMES) || CFG_getInfoDetails(INFO_PAGE_GAMES);
	bool has_row2 = show.console || has_info || CFG_getInfoAch(INFO_PAGE_GAMES);
	bool shown = GameGrid_nameShown(show.name, games_tab, show.place, show.console, has_info,
									CFG_getInfoAch(INFO_PAGE_GAMES)) ||
				 show.place;
	HomeGridFrame f = {dst->w, dst->h, pxPerDp(), pxPerSp(), Home_edgePx(), BAR_HEIGHT,
					   MenuTabs_bottomBar() ? BAR_HEIGHT : 0, has_row2, CFG_getGameListGridArt() == HOME_GRID_ART_LANDSCAPE,
					   !shown, top_empty};
	GameGrid_compute(&f, n, out);
}

void Home_listGridRender(SDL_Surface* dst, bool snap) {
	if (!dst || !top)
		return;
	int n = top->entries->count;
	GameGrid g;
	Home_listGrid(dst, n, &g);
	int sel = View_selectedIndex(n);
	float target = GameGrid_scrollFor(&g, sel);
	if (snap || list_sel < 0) {
		list_sel = list_prev = sel;
		gridMotionSnap(&list_motion, target);
	} else if (sel != list_sel) { // the D-pad, L1/R1, a search jump
		// a jump past a view's height lands at once: a tween would compose and look up every tile flying past
		bool jump = fabsf(target - gridMotionScroll(&list_motion)) > g.b.view_bottom - g.b.view_top;
		list_prev = jump ? sel : list_sel;
		list_sel = sel;
		if (jump)
			gridMotionSnap(&list_motion, target);
		else
			gridMotionFocus(&list_motion, target);
	} else if (fabsf(target - list_motion.to) > 0.001f) { // the page laid out again (Art type, the bottom row)
		gridMotionSnap(&list_motion, target);
	}
	GridPage pg = {
		.b = g.b,
		.scroll_end = g.scroll_end,
		.list = &g,
		.tools = toolsList(),
		.sel = list_sel,
		.prev = list_prev,
		.m = &list_motion,
		.bottom_row = MenuTabs_bottomBar(),
	};
	gridRender(dst, &pg);
}

bool Home_listGridAnimating(bool drawn) {
	if (!drawn) { // settled, and the next list drawn starts on its own focus
		gridMotionSnap(&list_motion, list_motion.to);
		list_sel = list_prev = -1;
		// each kept while its pages are on Grid (Home over one comes back to the same tiles)
		if (CFG_getGameListStyle() != MENU_STYLE_GRID)
			cardCacheListFree(CARD_ENTRY);
		if (CFG_getMenuStyle(MENU_CAT_TOOLS) != MENU_STYLE_GRID)
			cardCacheListFree(CARD_TOOL);
		return false;
	}
	return gridMotionTick(&list_motion);
}
