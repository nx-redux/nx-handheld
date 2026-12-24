// Home's state and the data its layouts are built from: the pins, Continue, the shelves, the stat cards, the rows and
// items of each layout, rebuilt when what they were built from changes (ensureBuilt); and Home's game info lookups.

#include "home.h"
#include "home_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "defines.h"
#include "utils.h"

#include "carousel_draw.h"
#include "content.h"
#include "gameinfo.h"
#include "gamelist.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_list_layout.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "homeart.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "menustyle_model.h"
#include "menutabs.h"
#include "minimal_draw.h"
#include "recents.h"
#include "ui_layout_profile.h"
#include "view_common.h"

static bool need_rebuild = true; // Home_reset: the pins or Continue may have changed

bool stats_due = false;
// A count due, asked for once Home shows a layout that draws one (List and Minimal show no stat cards: a count
// meanwhile would be a worker pass for nothing; a switch to another layout asks then).
static bool stats_wanted = false;
// GameList_render's frame (Home_frameHold): Home brought up to date at its start, then left as built until it ends.
static bool frame_held = false;
unsigned card_epoch = 0; // bumped when what the cards show may have changed (see stampEpoch)
// The stats are asked for again when the local day changes while Home stays shown (a midnight rollover, a wake from
// sleep the next day): checked once a wall-clock minute (ensureBuilt), the worker's key check keeps it cheap.
static int stats_day = 0;			// HomeStats_localDay of the last request
static long long stats_minute = -1; // time(NULL) / 60 at the last check
static unsigned built_root = 0;		// the root Directory's serial (0 = none)
static int built_w = 0, built_h = 0;
static float built_scale = 0;

Entry* cont = NULL; // owned; NULL = no Continue (the Pick-a-game card takes its slot)
char cont_preview[MAX_PATH] = {0};
static GameInfo cont_info; // Continue's game info once GameInfo had it (asked for on rebuild; infoFor)
static bool cont_info_ready = false;
Entry* games[HOME_MAX_PINS] = {0};		  // borrowed from stack[0], valid while its serial is built_root
bool game_plain_dir[HOME_MAX_PINS] = {0}; // a legacy pinned folder (no cue/m3u): A opens it
// The game file the ROM index lists for a pinned folder game (its folder-named cue, else m3u), "" for any other pin;
// and for Continue, its folder's game file when that is another file (Continue's m3u while the index lists the cue).
// The shelves name games by that file, so these keep a pin and Continue off the shelves (shelvesPick).
static char game_file[HOME_MAX_PINS][MAX_PATH];
static char cont_file[MAX_PATH];
int ngames = 0;
Entry* tools[HOME_MAX_PINS] = {0};
int ntools = 0;

// The Grid (Layouts > Home layout: Grid): its items in page order, placed by HomeGrid_compute in screen px. grid_sel
// is the focused item while the bar does not hold the focus; grid_prev / grid_prev_bar the look the selection
// crossfade comes from (every tile whose look changed with the move fades from that one to its new one).
HomeGrid grid = {0};
static HomeGridItem grid_items[HOMEGRID_MAX];
int grid_sel = 0;
int grid_prev = 0;
bool grid_prev_bar = false;
// The shelves' candidates, copied only when HomeShelves_gen() moves (about 68 KB: kept static, never on the stack),
// and the games picked from them on each relayout, owned here (MENU's context menu copies the one it acts on).
HomeShelfCands shelf_cands = {0};
unsigned shelf_gen = 0;
HomeShelfItem shelf_items[HOMESHELF_ITEMS] = {0};
Entry* shelf_games[HOMESHELF_ITEMS] = {0};
int nshelf = 0;
Entry* most_entry = NULL;		 // owned: the Most played card's game (ROMS_PATH/top.path, when it exists)
static char most_path[MAX_PATH]; // the stats' top path the card was built from ("" none)
// What the Grid was built from beyond the rebuild's inputs: Art type, the cards shown (bit 0 This month, 1 Most played)
int built_art = -1;
static int built_cards = -1;
static unsigned built_stats = 0; // HomeStats_gen() the cards were last stamped against
// The shelves are asked for with the stats' edge (a show, a day change), and only while Home is on Grid with a shelf
// shown or no Continue, or on List or Minimal with a shelf shown (shelvesRequestIfDue): held until then, so a switch
// to one of them within the same show still asks.
static bool shelves_due = false;
// Game Tracker (This month's A, and the Most played card's whose game is gone): the Tools list's pak, looked up once
// when such a card first takes the focus, kept until Home_reset. 0 not looked up, 1 found, -1 none.
static Entry* tracker = NULL;
static int tracker_state = 0;

// The pinned tools on the bottom row (home_bar.h), placed in relayout for every layout: the layouts are built without
// them. While the bar holds the focus (bar_focus, on place bar_place) the layout keeps its own focus for the step back.
HomeBar bar = {0};
bool bar_focus = false;
int bar_place = 0;

