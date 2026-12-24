#ifndef UI_PROGRESSMODAL_H
#define UI_PROGRESSMODAL_H

#include "sdl.h"
#include <stdbool.h>

// One frame of a progress page: the menu bar (title, or "tool | page" when page is set), a status line over an
// optional bar with a detail line under it (UI_renderDownloadProgress) and, when cancellable, a "B CANCEL" hint.
typedef struct {
	const char* tool;	// menu bar title (NULL: no bar)
	const char* page;	// optional page name after the tool's
	const char* status; // over the bar
	const char* detail; // under the bar (NULL or "" for none)
	int progress;		// 0-100; < 0 draws no bar
	bool cancellable;	// shows B CANCEL and lets B call on_cancel
} UIProgressFrame;

// Clears the screen and draws the frame; does not flip.
void UI_renderProgressFrame(SDL_Surface* screen, const UIProgressFrame* f);

// Fills *f for this frame from the worker's state (the strings must stay valid until the next call); returns true
// once the work is over.
typedef bool (*UIProgressPoll)(void* ctx, UIProgressFrame* f);

// The power-aware loop round a worker that runs elsewhere (a thread, a child process): polls it each frame, redraws
// only when what the frame shows changed (or the status bar, or a wake), and keeps PWR_update running so sleep and
// the power button work. B on a cancellable frame calls on_cancel once (it asks the worker to stop; the loop still
// waits for poll to report the end). Ends when poll returns true, or at once when *quit_flag (NULL: none) is set.
// Returns true when the work ended without a cancel or a quit. The closing press does not reach the caller.
bool UI_runProgressLoop(SDL_Surface* screen, UIProgressPoll poll, void (*on_cancel)(void* ctx), void* ctx,
						const volatile bool* quit_flag);

#endif // UI_PROGRESSMODAL_H
