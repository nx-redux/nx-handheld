#ifndef ROWVIEW_H
#define ROWVIEW_H

#include "sdl.h"
#include <stdbool.h>

// The Carousel and Backdrop styles over the current Directory `top`, one row with the selection in the middle,
// driven by one eased position:
// - the main-menu Carousel (Consoles, Collections, Tools): the frameless row on its tab's slot (Cut_menuRow), no
//   caption, every console and collection with its own "N games" in the ink, riding and dimming with its item; the
//   Consoles row over the selected console's controller, or its background (Layouts > Consoles background);
// - a game list's Carousel: its cards, or its cut-outs (drawn as the Backdrop style), the caption under or beside
//   them, with Layouts > Backdrop on over the selected game's picture (carousel_picture.c).
// GameList_render/GameList_handleInput delegate here; the tab row, the title and the hint bar stay theirs. No info
// band. rowview.c is the view (the slide, input, body fill, Backdrop picture, render and prefetch); the rows it draws
// are rowview_menu.c's (the main-menu rows), rowview_cards.c's (the card row and its caption) and rowview_cuts.c's
// (the cut-out row), on rowview_draw.c's primitives and rowview_items.c's item cache.

bool RowView_active(void); // the style is Carousel or Backdrop (and not Home)
// The list on screen is the Tools listing drawn in the tool slot (a game list whose drawn style is Backdrop, in a tools
// folder): the Tools tab's row, never a stack.
bool RowView_toolSlotList(void);
// The Consoles tab's Carousel with Layouts > Consoles background: Background: the selected console's own
// .media/bg.png (else the global bg.png) on the background layer, as the List, the row's body left transparent over
// it.
bool RowView_consoleBackground(void);
// nextui.c, before the top band and the bar: a game list Carousel's Backdrop picture (carousel_picture.c: the
// selected game's picture, faint, crossfading) drawn full screen as the bottom-most layer of `screen`. Draws nothing
// on any other screen, the main-menu tabs included, nor with Layouts > Backdrop off. Returns whether a picture is on
// screen.
bool RowView_renderPicture(SDL_Surface* screen);
// RowView_renderPicture will paint every pixel of the screen this frame (a picture's game list drawn the software way:
// the picture, or black): the caller can skip clearing it first. Drawn as GPU sprites the picture is under the screen
// instead, its body transparent: false then.
bool RowView_paintsScreen(void);
// The screen shows a game list with the Backdrop picture (however it is drawn).
bool RowView_hasPicture(void);
// The current game row draws as GPU sprites (Carousel, Backdrop; not under a context menu): with the Backdrop picture
// it leaves the screen's body transparent, the picture under it.
bool RowView_gameSprites(void);
// The body: the row (far items first), the caption, plain black under a row without a picture (no hints).
void RowView_render(SDL_Surface* screen, int lastScreen);
// The D-pad only: LEFT/RIGHT step the selection (at the root a fresh press past an end switches tab; a held key and
// game lists stop), UP/DOWN do nothing. Returns true when it handled a D-pad press; false for every other button.
bool RowView_handleInput(unsigned long now, bool* dirty);
// The slide or the picture crossfade is running (one settled frame after each).
bool RowView_animating(void);
// Build ahead (between frames: no redraw) the items the last frame's row needs next, until `deadline` (SDL ticks):
// the selection's neighbours (plain and lit) and the items a step brings into view. The Vertical orientation's stack
// builds its own. True while more remains; false once done, or when the row it was for is gone (the next render
// starts it again).
bool RowView_prefetchStep(Uint32 deadline);
// Prefetch (built between frames, never forcing one; Home's Carousel shares the budget): it may run through a single
// step's slide once the slide is this far through, and stops at the caller's deadline (SDL ticks, wrap-safe).
#define PREFETCH_SLIDE_SHARE 0.6f
static inline bool RowView_pastDeadline(Uint32 deadline) {
	return (Sint32)(SDL_GetTicks() - deadline) >= 0;
}
// A job ahead is only started when what it usually costs still fits before the deadline: a caption (its text, ~5-8 ms
// on the Brick) or a texture upload begun with 2 ms left ran past the next frame's start, a late frame. Costs are
// learned per kind (RowView_jobDone with the job's start ticks; a cache hit, under a ms, teaches nothing).
typedef enum { PF_JOB_CAPTION,
			   PF_JOB_ITEM,
			   PF_JOB_COUNT } PrefetchJob;
bool RowView_jobFits(Uint32 deadline, PrefetchJob job);
void RowView_jobDone(PrefetchJob job, Uint32 t0);

// B out of a game list with the Backdrop picture (menu_transition.h): the outgoing screen, its last picture included,
// fades to black over 0.35 s, then the list closes. RowView_beginExit starts it when a picture is on screen and
// animations are on, and returns false otherwise (close now). While it runs the caller handles no input: once per frame
// RowView_exitStep says when to close (the time is up, or a key was pressed: close, then handle that key on the
// returned-to screen). RowView_renderExit darkens the finished frame (nextui.c, after the body and the hints). A launch
// never fades.
bool RowView_beginExit(void);
bool RowView_exiting(void);
bool RowView_exitStep(bool key_pressed);
void RowView_renderExit(SDL_Surface* screen);
// GPU sprite mode for the Consoles carousel and a game list's Carousel and Backdrop (both orientations; the Grid
// marks its frames too): while on, the row's pictures become GPU sprites (PLAT_spriteAdd) instead of software blits.
// RowView_takeSpritesUsed: whether this frame drew any (then cleared), so the host can upload only the screen rows
// that changed. RowView_takeBodyChanged: this frame's row filled the screen's body anew (another kind of frame came
// before it): the host must upload the screen whole this once.
void RowView_beginSprites(bool on);
bool RowView_takeSpritesUsed(void);
bool RowView_takeBodyChanged(void);
// The placeholder case of a game without box art in a cut-out's place w x h px, cached by the row's items (valid until
// a later RowView_* call evicts it: use it within the frame); NULL while its abstract plate is being made. *gen (NULL:
// not wanted): the case's generation for HomeArt_drained, its grey copy as a box's. Every Carousel's cut-outs draw it
// (CarItems_cutCase).
SDL_Surface* RowView_placeholderCase(const char* rom_path, int w, int h, unsigned* gen);
// Free the cached surfaces and the per-list item kinds.
void RowView_quit(void);

#endif // ROWVIEW_H
