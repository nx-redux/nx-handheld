#ifndef STACKVIEW_H
#define STACKVIEW_H

#include "sdl.h"
#include <stdbool.h>

// The Vertical orientation: the Carousel's row stood on end, over the current Directory `top`,
// driven by one eased position (stack_model.c):
// - the Consoles Carousel-Vertical (Collections and Tools never turn) with the row's frameless slots
//   (rowview_shared.h), centred, fading 20 dp to black at the body's edges;
// - a game list's: its cards or its cut-outs at one side, the game caption beside them, over the Backdrop picture or
//   black, fading 20 dp into it at the body's edges.
//
// rowview.c delegates here while it is active (RowView_render, RowView_handleInput, RowView_animating), so the rest
// of GameList treats it as the Carousel it is: the tab row, the hint bar and every button but the D-pad stay
// GameList's.

// The Consoles tab in Carousel, or a game list in Carousel or Backdrop, whose effective orientation is Vertical
// (GameList_currentOrientation); never the Tools listing (RowView_toolSlotList).
bool StackView_active(void);
// The body: the stack (far items first) and its edge fade. The Consoles stack: its slots, each with its "N games",
// fading to black. A game list's: its cards or cut-outs at one side, the caption beside the selection, fading into the
// Backdrop picture or black. Over the black RowView_render laid.
void StackView_render(SDL_Surface* screen, int lastScreen);
// The D-pad only (Stack_navigate): UP/DOWN step, wrapping past an end on a fresh press; at the root LEFT/RIGHT switch
// tab on a fresh press, in a game list they do nothing. True when it handled a D-pad key.
bool StackView_handleInput(bool* dirty);
// The slide or lit crossfade is running (one settled frame after it).
bool StackView_animating(void);
// RowView_prefetchStep for the stack: builds ahead, until `deadline`, what the last frame's stack needs next. True
// while more remains.
bool StackView_prefetchStep(Uint32 deadline);
// A stack's edge fade over the screen's rows [top, top + h) at its whole width, for a stack drawn elsewhere (Home's
// Carousel stood on end): what is drawn between Begin and End fades out over STACK_EDGE_FADE_DP at both ends, into
// the picture under it (picture: a Backdrop picture drawn into the screen, or as GPU sprites under it) or to black.
// sprites: the stack is drawn as GPU sprites.
void StackView_edgeFadeBegin(SDL_Surface* screen, int top, int h, bool picture, bool sprites);
void StackView_edgeFadeEnd(SDL_Surface* screen);
// Forget the list the position belongs to: the next frame snaps (the row drew instead, or nothing did).
void StackView_forget(void);
// StackView_forget, and free what the stack keeps between frames.
void StackView_quit(void);

#endif // STACKVIEW_H