// The layout as built (Layouts > Home layout; checked each frame so live LayoutPanel changes trigger a rebuild)
int built_style = -1;
static int built_top = -1;	  // MenuTabs_topRowKept() as the layout was built
static int built_bottom = -1; // bottomRow() as the layout was built (it sizes the page)
// The Carousel: its items in row order (HomeCar_rows) and its selection, kept while the bar holds the focus (the item
// the bar was entered from, where UP or DOWN return). What the items were built from (the stats' cards, the Most
// played card's game, the shelves) is checked each frame (ensureBuilt).
HomeCarRow car_rows[HOMECAR_MAX] = {0};
int car_n = 0;
int car_sel = 0;

static int car_built_cards = -1;
bool car_snap = true;			// the next frame places the row and its caption at once (a rebuild)
Tween focus_tw = {0};			// the row's greying easing in or out as the bar takes or gives the focus
char mosaic[4][MAX_PATH] = {0}; // the All games card's pictures: the most recent games

CarSlide home_slide = {0};	  // the Carousel's row and the Minimal's names: the selection's index, tweened between
HomeMinGlide min_glide = {0}; // the Minimal's held glide (minGlideStep)

// The List (Layouts > Home layout: List, with a Continue): its rows as a Directory of Home's own for gamelist_list_render.c's List
// (the entries borrowed: Continue's, stack[0]'s and the shelves' picks), its serial apart from every Directory_new's
// (they count up from 1), so the pill snaps on a rebuild as on a new list
Directory hl_dir = {0};
Array* hl_entries = NULL;
static unsigned hl_gen = 0;

// The reason tags (the List's and the Minimal's), each word in each look made once (tagSurface): a screen shows a
// handful of words at a time, and a shelf's times recur across rows
ListTag list_tags[LIST_TAGS] = {0};
unsigned list_tags_tick = 0;

// The Minimal (Layouts > Home layout: Minimal): the List's rows (Continue or Pick a game, the pinned games, the shown
// shelves' games) as big names on the Minimal body every Minimal page shares (minimal_body.h: the band under the top
// row, the selection's line a third of the way down, the others outlined on the distance ladder), each with the List's
// tag after it. Only the names near the selection are composed (MinNames). The row's slide is the
// Carousel's (home_slide); the look (the font, the outline, the open band) is minimal_draw's.
int min_sel = 0; // the selected row, in HomeList order
MinBody min_body = {0};
MinNames min_names = {0};
MinMetrics min_m = {0};
bool min_have_m = false; // the names' fonts are there
MinOpen min_open = {0};

// the Grid's looks crossfade and page scroll (the other layouts don't scroll)
GridMotion grid_motion = {.scroll_ms = HOMEGRID_SCROLL_MS};

///////////////////////////////////////
// Data

// The focus held across a layout change (Home_holdFocus): the item the new layout lands on (rebuild).
static bool held_valid = false;
static HomeTile held;
static char held_path[MAX_PATH]; // a held shelf game's path: its ref is an index into picks that are made again

void Home_holdFocus(void) {
	if (!Home_active())
		return;
	ensureBuilt(); // the last change's layout first (it lands on what was held then)
	held_valid = false;
	const HomeTile* t = focusedTile();
	if (t) {
		held = *t;
		Entry* e = tileEntry(t);
		snprintf(held_path, sizeof(held_path), "%s", e ? e->path : "");
		held_valid = true;
	}
}

// The Grid's item for (kind, ref), a shelf game by its path (path, its ref meaning nothing once the shelves are picked
// again); -1 when it is gone.
static int gridFind(HomeTileKind kind, int ref, const char* path) {
	if (kind != HOME_TILE_SHELF)
		return HomeGrid_find(&grid, kind, ref);
	for (int i = 0; i < nshelf; i++)
		if (path && path[0] && shelf_games[i] && exactMatch(shelf_games[i]->path, path))
			return HomeGrid_find(&grid, HOME_TILE_SHELF, i);
	return -1;
}

// The List's and the Minimal's row of a tile: Continue (or Pick a game) 0, the pinned game's row, a shelf game's by
// its path (as gridFind); -1 when it isn't on the rows.
static int listRowOf(HomeTileKind kind, int ref, const char* path) {
	if (kind == HOME_TILE_CONTINUE)
		return 0;
	int n = HomeList_count(ngames, nshelf);
	for (int i = 1; i < n; i++) {
		HomeListItem it = HomeList_item(i, ngames, nshelf);
		if (kind == HOME_TILE_GAME && it.kind == HOMELIST_GAME && it.ref == ref)
			return i;
		if (kind == HOME_TILE_SHELF && it.kind == HOMELIST_SHELF && path && path[0] && shelf_games[it.ref] &&
			exactMatch(shelf_games[it.ref]->path, path))
			return i;
	}
	return -1;
}

