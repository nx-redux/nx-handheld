#ifndef UI_TOAST_H
#define UI_TOAST_H

#include <stdbool.h>
#include <stdint.h>
#include "sdl.h"

#define TOAST_DURATION 3000

// Render toast notification to GPU layer (above all other content including scroll text).
// Call this at the end of your render function. Toast auto-hides after TOAST_DURATION.
void UI_renderToast(SDL_Surface* screen, const char* message, uint32_t toast_time);

// The same toast drawn over what its layer (LAYER_OVERLAY's) already holds, without clearing it: for a screen that
// keeps its own drawing on that layer (nextui's info band and panels), the toast drawn after them. No timing: the
// caller draws it on each frame it shows and takes it off (a clear of the layer, then its own redraw) when it is over.
void UI_drawToastOver(SDL_Surface* screen, const char* message);

// Takes `message`'s toast down when its time is up: clears the message and the
// GPU layer and marks the screen dirty, once. Call it on every loop iteration,
// before the dirty check, not only on the ones that draw. It does not ask for
// the frame that puts the toast up: whoever sets `message` marks the screen
// dirty too. The layer keeps the toast until then, so nothing else may draw on
// it (or clear it) meanwhile without the page being drawn again.
void UI_tickToast(char* message, uint32_t toast_time, bool* dirty);

// Clear toast from GPU layer (call when leaving screen or clearing state).
void UI_clearToast(void);

#endif // UI_TOAST_H
