// Work ahead between frames: the job budget every Carousel's prefetch shares, and its texture warm-up.

#include "carousel_prefetch.h"

#include "api.h"

// a first guess per kind, then what the jobs ahead took (only theirs: a caption made in a frame, under its input and
// render and the art threads' load, runs up to twice as long and would lock prefetch out)
static float job_cost_ms[CAR_JOB_COUNT] = {5.0f, 3.0f};

bool CarJob_fits(Uint32 deadline, CarJob job) {
	return (Sint32)(deadline - SDL_GetTicks()) >= (Sint32)(job_cost_ms[job] + 0.5f);
}

void CarJob_done(CarJob job, Uint32 t0) {
	Uint32 d = SDL_GetTicks() - t0;
	if (d >= 1) // built something (a hit costs nothing): a moving average of what they took
		job_cost_ms[job] = 0.75f * job_cost_ms[job] + 0.25f * d;
}

void CarWarm_reset(CarWarm* w, Uint32 epoch) {
	w->n = 0;
	w->epoch = epoch;
}

static bool warmFailed(const CarWarm* w, SDL_Surface* s) {
	for (int i = 0; i < w->n; i++)
		if (w->failed[i] == s)
			return true;
	return false;
}

bool CarWarm_texture(CarWarm* w, SDL_Surface* s, Uint32 deadline) {
	if (!s || s->userdata)
		return true;
	if (!w) {
		PLAT_textureForSurface(s);
		return true;
	}
	if (w->n >= CAR_WARM_FAILED_MAX || warmFailed(w, s))
		return true;
	if (!CarJob_fits(deadline, CAR_JOB_ITEM))
		return false;
	Uint32 t0 = SDL_GetTicks();
	if (!PLAT_textureForSurface(s))
		w->failed[w->n++] = s;
	CarJob_done(CAR_JOB_ITEM, t0);
	return true;
}
