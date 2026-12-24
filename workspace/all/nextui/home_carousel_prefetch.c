// What a step on Home's Carousel shows next, built between frames (Home_prefetchStep).

#include "home_carousel_internal.h"

#include "carousel_draw.h"
#include "carousel_prefetch.h"
#include "carousel_place.h"
#include "gameinfo.h"
#include "homeart.h"
#include "imgloader.h" // screen

CarPrefetch car_pf = {0};
// The selection's neighbours (sel - 1, sel + 1) whose caption made ahead came without their game info, as of GameInfo's
// generation gen: not made again on this row until GameInfo has another result, so a row at rest doesn't ask the
// worker for the same info again on every frame.
CarAheadInfo car_ahead_info = {0};

// Item i's caption made ahead (ahead: a neighbour's, its game info asked behind the selection's), then its texture
// (armed in sprite frames only); false when it stopped at the deadline. *lacks (when done): carCaption's.
static bool carPrefetchCaption(int i, bool ahead, Uint32 deadline, bool* lacks) {
	CarCaption cc;
	float beside_bottom;
	bool no_info = carRowCaption(i, (float)i, car_pf.screen_w, ahead, &cc, &beside_bottom);
	if (CarDraw_prefetchCaption(&cc.spec, true, deadline, &car_warm) != CAR_AHEAD_DONE)
		return false;
	*lacks = no_info;
	return true;
}

// Item i's looks made ahead (carItemLooks: its pictures asked for, its grey copy and Home's cards composed), then their
// textures; false when it stopped at the deadline.
static bool carPrefetchItem(int i, Uint32 deadline) {
	if (!CarJob_fits(deadline, CAR_JOB_ITEM))
		return false;
	Uint32 t0 = SDL_GetTicks();
	SDL_Surface* looks[4];
	int n = carItemLooks(i, looks);
	CarJob_done(CAR_JOB_ITEM, t0);
	for (int k = 0; k < n; k++)
		if (!CarWarm_texture(&car_warm, looks[k], deadline))
			return false;
	return true;
}

// Whether a step either way can show item i: within the stack's drawn items or one past them; a cut-out in view with
// the row at the selection or a step from it; a card within the selection's window (capped to the picture pool) or
// one past it.
static bool carPrefetchWanted(int i) {
	if (i < 0 || i >= car_n)
		return false;
	if (cg.vert)
		return i >= car_pf.first - 1 && i <= car_pf.last + 1;
	int sel = car_pf.sel;
	if (cg.row.cut) {
		for (int at = sel - 1; at <= sel + 1; at++)
			if (at >= 0 && at < car_n && carCutInView(i, (float)at))
				return true;
		return false;
	}
	int first, last;
	Car_window((float)sel, car_n, cg.row.reach, &first, &last);
	Car_windowCap((float)sel, HOMEART_CARD_ROW_MAX, &first, &last);
	return i >= first - 1 && i <= last + 1;
}

bool Home_prefetchStep(Uint32 deadline) {
	if (!car_pf.armed)
		return false;
	// the row it was armed for is gone (another tab or layout, a rebuild, a new size, a moved selection): nothing until
	// the next render arms it again
	if (!Home_active() || !carousel() || !screen || screen->w != car_pf.screen_w || car_n != car_pf.n ||
		car_sel != car_pf.sel || bar_focus != car_pf.bar_focus || (bar_focus && bar_place != car_pf.bar_place)) {
		car_pf.armed = false;
		return false;
	}
	// not through the first part of a single step's slide (a held D-pad's retargets build the target's neighbours)
	if (!CarSlide_gate(&home_slide, CAR_PREFETCH_SLIDE_SHARE))
		return true;
	int sel = car_pf.sel;
	// the selection's own caption first when the frame showed an older one of it
	bool lacks;
	if (car_cap_wait.refresh) {
		if (!carPrefetchCaption(sel, false, deadline, &lacks))
			return true;
		CarDraw_captionRefreshed(&car_cap_wait);
	}
	// read before the neighbours ask: a result landing after their miss moves it
	unsigned gen = GameInfo_generation();
	if (gen != car_ahead_info.gen) {
		car_ahead_info.gen = gen;
		car_ahead_info.lacks[0] = car_ahead_info.lacks[1] = false;
	}
	for (int di = 1; di >= -1; di -= 2) {
		int k = di > 0;
		if (sel + di < 0 || sel + di >= car_n || car_ahead_info.lacks[k])
			continue;
		if (!carPrefetchCaption(sel + di, true, deadline, &lacks))
			return true;
		car_ahead_info.lacks[k] = lacks;
	}
	// the items nearest first, out to those a step brings into view
	for (int d = 0; d < car_n; d++) {
		bool any = false;
		for (int sign = 1; sign >= (d ? -1 : 1); sign -= 2) {
			int i = sel + sign * d;
			if (!carPrefetchWanted(i))
				continue;
			any = true;
			if (!carPrefetchItem(i, deadline))
				return true;
		}
		if (!any && d > 1)
			break; // past both ends of what a step shows
	}
	car_pf.armed = false;
	return false;
}
