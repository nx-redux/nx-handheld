// Home's input: the focus moves of each layout and the bottom row, A, X and MENU.

#include "home.h"
#include "home_internal.h"

#include <math.h>

#include "api.h"
#include "config.h"
#include "defines.h"
#include "utils.h"

#include "carousel_draw.h"
#include "carousel_place.h"
#include "gamelist.h"
#include "optionsmenu.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "imgloader.h" // screen
#include "launcher.h"
#include "list_window.h"
#include "menustyle_model.h"
#include "menutabs.h"
#include "minimal_draw.h"
#include "view_common.h"

///////////////////////////////////////
// Input

// The Grid's focus on item i: every tile whose look changes crossfades from the look it had (from_bar: the bar held
// the focus), and the page scrolls to the item's row (the only thing that scrolls it).
static void gridSetFocus(int i, bool from_bar) {
	grid_prev = grid_sel;
	grid_prev_bar = from_bar;
	grid_sel = i;
	GridMotion_focus(&grid_motion, HomeGrid_scrollFor(&grid, grid_sel));
	readyFocus();
}

// The Carousel's selection on item i: the row slides there from wherever it is (a held D-pad retargets the slide, as
// the game lists' Carousel).
static void setCarFocus(int i) {
	if (i != car_sel)
		CarSlide_to(&home_slide, (float)i, false);
	car_sel = i;
	readyFocus();
}

// The Carousel's focus into the bottom row (on its place) or back to the row (on item i, the one it was left from):
// the row's greying eases from where it is.
static void carBarFocus(bool on, int place, int i) {
	float rf = rowFocus();
	bar_focus = on;
	if (on)
		bar_place = place;
	else
		car_sel = i;
	tweenStart(&focus_tw);
	float p = on ? 1.0f - rf : rf; // the progress that gives the focus the row has now
	if (focus_tw.active)
		focus_tw.start -= (Uint32)(p * CAR_LIT_MS + 0.5f);
	readyFocus();
}

// The Carousel's D-pad (HomeCar_step) over its row and the bottom row's places after it: along the row (stood on end:
// UP / DOWN along the stack, DOWN past its end to the first tool), into the bottom row and back on a fresh press (a
// held key stops at the row it is on), past an end the next tab on a fresh press.
static void carMove(HomeDir dir, bool fresh, bool* dirty) {
	int index = bar_focus ? car_n + bar_place : car_sel;
	bool vertical = CFG_getHomeOrient3() != MENU_ORIENT3_HORIZONTAL;
	HomeCarMove m = HomeCar_step(index, car_n, dir, car_n, car_n + bar.n - 1, car_sel, vertical);
	if (m.act == HOMECAR_SWITCH_TAB) {
		if (fresh)
			GameList_switchTab(m.dir, dirty);
		return;
	}
	if (m.act != HOMECAR_TO)
		return;
	bool to_bar = m.index >= car_n;
	if (to_bar != bar_focus && !fresh)
		return;
	if (to_bar != bar_focus)
		carBarFocus(to_bar, m.index - car_n, m.index);
	else if (to_bar) {
		bar_place = m.index - car_n;
		readyFocus();
	} else
		setCarFocus(m.index);
	*dirty = true;
}

// Resume (save state) or play, exactly as the list's A does (Settings > System > A resumes: off starts fresh); Home
// marks the launch so the return opens Home.
static void launchGame(Entry* e) {
	readyResume(e);
	resume.should_resume = CFG_getAResumes() && resume.can_resume;
	MenuTabs_markHomeLaunch();
	Entry_open(e);
	resume.should_resume = false; // openRom consumed it; never left set when nothing launched
}

static void activate(bool* dirty) {
	*dirty = true;
	const HomeTile* t = focusedTile();
	if (!t) {
		if (bar_focus) // "+N": the Tools tab, or its list pushed over Home while the tab is hidden
			GameList_openOrPushTab(MENU_TAB_TOOLS, dirty);
		return;
	}
	Entry* e = tileEntry(t);
	switch (t->kind) {
	case HOME_TILE_MONTH:
		if (gameTracker()) {
			MenuTabs_markHomeLaunch();
			Entry_open(gameTracker());
		}
		break;
	case HOME_TILE_ALL: // the Games tab, or its list pushed over Home while the tab is hidden
		if (allOpens())
			GameList_openOrPushTab(MENU_TAB_GAMES, dirty);
		break;
	case HOME_TILE_MOST:
	case HOME_TILE_SHELF:
		if (e) { // a game whose file went since the shelves were read: nothing (it leaves on the next rebuild)
			if (exists(e->path))
				launchGame(e);
		} else if (t->kind == HOME_TILE_MOST && mostGone() && gameTracker()) { // its game is gone: Game Tracker
			MenuTabs_markHomeLaunch();
			Entry_open(gameTracker());
		}
		break;
	case HOME_TILE_CONTINUE:
		if (cont)
			launchGame(cont);
		else if (pickGameTab() != MENU_TAB_COUNT) // Pick a game: Consoles, or Games while Consoles is hidden
			GameList_openTab(pickGameTab(), dirty);
		break;
	case HOME_TILE_TOOL:
		if (e && GameList_settingsPinAllows(e)) { // simple mode's Settings PIN
			MenuTabs_markHomeLaunch();
			Entry_open(e);
		}
		break;
	case HOME_TILE_GAME:
		if (!e)
			break;
		if (plainDir(t))
			Entry_open(e); // a legacy pinned folder opens as a list
		else
			launchGame(e);
		break;
	}
}