// Game Tracker's pak (This month's A): the Tools list read once (a directory walk), only when a card that opens it
// takes the focus.
Entry* gameTracker(void) {
	if (tracker_state == 0) {
		tracker_state = -1;
		Array* list = getTools();
		for (int i = 0; list && i < list->count; i++) {
			Entry* e = list->items[i];
			if (e->type == ENTRY_PAK && suffixMatch("/Game Tracker.pak", e->path)) {
				Array_remove(list, e);
				tracker = e;
				tracker_state = 1;
				break;
			}
		}
		if (list)
			EntryArray_free(list);
	}
	return tracker;
}

static void trackerFree(void) {
	if (tracker)
		Entry_free(tracker);
	tracker = NULL;
	tracker_state = 0;
}

// The Most played card's game is gone: the stats name one (most_path) whose file isn't there. Not while they are
// pending: the card then has no game yet and A does nothing.
bool mostGone(void) {
	return most_path[0] && !most_entry;
}

// The latest stats, copied from the worker only when it published (HomeStats_gen): read several times a frame.
static HomeStats stats_seen;
static unsigned stats_seen_gen = 0;
static bool stats_seen_valid = false;

bool currentStats(HomeStats* st) {
	unsigned g = HomeStats_gen();
	if (!stats_seen_valid || g != stats_seen_gen) {
		stats_seen_gen = g;
		stats_seen_valid = true;
		memset(&stats_seen, 0, sizeof(stats_seen));
		if (!HomeStats_get(&stats_seen))
			stats_seen.ready = false;
	}
	*st = stats_seen;
	return st->ready;
}

// The List's rows on the frame's body under the top row (gamelist_list_render.c draws them): the window kept on the selection for
// the rows that now fit.
static void listRelayout(void) {
	int n = hl_entries ? hl_entries->count : 0;
	hl_dir.selected = ListWindow_reload(n, GameList_homeRows(), hl_dir.selected, &hl_dir.start,
										&hl_dir.end);
	GridMotion_snap(&grid_motion, 0);
}

// The shelves' games for this build: each shown shelf's picks (Continue, the pins and, for Not started, the recents
// left out; a folder game also by the file the ROM index lists for it, game_file / cont_file), as entries of their
// own. A game whose file is gone (a cached result while the ROM index is rebuilt) is left out: the shelf is one short
// until the worker runs again.
static void shelvesPick(void) {
	for (int i = 0; i < nshelf; i++)
		Entry_free(shelf_games[i]);
	nshelf = 0;
	const char* exclude[2 + 2 * HOME_MAX_PINS];
	int nexclude = 0;
	if (cont)
		exclude[nexclude++] = cont->path;
	if (cont_file[0])
		exclude[nexclude++] = cont_file;
	for (int i = 0; i < ngames; i++) {
		exclude[nexclude++] = games[i]->path;
		if (game_file[i][0]) // a folder game is pinned as its folder; the shelves list its file
			exclude[nexclude++] = game_file[i];
	}
	static char recent_paths[MAX_RECENTS][MAX_PATH]; // the stored form is under SDCARD_PATH: the shelves' are full
	const char* recent[MAX_RECENTS];
	int nrecent = 0;
	for (int i = 0; i < Recents_count() && nrecent < MAX_RECENTS; i++) {
		Recent* r = Recents_at(i);
		if (!r || !r->path)
			continue;
		snprintf(recent_paths[nrecent], MAX_PATH, "%s%s", SDCARD_PATH, r->path);
		recent[nrecent] = recent_paths[nrecent];
		nrecent++;
	}
	bool shown[HOME_SHELF_COUNT];
	for (int s = 0; s < HOME_SHELF_COUNT; s++)
		shown[s] = CFG_getHomeShelf(s);
	HomeShelfItem picked[HOMESHELF_ITEMS];
	int n = HomeShelves_pick(&shelf_cands, exclude, nexclude, recent, nrecent, shown, picked);
	for (int i = 0; i < n; i++) {
		const HomeShelfGame* g = HomeShelves_game(&shelf_cands, picked[i]);
		if (!g || !exists((char*)g->path))
			continue;
		Entry* e = Entry_newNamed(g->path, ENTRY_ROM, g->name);
		if (!e)
			continue;
		shelf_items[nshelf] = picked[i];
		shelf_games[nshelf++] = e;
	}
}

// The worker's latest shelves, copied once per result (the Grid and the List pick from the copy).
static void shelvesSync(void) {
	if (HomeShelves_gen() != shelf_gen) {
		shelf_gen = HomeShelves_gen();
		HomeShelves_get(&shelf_cands);
	}
}

