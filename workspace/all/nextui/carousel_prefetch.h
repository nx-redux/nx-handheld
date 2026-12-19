#ifndef CAROUSEL_PREFETCH_H
#define CAROUSEL_PREFETCH_H

// Work ahead between frames, shared by every Carousel (a game list's row and stack, Home's): a deadline, per-kind job
// costs, and the textures made ahead. Built between frames, it never forces one.

#include "sdl.h"
#include <stdbool.h>

// Prefetch may run through a single step's slide once the slide is this far through, and stops at the caller's
// deadline (SDL ticks, wrap-safe).
#define CAR_PREFETCH_SLIDE_SHARE 0.6f
static inline bool CarJob_pastDeadline(Uint32 deadline) {
	return (Sint32)(SDL_GetTicks() - deadline) >= 0;
}
// A job ahead is only started when what it usually costs still fits before the deadline: a caption (its text, ~5-8 ms
// on the Brick) or a texture upload begun with 2 ms left ran past the next frame's start, a late frame. Costs are
// learned per kind (CarJob_done with the job's start ticks; a cache hit, under a ms, teaches nothing).
typedef enum { CAR_JOB_CAPTION,
			   CAR_JOB_ITEM,
			   CAR_JOB_COUNT } CarJob;
bool CarJob_fits(Uint32 deadline, CarJob job);
void CarJob_done(CarJob job, Uint32 t0);

// The textures made ahead whose upload the GPU refused on this row: skipped until it changes (each gets its own when
// drawn), so one that keeps failing doesn't keep the building going. epoch: the row the list was last cleared for
// (the caller's key).
#define CAR_WARM_FAILED_MAX 8
typedef struct {
	SDL_Surface* failed[CAR_WARM_FAILED_MAX];
	int n;
	Uint32 epoch;
} CarWarm;
// Another row (epoch, the caller's key for it): a texture that failed may be made now.
void CarWarm_reset(CarWarm* w, Uint32 epoch);
// s's texture made ahead (none for NULL, or one it has), a job of its own: false when its cost didn't fit before the
// deadline. A refused one is listed and skipped while w's list holds it (a full list skips every one). w NULL: made at
// once, untimed, with no failed list and no job accounting (the caller has its own pace).
bool CarWarm_texture(CarWarm* w, SDL_Surface* s, Uint32 deadline);

#endif