// X: the focused game's save state (xResumes), Home marking the launch as its A does.
static void resumeFocused(bool* dirty) {
	const HomeTile* t = focusedTile();
	Entry* e = tileEntry(t);
	if (!e || !xResumes(t))
		return;
	// a shelf game or the Most played card's game whose file went since it was picked: nothing, as A
	if ((t->kind == HOME_TILE_SHELF || t->kind == HOME_TILE_MOST) && !exists(e->path))
		return;
	readyResume(e);
	if (!resume.can_resume)
		return;
	resume.should_resume = true;
	MenuTabs_markHomeLaunch();
	Entry_open(e);
	resume.should_resume = false; // openRom consumed it; never left set when nothing launched
	*dirty = true;
}

// Into the bar from the layout (a fresh press past its first or last row) at the place nearest x (px): the layout
// shows no selection meanwhile; the Grid's tiles crossfade to their looks with no row focused, its scroll kept.
static void barEnter(int x) {
	bar_focus = true;
	bar_place = HomeBar_nearest(&bar, x);
	if (bar_place < 0)
		bar_place = 0;
	grid_motion.look.active = false;
	if (gridMode()) {
		grid_prev = grid_sel;
		grid_prev_bar = false;
		tweenStart(&grid_motion.look);
	}
	readyFocus();
}

// Out of the bar: UP to the layout's last row, DOWN to its first, at the item nearest the place's centre (the List's
// and the Minimal's rows are one column). Not the Carousel's (carMove).
static void barLeave(bool up) {
	int x = bar.x[bar_place] + bar.sq / 2;
	bar_focus = false;
	if (minimalMode()) {
		minSetSel(up ? minCount() - 1 : 0);
		return;
	}
	if (listMode()) {
		int n = hl_entries ? hl_entries->count : 0;
		hl_dir.selected = ListWindow_reload(n, GameList_homeRows(), up ? n - 1 : 0, &hl_dir.start,
											&hl_dir.end);
		readyFocus();
		return;
	}
	int i = HomeGrid_nearestInRow(&grid, up ? grid.rows - 1 : 0, (float)x);
	gridSetFocus(i >= 0 ? i : 0, true);
}

// The D-pad on the bar: LEFT/RIGHT along it (past an end the tab switches, a fresh press only); UP back to the layout's
// last row; DOWN wraps to its first, a fresh press only (a held key stops at the edge, as the List's wrap does).
static void barMove(HomeDir dir, bool fresh, bool* dirty) {
	if (dir == HOME_DIR_LEFT || dir == HOME_DIR_RIGHT) {
		int step = dir == HOME_DIR_LEFT ? -1 : 1, to = bar_place + step;
		if (to >= 0 && to < bar.n) {
			bar_place = to;
			readyFocus();
			*dirty = true;
		} else if (fresh) {
			GameList_switchTab(step, dirty);
		}
		return;
	}
	if (dir == HOME_DIR_UP || fresh) {
		barLeave(dir == HOME_DIR_UP);
		*dirty = true;
	}
}