// The List's rows: Continue, the pinned games, then the shown shelves' games (home_list_layout.c's order; the tools
// are on the bottom row). Home_reset puts the selection back on Continue; any other rebuild keeps it on its row
// (clamped).
static void listBuild(bool to_continue) {
	if (!hl_entries)
		hl_entries = Array_new();
	if (!hl_entries)
		return;
	// the shelf entries are made again: the rows refilled right after, never read between
	hl_entries->count = 0;
	shelvesSync();
	shelvesPick();
	int n = HomeList_count(ngames, nshelf);
	for (int i = 0; i < n; i++) {
		HomeListItem it = HomeList_item(i, ngames, nshelf);
		Array_push(hl_entries, it.kind == HOMELIST_CONTINUE ? cont
							   : it.kind == HOMELIST_GAME	? games[it.ref]
															: shelf_games[it.ref]);
	}
	Directory* root = stack->items[0];
	hl_dir.path = root->path;
	hl_dir.name = root->name;
	hl_dir.entries = hl_entries;
	hl_dir.serial = 0x80000000u | (++hl_gen & 0x7FFFFFFFu);
	hl_dir.selected = to_continue ? 0 : HomeList_clampSel(hl_dir.selected, ngames, nshelf);
}

// The cards the Grid shows (bit 0 This month, bit 1 Most played): with Continue and Layouts > Home > Stats on; Most
// played also while the stats are pending (so a return from a game never moves the pins), gone once they say nothing
// was played this month.
static int gridCards(const HomeStats* st) {
	if (!CFG_getHomeStats() || !cont)
		return 0;
	return 1 | (st->ready && st->ntop == 0 ? 0 : 2);
}

// The stats' top game as the play log names it: under ROMS_PATH, "" before the stats or with nothing played.
static const char* statsTopPath(const HomeStats* st) {
	return st->ready && st->ntop > 0 ? st->top[0].path : "";
}

// The Most played card's game: the play log's path joined to ROMS_PATH (a disc mapped to its game's m3u), while the
// file is there.
static void mostBuild(const char* rel) {
	if (most_entry && strcmp(rel, most_path) == 0)
		return;
	if (most_entry)
		Entry_free(most_entry);
	most_entry = NULL;
	snprintf(most_path, sizeof(most_path), "%s", rel);
	if (!rel[0])
		return;
	char full[MAX_PATH], m3u[MAX_PATH];
	snprintf(full, sizeof(full), "%s/%s", ROMS_PATH, rel);
	// the log names a multi-disc game by the disc played: the card is the game (MENU pins it, its art keyed by it)
	if (hasM3u(full, m3u))
		snprintf(full, sizeof(full), "%s", m3u);
	if (exists(full))
		most_entry = Entry_new(full, ENTRY_ROM);
}

// The Carousel's stat cards (bit 0 This month, bit 1 Most played): with Continue and Layouts > Home > Stats on; Most
// played once the stats name its game and its time this month.
static int carCards(const HomeStats* st) {
	if (!CFG_getHomeStats() || !cont)
		return 0;
	return 1 | (st->ready && st->ntop > 0 && st->top[0].seconds > 0 ? 2 : 0);
}

// The Carousel's item for (kind, ref), a shelf game by its path (as gridFind); -1 when it is gone.
static int carFind(HomeTileKind kind, int ref, const char* path) {
	for (int i = 0; i < car_n; i++) {
		HomeTile t = carTile(i);
		if (t.kind != kind || (kind == HOME_TILE_GAME && t.ref != ref))
			continue;
		if (kind == HOME_TILE_SHELF &&
			!(path && path[0] && shelf_games[t.ref] && exactMatch(shelf_games[t.ref]->path, path)))
			continue;
		return i;
	}
	return -1;
}

static void mosaicAdd(const char* path) {
	for (int i = 0; i < nmosaic; i++)
		if (exactMatch(mosaic[i], path))
			return;
	if (nmosaic < 4)
		snprintf(mosaic[nmosaic++], MAX_PATH, "%s", path);
}

// The All games card's pictures: the most recently played games, then the pinned games and the shelves' games, to
// four (no add date to take the newest by).
static void mosaicBuild(void) {
	nmosaic = 0;
	char path[MAX_PATH];
	for (int i = 0; i < Recents_count() && nmosaic < 4; i++) {
		Recent* r = Recents_at(i);
		if (!r || !r->path)
			continue;
		snprintf(path, sizeof(path), "%s%s", SDCARD_PATH, r->path); // the stored form is under SDCARD_PATH
		mosaicAdd(path);
	}
	for (int i = 0; i < ngames && nmosaic < 4; i++)
		if (!game_plain_dir[i])
			mosaicAdd(games[i]->path);
	for (int i = 0; i < nshelf && nmosaic < 4; i++)
		mosaicAdd(shelf_games[i]->path);
}

