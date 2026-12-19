#ifndef HOME_SHELVES_H
#define HOME_SHELVES_H

#include <stdbool.h>

#include "home_shelves_model.h"

// Home's shelves' candidates, read off the UI thread from the play log and the ROM index, and kept in
// .minui/home_shelves.txt between runs. nextui restarts after every game, so the play log has always changed on a
// return: the first request or get reads the cached result on the calling thread, whatever it was computed from, so
// the shelves are there on Home's first frame; the worker then recomputes when its inputs changed and publishes again.
// UI thread only, except HomeShelves_gen and HomeShelves_checkAsyncLoaded (any thread).
void HomeShelves_init(void);	// starts the worker; computes nothing yet
void HomeShelves_quit(void);	// stops and joins the worker
void HomeShelves_request(void); // (re)compute in the background if the inputs changed; requests coalesce
// Bumped on every publish: a caller that keeps a copy only copies again when it changed.
unsigned HomeShelves_gen(void);
// The latest result. False before the first one (out untouched).
bool HomeShelves_get(HomeShelfCands* out);
// True once after the worker published a new result (main loop: redraw).
bool HomeShelves_checkAsyncLoaded(void);

#endif // HOME_SHELVES_H