bool Home_handleInput(unsigned long now, bool* dirty) {
	if (!screen || !Home_active())
		return false;
	ensureBuilt();
	if (min_glide.dir && !minimalMode())
		min_glide.dir = 0;
	minGlideStep(dirty);
	if (min_open.active) { // the Minimal's open band: the item opens once it has gone dark; nothing else meanwhile
		if (MinOpen_done(&min_open)) {
			min_open.active = false;
			activate(dirty);
		}
		*dirty = true;
		return true;
	}

	if (PAD_tappedMenu(now)) {
		// the focused item's menu; nothing focused ("Pick a game", a fresh card): THIS PAGE alone (Layout, the hidden
		// tabs), so Tools > Settings stays reachable from Home
		OptionsMenu_openForHome(tileEntry(focusedTile()));
		*dirty = true;
		return true;
	}

	static const struct {
		int btn;
		HomeDir dir;
	} dpad[] = {{BTN_UP, HOME_DIR_UP}, {BTN_DOWN, HOME_DIR_DOWN}, {BTN_LEFT, HOME_DIR_LEFT}, {BTN_RIGHT, HOME_DIR_RIGHT}};
	for (size_t i = 0; i < sizeof(dpad) / sizeof(dpad[0]); i++) {
		if (!PAD_justRepeated(dpad[i].btn))
			continue;
		bool into_bar = bar.n > 0 && PAD_justPressed(dpad[i].btn); // a fresh press past the first or last row
		if (carousel()) {										   // the row and the bottom row's places after it, one D-pad
			carMove(dpad[i].dir, PAD_justPressed(dpad[i].btn), dirty);
			return true;
		}
		if (bar_focus) {
			barMove(dpad[i].dir, PAD_justPressed(dpad[i].btn), dirty);
			return true;
		}
		if (minimalMode()) { // UP/DOWN one name, a fresh press at either end wrapping to the other (as the List);
			// LEFT/RIGHT tab
			bool fresh = PAD_justPressed(dpad[i].btn);
			int n = minCount();
			if (dpad[i].dir == HOME_DIR_LEFT || dpad[i].dir == HOME_DIR_RIGHT) {
				if (fresh)
					GameList_switchTab(dpad[i].dir == HOME_DIR_LEFT ? -1 : 1, dirty);
			} else if (!fresh && animationsOn()) { // held: glide (from the first repeat on)
				int dir = dpad[i].dir == HOME_DIR_UP ? -1 : 1;
				if (min_glide.dir != dir)
					minGlideStart(dir);
			} else if (dpad[i].dir == HOME_DIR_UP) {
				if (min_sel > 0)
					minSetSel(min_sel - 1);
				else if (into_bar) // the bar is part of the wrap (the names' left edge nearest)
					barEnter(Home_edgePx());
				else if (fresh && n > 1)
					minSetSel(n - 1);
			} else if (min_sel < n - 1) {
				minSetSel(min_sel + 1);
			} else if (into_bar) {
				barEnter(Home_edgePx());
			} else if (fresh && n > 1) {
				minSetSel(0);
			}
			*dirty = true;
			return true;
		}
		if (listMode()) { // as the main menu's List: UP/DOWN one row (a fresh press wraps), LEFT/RIGHT switch tab
			bool fresh = PAD_justPressed(dpad[i].btn);
			if (dpad[i].dir == HOME_DIR_LEFT || dpad[i].dir == HOME_DIR_RIGHT) {
				if (fresh) // fresh press only, so holding doesn't cycle
					GameList_switchTab(dpad[i].dir == HOME_DIR_LEFT ? -1 : 1, dirty);
				return true;
			}
			int n = hl_entries ? hl_entries->count : 0, sel = hl_dir.selected;
			if (n > 0 && into_bar && (dpad[i].dir == HOME_DIR_UP ? sel == 0 : sel == n - 1)) {
				barEnter(Home_edgePx()); // the bar is part of the wrap (the rows' text nearest)
				*dirty = true;
				return true;
			}
			if (n > 0 && ListWindow_step(n, GameList_homeRows(), dpad[i].dir == HOME_DIR_UP ? -1 : 1,
										 fresh, &sel, &hl_dir.start, &hl_dir.end)) {
				hl_dir.selected = sel;
				readyFocus();
				*dirty = true;
			}
			return true;
		}
		// the Grid: along a row, to the adjacent row's nearest item; past a row's end a fresh press switches tab, past
		// the first or last row it reaches the bar (or wraps)
		bool fresh = PAD_justPressed(dpad[i].btn);
		int to = grid_sel;
		HomeGridMove m = HomeGrid_step(&grid, &to, dpad[i].dir, bar.n > 0, fresh);
		if (m == HOMEGRID_MOVED) {
			gridSetFocus(to, false);
			*dirty = true;
		} else if (m == HOMEGRID_TO_BAR) {
			barEnter((int)lroundf(HomeGrid_centreX(&grid, grid_sel)));
			*dirty = true;
		} else if (fresh && (m == HOMEGRID_TAB_PREV || m == HOMEGRID_TAB_NEXT)) {
			GameList_switchTab(m == HOMEGRID_TAB_PREV ? -1 : 1, dirty);
		}
		return true;
	}

	if (PAD_justReleased(BTN_RESUME) && !PAD_isPressed(BTN_L2) && !PAD_isPressed(BTN_R2) && xResumes(focusedTile())) {
		resumeFocused(dirty);
		return true;
	}

	if (PAD_justPressed(BTN_A)) {
		if (minimalMode() && !bar_focus && minOpenStart()) { // the band first; activate() once it has gone dark
			*dirty = true;
			return true;
		}
		activate(dirty);
		return true;
	}
	return false;
}