// The Carousel's items for this build's data (the shelves, the stats' cards, the Most played card's game). The
// selection stays on its item (a shelf game by its path), else (or to_initial) it goes to Continue / Pick a game; an
// item kept at another index takes the row's position and its lit look along, so nothing slides.
static void carBuild(bool to_initial) {
	HomeTile was = carTile(car_sel);
	char path[MAX_PATH] = "";
	if (was.kind == HOME_TILE_SHELF && was.ref < nshelf && shelf_games[was.ref])
		snprintf(path, sizeof(path), "%s", shelf_games[was.ref]->path);
	bool had = car_n > 0 && !to_initial;
	int old_sel = car_sel;
	shelvesSync();
	HomeStats st;
	currentStats(&st);
	shelvesPick();
	mostBuild(statsTopPath(&st));
	int cards = carCards(&st);
	HomeCarIn in = {CFG_getHomeStats(), cont != NULL, (cards & 2) != 0, ngames, nshelf};
	car_n = HomeCar_rows(&in, car_rows, HOMECAR_MAX);
	car_built_cards = cards;
	mosaicBuild();
	int at = had ? carFind(was.kind, was.ref, path) : -1;
	car_sel = at >= 0 ? at : HomeCar_initial(car_rows, car_n);
	if (at >= 0 && at != old_sel) {
		float d = (float)(at - old_sel);
		home_slide.from += d;
		home_slide.to += d;
	}
	carRebuilt(at, old_sel);
}

// The Carousel's row placed at once on its selection (a rebuild: no slide, no glide).
static void carRelayout(void) {
	CarSlide_to(&home_slide, (float)car_sel, true);
	GridMotion_snap(&grid_motion, 0);
	car_snap = true;
}

// Set by ensureBuilt around a relayout for new data or a setting (gridRelayout keeps a motion under way then).
static bool grid_data_relayout = false;

// The scroll that shows the focused row, set at once (a rebuild doesn't animate); a bar tool keeps the scroll there was.
static void gridSnapScroll(void) {
	if (!bar_focus)
		grid_motion.to = HomeGrid_scrollFor(&grid, grid_sel);
	else if (grid_motion.to > grid.scroll_end)
		grid_motion.to = grid.scroll_end;
	if (grid_motion.to < 0)
		grid_motion.to = 0;
	grid_motion.from = grid_motion.to;
	grid_motion.scroll.active = false;
}

// The Grid's items in page order (Continue or Pick a game, the cards, the pins, the shelves' games) placed on its units;
// the focus stays on the item it was on (a shelf game by its path), else its index is clamped. For new data or a
// setting (grid_data_relayout) with the focus where it was: a crossfade under way runs on, and the page stays where it
// is while the focused tile didn't move (rows appended under it; clamped to the new end), else a scroll under way
// turns to the new target. Otherwise the scroll is set at once.
static void gridRelayout(void) {
	int old_sel = grid_sel;
	HomeTileKind kind = HOME_TILE_CONTINUE;
	int ref = 0;
	char path[MAX_PATH] = "";
	HomeRect old_r = {0, 0, 0, 0};
	if (grid_sel >= 0 && grid_sel < grid.n) {
		old_r = grid.tiles[grid_sel].r;
		kind = grid.tiles[grid_sel].kind;
		ref = grid.tiles[grid_sel].ref;
		if (kind == HOME_TILE_SHELF && ref >= 0 && ref < nshelf)
			snprintf(path, sizeof(path), "%s", shelf_games[ref]->path);
	}
	shelvesSync();
	HomeStats st;
	currentStats(&st);
	shelvesPick();
	mostBuild(statsTopPath(&st));
	int cards = gridCards(&st), n = 0;
	grid_items[n++] = (HomeGridItem){HOME_TILE_CONTINUE, 0};
	if (cards & 1)
		grid_items[n++] = (HomeGridItem){HOME_TILE_MONTH, 0};
	if (cards & 2)
		grid_items[n++] = (HomeGridItem){HOME_TILE_MOST, 0};
	for (int i = 0; i < ngames && n < HOMEGRID_MAX; i++)
		grid_items[n++] = (HomeGridItem){HOME_TILE_GAME, i};
	for (int i = 0; i < nshelf && n < HOMEGRID_MAX; i++)
		grid_items[n++] = (HomeGridItem){HOME_TILE_SHELF, i};
	built_art = CFG_getHomeGridArt();
	built_cards = cards;
	UILayoutProfile prof = UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME));
	HomeGridFrame f = {screen->w, screen->h, pxPerDp(), pxPerSp(), Home_edgePx(), BAR_HEIGHT,
					   bottomRow() ? BAR_HEIGHT : 0, prof.small_screen, built_art == HOME_GRID_ART_LANDSCAPE, false,
					   !MenuTabs_topRowKept()};
	HomeGrid_compute(&f, grid_items, n, &grid);
	int at = gridFind(kind, ref, path);
	if (at >= 0)
		grid_sel = at;
	else if (grid_sel > grid.n - 1)
		grid_sel = grid.n - 1;
	if (grid_sel < 0)
		grid_sel = 0;
	bool keep = grid_data_relayout && grid_sel == old_sel;
	if (!keep || grid_prev >= grid.n) {
		grid_prev = grid_sel;
		grid_prev_bar = bar_focus;
		grid_motion.look.active = false;
	}
	HomeRect nr = grid.n > 0 ? grid.tiles[grid_sel].r : old_r;
	bool same_place = fabsf(nr.x - old_r.x) < 0.5f && fabsf(nr.y - old_r.y) < 0.5f && fabsf(nr.w - old_r.w) < 0.5f &&
					  fabsf(nr.h - old_r.h) < 0.5f;
	if (keep && same_place) {
		float end = grid.scroll_end > 0 ? grid.scroll_end : 0;
		if (grid_motion.to > end)
			grid_motion.to = end;
		if (!grid_motion.scroll.active)
			grid_motion.from = grid_motion.to;
		return;
	}
	if (keep && grid_motion.scroll.active && !bar_focus) {
		float target = HomeGrid_scrollFor(&grid, grid_sel);
		if (fabsf(target - grid_motion.to) >= 0.5f) // the row moved: on from where the page is now
			GridMotion_scrollTo(&grid_motion, target);
		return;
	}
	gridSnapScroll();
}

