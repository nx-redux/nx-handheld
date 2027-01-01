#ifndef UI_MODAL_H
#define UI_MODAL_H

#include "sdl.h"
#include "api.h" // PWR_callback_t
#include <stdbool.h>
#include <stdint.h>

// The power-aware blocking modal loop. The caller supplies render (draw
// only - the loop flips) and handle (poll input / advance state); handle
// returns UI_MODAL_CONTINUE to keep looping, UI_MODAL_DIRTY to force a
// redraw without ending the loop, or any value >= 0 to end the loop with
// that result.
enum { UI_MODAL_CONTINUE = -1,
	   UI_MODAL_DIRTY = -2 };
typedef struct {
	SDL_Surface* screen;
	void (*render)(SDL_Surface* screen, void* ctx); // draw only; loop flips
	int (*handle)(void* ctx);						// UI_MODAL_CONTINUE / UI_MODAL_DIRTY / >=0 ends loop with that result
	void* ctx;
	const volatile bool* quit_flag; // optional external abort (returns -1); NULL to ignore
	uint32_t timeout_ms;			// 0 = none; expiry returns -1
	bool clear_layers;				// GFX_clearLayers(LAYER_ALL) on entry + exit (GPU sprites are dropped either way)
	bool reset_pad;					// trailing PAD_poll(); PAD_reset();
	PWR_callback_t before_sleep;	// as PWR_update's; NULL = none
	PWR_callback_t after_sleep;
} UI_ModalOpts;
int UI_modalLoop(const UI_ModalOpts* o);

#endif // UI_MODAL_H
