#ifndef NX_LIBRETRO_H
#define NX_LIBRETRO_H

// Environment calls of our own, between minarch and the cores we build or patch.
// Any other frontend answers false to them, which leaves the core as it was.
// A core built from its own tree repeats the few lines it needs: the number and the
// struct may not change.

#include "libretro.h"

// Why the core does not take the state it was given (const struct nx_state_refused*).
// Call it from retro_unserialize, which then returns false, or from a later
// retro_run when only that finds out.
#define NX_ENVIRONMENT_STATE_REFUSED (RETRO_ENVIRONMENT_PRIVATE | 0x4e01)

// This state will never load, so asking again is no use. Not for "not yet": without
// the call minarch offers a resume again on every frame for about 5 s.
#define NX_STATE_NEVER 0
// The state would load, but the card holds other game data (save_path) than it does.
// true: do not load it, the player is asked first; false: load it.
#define NX_STATE_OLDER_SAVE 1

#define NX_STATE_REASON_MAX 48 // what fits on the screen after "Resume failed - "

struct nx_state_refused {
	unsigned why;		   // NX_STATE_*
	const char* reason;	   // NX_STATE_NEVER: a few words for the player, or NULL
	const char* save_path; // NX_STATE_OLDER_SAVE: the file with the game's own save
};

#endif