// The names' fonts fetched again from the body's sizes: each Minimal frame and each input-side use starts here, since
// the font cache may close a size another page evicted (the same pointer comes back while it stays cached).
bool minFonts(void) {
	min_have_m = MinDraw_metricsFor(&min_body, &min_m);
	return min_have_m;
}

// The Minimal's body on this screen and bottom row, the selection kept in range and the names snapped to it; the names
// composed again on the next draw (their rows may hold other games now).
static void minRelayout(void) {
	MinBody_compute(screen->w, screen->h, pxPerDp(),
					UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).minimal_name_dp,
					MenuTabs_topRowKept() ? BAR_HEIGHT : 0, bottomRow() ? BAR_HEIGHT : 0, &min_body);
	minFonts();
	min_sel = HomeList_clampSel(min_sel, ngames, nshelf);
	CarSlide_to(&home_slide, (float)min_sel, true);
	min_glide.dir = 0;
	GridMotion_snap(&grid_motion, 0); // the Grid's scroll stays with it: the Minimal doesn't scroll
	MinNames_clear(&min_names);
}

// The geometry for this screen; the focus kept in range, the scroll kept, clamped (no tween across it).
static void relayout(void) {
	card_epoch++;
	HomeBar_compute(screen->w, screen->h, BAR_HEIGHT, pxPerDp(), Home_edgePx(), ntools, &bar);
	if (bar.n == 0)
		bar_focus = false;
	else if (bar_place > bar.n - 1)
		bar_place = bar.n - 1;
	if (minimalMode()) {
		minRelayout();
		return;
	}
	if (listMode()) {
		listRelayout();
		return;
	}
	if (carousel()) {
		carRelayout();
		return;
	}
	gridRelayout();
}

static void rebuild(void) {
	if (!screen || !stack || stack->count < 1)
		return;
	bool reset = need_rebuild;
	need_rebuild = false;
	if (reset) {
		bar_focus = false;
		grid_sel = 0;
		car_n = 0; // back on Continue / Pick a game
		trackerFree();
	}
	built_root = ((Directory*)stack->items[0])->serial;
	built_w = screen->w;
	built_h = screen->h;
	built_scale = homeScale();
	built_style = CFG_getHomeStyle();

	if (cont)
		Entry_free(cont);
	cont = Home_continueEntry();
	cont_preview[0] = '\0';
	cont_file[0] = '\0';
	if (cont) { // a folder game's file, when Continue is its other one (the m3u beside a cue)
		char dir[MAX_PATH];
		snprintf(dir, sizeof(dir), "%s", cont->path);
		char* slash = strrchr(dir, '/');
		if (slash) {
			*slash = '\0';
			if (!dirGameFile(dir, cont_file) || exactMatch(cont_file, cont->path))
				cont_file[0] = '\0';
		}
	}
	cont_info_ready = false;
	if (cont) {
		readyResume(cont);
		if (resume.can_resume && resume.has_preview)
			snprintf(cont_preview, sizeof(cont_preview), "%s", resume.preview_path);
		// Continue's info asked for once here, ahead of the focused pin's (GameInfo serves the latest request): its
		// card then only polls while that answer is on the way (infoFor)
		if (GameInfo_pageShows(INFO_PAGE_HOME) && GameInfo_get(cont->path, &cont_info))
			cont_info_ready = true;
	}

	// games (ROMs, folder games, legacy folders) and tools, each in stored order; a missing tool and the Continue game
	// are skipped (both stay pinned)
	Directory* root = stack->items[0];
	ngames = ntools = 0;
	for (int i = 0; i < root->entries->count; i++) {
		Entry* e = root->entries->items[i];
		if (e->type == ENTRY_PAK) {
			if (ntools < HOME_MAX_PINS && exists(e->path))
				tools[ntools++] = e;
			continue;
		}
		if (ngames >= HOME_MAX_PINS || (cont && exactMatch(e->path, cont->path)))
			continue;
		game_plain_dir[ngames] = e->type == ENTRY_DIR && !canPinEntry(e);
		if (e->type != ENTRY_DIR || game_plain_dir[ngames] || !dirGameFile(e->path, game_file[ngames]))
			game_file[ngames][0] = '\0';
		games[ngames++] = e;
	}
	built_top = MenuTabs_topRowKept();
	built_bottom = bottomRow(); // the tools first: they keep the row
	if (listMode())
		listBuild(reset);
	// the Minimal's rows are the List's; Home_reset puts the selection back on Continue, any other rebuild keeps it on
	// its row
	if (minimalMode()) {
		shelvesSync();
		shelvesPick();
		min_sel = reset ? 0 : HomeList_clampSel(min_sel, ngames, nshelf);
	}
	if (carousel())
		carBuild(reset);
	// a layout change (the Layout panel) lands on the item the old layout had focused: the rows and the row's item
	// before their geometry (which clamps them), the Grid's tile once its tiles are placed; a tool on the bar, on its
	// place once the bar is placed (a tool behind "+N" lands there)
	bool hold = held_valid && !reset;
	held_valid = false;
	int held_tool = -1;
	if (hold && held.kind == HOME_TILE_TOOL) {
		held_tool = held.ref;
		hold = false;
	}
	if (hold && (listMode() || minimalMode())) {
		int row = listRowOf(held.kind, held.ref, held_path);
		if (row < 0)
			row = 0;
		if (listMode())
			hl_dir.selected = row;
		else
			min_sel = row;
	} else if (hold && carousel()) {
		int at = carFind(held.kind, held.ref, held_path);
		if (at >= 0)
			car_sel = at;
	}
	relayout();
	if (held_tool >= 0 && bar.n > 0) {
		bar_focus = true;
		bar_place = HomeBar_placeOf(&bar, held_tool);
	}
	if (hold && gridMode()) {
		int at = gridFind(held.kind, held.ref, held_path);
		if (at >= 0) {
			grid_sel = grid_prev = at;
			gridSnapScroll();
		}
	}
	// the card cache is kept: each card's key carries a stamp of everything it shows (cardStamp), so a changed pin or
	// Continue recomposes on its own, and a card unchanged since the last visit is blitted without being composed again
	readyFocus();
}

