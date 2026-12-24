#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_list_glide.h"
#include "ui_list.h"
#include "api.h"
#include "defines.h"
#include "config.h"

// Duration of the selection pill's glide to a new row, in milliseconds. The
// glide is time-based (elapsed vs SDL_GetTicks) so it lasts the same wall-clock
// time no matter how fast the caller redraws — lower = snappier. The number of
// interpolation frames is duration / frame time, and a nextui list frame takes
// ~30ms on device: 80ms would give ~3 frames, a snap; 150ms gives ~5
// evenly-paced ones, which with the smoothstep easing below read as a glide.
#define PILL_ANIM_MS 150


void UI_pillAnimSetTarget(PillAnimState* state, int target_y, int target_w, bool animate) {
	if (target_y == state->current_y && target_w == state->current_w && !state->active)
		return;

	// "Show menu animations" (Settings > Appearance) turns the glide off for
	// every list at this single choke point: the game list, ListView screens
	// and the search results all retarget through here.
	if (!animate || !CFG_getMenuAnimations()) {
		state->current_y = target_y;
		state->target_y = target_y;
		state->current_w = target_w;
		state->target_w = target_w;
		state->active = false;
		return;
	}

	state->start_y = state->current_y;
	state->target_y = target_y;
	state->start_w = state->current_w;
	state->target_w = target_w;
	state->start_time = SDL_GetTicks();
	state->active = true;
}

int UI_pillAnimTick(PillAnimState* state) {
	if (!state->active)
		return state->current_y;

	uint32_t elapsed = SDL_GetTicks() - state->start_time;
	if (elapsed >= PILL_ANIM_MS) {
		state->current_y = state->target_y;
		state->current_w = state->target_w;
		state->active = false;
		return state->current_y;
	}

	float t = (float)elapsed / PILL_ANIM_MS;
	// smoothstep (ease-in-out): peak velocity mid-glide so the travel itself is
	// visible (an ease-out quad puts ~75% of the distance into the first frames,
	// which reads as a snap).
	t = t * t * (3.0f - 2.0f * t);
	state->current_y = state->start_y + (int)((state->target_y - state->start_y) * t);
	state->current_w = state->start_w + (int)((state->target_w - state->start_w) * t);
	return state->current_y;
}

bool UI_pillAnimIsActive(PillAnimState* state) {
	return state->active;
}


ListGlideFrame UI_listGlideDrawAtY(ListGlide* g, SDL_Surface* screen,
								   const void* list_id, int target_y,
								   int band_y, int band_h,
								   int item_h, int pill_w, bool allow_anim) {
	ListGlideFrame f = {target_y, false};
	if (band_h <= 0)
		return f;

	// List content changed (or first ever draw): snap, never glide across
	// contexts (folder change, page push/pop, tab switch).
	bool list_changed = (list_id != g->list_id) || g->list_id == NULL;
	g->list_id = list_id;

	if (target_y != g->prev_target_y || list_changed ||
		(!allow_anim && g->anim.active)) {
		bool animate = allow_anim && !list_changed;
		// An idle jump of more than one row (wrap last<->first, page jump)
		// enters through the near edge in the direction of travel instead
		// of sweeping the whole band: seed the glide one row past the
		// target, on the side the pill is coming from. Mid-glide retargets
		// (held repeat) keep gliding from the current position instead.
		if (animate && !g->anim.active &&
			abs(target_y - g->anim.current_y) > item_h)
			g->anim.current_y = target_y +
								(g->anim.current_y > target_y ? -item_h : item_h);
		UI_pillAnimSetTarget(&g->anim, target_y, pill_w, animate);
		g->prev_target_y = target_y;
	}

	f.pill_y = UI_pillAnimTick(&g->anim);
	f.animating = UI_pillAnimIsActive(&g->anim);
	if (!f.animating) {
		// Width changes outside a glide (label refresh, truncation change)
		// snap directly — only selection moves animate.
		g->anim.current_w = pill_w;
		g->anim.target_w = pill_w;
	}

	if (pill_w > 0) {
		// Clip to the band so an edge-entry pill is revealed through the
		// first/last row instead of sliding over the menu/hint bars.
		SDL_Rect prev_clip;
		SDL_GetClipRect(screen, &prev_clip);
		SDL_SetClipRect(screen, &(SDL_Rect){0, band_y, screen->w, band_h});
		UI_drawListItemBg(screen,
						  &(SDL_Rect){UI_listPillX(), f.pill_y,
									  g->anim.current_w, item_h},
						  true);
		SDL_SetClipRect(screen, &prev_clip);
	}
	return f;
}

bool UI_listGlideRowSelected(const ListGlideFrame* f, int row_y, int item_h) {
	return abs(f->pill_y - row_y) * 2 < item_h;
}

bool UI_listGlideActive(ListGlide* g) {
	if (!g->anim.active)
		return false;
	// A glide can be abandoned mid-flight (screen exit, list emptied): only
	// a draw's tick clears `active`, so hooked dirty loops would spin
	// forever on screens that never draw this list. Once the glide's time
	// is up, finalize it here (tick clamps to target and clears active) and
	// report active one last time so the host draws exactly one settled
	// frame — on which f.animating is false, letting the marquee start.
	if (SDL_GetTicks() - g->anim.start_time >= PILL_ANIM_MS)
		UI_pillAnimTick(&g->anim);
	return true;
}