// The focused item as readyFocus reads it: the bar's place, the tile's kind and ref (a shelf game by its path alone, its
// ref being an index into picks made again) and its entry's path.
static Uint32 focusIdent(void) {
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	int v[4] = {bar_focus ? 1 + bar_place : 0, t ? (int)t->kind : -1,
				t && t->kind != HOME_TILE_SHELF ? t->ref : 0, mostGone()};
	return View_fnvStr(View_fnv(2166136261u, v, sizeof(v)), e && e->path ? e->path : "");
}

// New shelves on List or Minimal: the rows again, the focus kept on its item (a shelf game by its path, else its row
// clamped). The shelves only ever append after the pins, so Continue and the pins never move.
static void listDataRelayout(void) {
	held_valid = false; // spent, as the Grid's: a later rebuild doesn't land on it
	Uint32 was = focusIdent();
	int* sel = minimalMode() ? &min_sel : &hl_dir.selected;
	HomeListItem it = HomeList_item(*sel, ngames, nshelf);
	HomeTileKind kind = it.kind == HOMELIST_GAME	? HOME_TILE_GAME
						: it.kind == HOMELIST_SHELF ? HOME_TILE_SHELF
													: HOME_TILE_CONTINUE;
	char path[MAX_PATH] = "";
	if (it.kind == HOMELIST_SHELF && it.ref < nshelf && shelf_games[it.ref])
		snprintf(path, sizeof(path), "%s", shelf_games[it.ref]->path);
	int old = *sel;
	if (minimalMode()) {
		shelvesSync();
		shelvesPick();
	} else {
		listBuild(false);
	}
	int row = listRowOf(kind, it.ref, path);
	*sel = row >= 0 ? row : HomeList_clampSel(old, ngames, nshelf);
	if (minimalMode())
		minRelayout();
	else
		listRelayout();
	if (focusIdent() != was) // the resume state is read again only for another item
		readyFocus();
}

static bool anyShelfShown(void) {
	for (int s = 0; s < HOME_SHELF_COUNT; s++)
		if (CFG_getHomeShelf(s))
			return true;
	return false;
}

// The shelves asked for once due, on Grid or List with a shelf shown or no Continue (Pick a game's "N games ready"
// counts the library from their result; the pick then takes nothing from a hidden shelf; a List with no Continue
// draws the Carousel), on the Carousel always (its All games card counts the library too), or on Minimal with a shelf
// shown. Before a rebuild (Continue as last built: the result's cached copy is there for the build) and after it
// (Continue as built now).
static void shelvesRequestIfDue(void) {
	int style = CFG_getHomeStyle();
	bool wanted = style == HOME_STYLE_CAROUSEL ||
				  ((style == HOME_STYLE_GRID || style == HOME_STYLE_LIST) && (anyShelfShown() || !cont)) ||
				  (style == HOME_STYLE_MINIMAL && anyShelfShown());
	if (shelves_due && wanted) {
		shelves_due = false;
		HomeShelves_request();
	}
}

// The cards read the stats when composed: a new result is looked at again (stampEpoch).
static void statsEpochSync(void) {
	if (HomeStats_gen() != built_stats) {
		built_stats = HomeStats_gen();
		card_epoch++;
	}
}

void ensureBuilt(void) {
	if (!screen || frame_held || !Home_active())
		return;
	long long minute = (long long)time(NULL) / 60;
	if (minute != stats_minute) { // the wall clock: it moves on across a sleep too
		stats_minute = minute;
		if (HomeStats_localDay(minute * 60) != stats_day)
			stats_due = true;
	}
	if (stats_due) {
		stats_due = false;
		stats_day = HomeStats_localDay(minute * 60);
		stats_wanted = true;
		shelves_due = true;
	}
	int style = CFG_getHomeStyle();
	// Home's own inputs only: a reset, the root list (the pins are borrowed from it) and the screen. Not the tab
	// generation: stepping tabs alone changes nothing Home shows.
	bool rebuilt = need_rebuild || built_root != ((Directory*)stack->items[0])->serial || built_w != screen->w ||
				   built_h != screen->h || built_scale != homeScale() || built_style != style ||
				   built_top != (int)MenuTabs_topRowKept() || built_bottom != (int)bottomRow();
	if (rebuilt)
		rebuild();
	if (stats_wanted && !((style == HOME_STYLE_LIST && cont) || style == HOME_STYLE_MINIMAL)) {
		stats_wanted = false;
		if (CFG_getHomeStats()) // hidden, no stat card is drawn: nothing to count
			HomeStats_request();
	}
	shelvesRequestIfDue();
	if (rebuilt)
		return;
	if (gridMode()) {
		// new shelves (copied only when the worker published), Art type, the cards shown or the Most played card's
		// game: the items again, the focus kept
		HomeStats st;
		currentStats(&st);
		statsEpochSync();
		if (HomeShelves_gen() != shelf_gen || built_art != CFG_getHomeGridArt() || built_cards != gridCards(&st) ||
			strcmp(statsTopPath(&st), most_path) != 0) {
			// relaid out in place, the focus kept by identity: a hold taken for it (the Layout panel's Art type) is
			// spent, so a later rebuild doesn't land on it
			held_valid = false;
			Uint32 was = focusIdent();
			grid_data_relayout = true;
			relayout();
			grid_data_relayout = false;
			if (focusIdent() != was) // the resume state is read again only for another item (a stat or two)
				readyFocus();
		}
		return;
	}
	if (listMode() || minimalMode()) { // new shelves append their rows
		if (HomeShelves_gen() != shelf_gen)
			listDataRelayout();
		return;
	}
	// the Carousel: new shelves, the stat cards shown or the Most played card's game: the items again, the selection
	// kept on its item
	HomeStats st;
	currentStats(&st);
	statsEpochSync();
	if (HomeShelves_gen() != shelf_gen || car_built_cards != carCards(&st) || strcmp(statsTopPath(&st), most_path) != 0) {
		held_valid = false; // spent, as the Grid's: a later rebuild doesn't land on it
		Uint32 was = focusIdent();
		carBuild(false);
		card_epoch++;
		if (focusIdent() != was)
			readyFocus();
	}
}

void Home_reset(void) {
	need_rebuild = true;
}

void Home_frameHold(bool hold) {
	frame_held = false;
	if (hold)
		ensureBuilt(); // the frame's one update: new shelves land here, before anything reads the List
	frame_held = hold;
}

///////////////////////////////////////
// Game info

// A lookup a card's stamp read was still on its way (GameInfo, HomeArt): the card is looked at again next frame
// instead of keeping its stamp (cachedCard).
bool stamp_waiting = false;

// The game's info as Home shows it (Layouts > Home > INFO: the play time and the achievements each dropped while
// hidden), false while GameInfo hasn't got it yet (queued then) or with both hidden. Continue's is kept once it came
// (asked for on rebuild), so its card doesn't ask GameInfo again.
bool infoFor(const char* path, GameInfo* out) {
	if (!path || !GameInfo_pageShows(INFO_PAGE_HOME))
		return false;
	bool is_cont = cont && path == cont->path;
	if (is_cont && cont_info_ready) {
		*out = cont_info;
	} else {
		if (!GameInfo_get(path, out)) {
			stamp_waiting = true;
			return false;
		}
		if (is_cont) {
			cont_info = *out;
			cont_info_ready = true;
		}
	}
	GameInfo_forPage(INFO_PAGE_HOME, out);
	return true;
}

// infoFor for a caption made ahead (a neighbour's): asked behind the selection's request (GameInfo_prefetch), never
// displacing it; false while it isn't there yet.
bool infoAhead(const char* path, GameInfo* out) {
	if (!path || !GameInfo_pageShows(INFO_PAGE_HOME))
		return false;
	if (cont && path == cont->path && cont_info_ready)
		*out = cont_info;
	else if (!GameInfo_prefetch(path, out))
		return false;
	GameInfo_forPage(INFO_PAGE_HOME, out);
	return true;
}
