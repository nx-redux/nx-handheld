#ifndef UI_DETAILCARD_H
#define UI_DETAILCARD_H

#include <stdbool.h>
#include "sdl.h"

// ---- Status header ----

typedef struct {
	const char* text; // NULL or "": the line's height is kept, so the ones under it don't shift
	SDL_Color color;
} UIHeaderLine;

// A status summary under the menu bar, on the list text's x: the headline (bold, UI_TEXT_HEADLINE, white), then the
// lines (UI_TEXT_SECONDARY) 2 dp apart. Returns the y (screen px) under it: a ListView's list_y_override.
int UI_renderStatusHeader(SDL_Surface* screen, const char* headline, const UIHeaderLine* lines, int count);

// ---- Detail page ----

#define UI_DETAIL_INFO_MAX 6
#define UI_DETAIL_BODY_LINES 8

// One thing's page, a centred column: a picture, the heading (bold, up to 2 lines), the body (white, wrapped to at most
// UI_DETAIL_BODY_LINES lines, the last one ellipsized) and the info lines (gray, one line each).
typedef struct {
	// The picture at size x size px, owned by the callee (keep it between calls: it is asked for on every draw); NULL
	// leaves its place empty. No callback: no picture and no place for it.
	SDL_Surface* (*picture)(void* ctx, int size);
	void* ctx; // picture's
	const char* heading;
	const char* body; // optional
	const char* info[UI_DETAIL_INFO_MAX];
	int info_count;
} UIDetailCard;

// Draw the card between the page title and the hint icons: centred when it fits, scrolled by *offset px with scroll
// fades when it doesn't. The picture takes the height the text leaves, 40 to 96 dp. Clamps *offset. No menu bar, no
// hints; the caller clears the screen.
void UI_renderDetailCard(SDL_Surface* screen, const UIDetailCard* card, int* offset);

typedef struct {
	const char* title;	// the page title, and its never truncated suffix (NULL: none)
	const char* suffix; //   (UI_renderMenuBarAt)
	int count;			// pages (>= 1); LEFT/RIGHT flips between them, wrapping
	int start;
	// Fill page i's card (zeroed before the call); its strings must stay valid until the next call.
	void (*fill)(void* ctx, int i, UIDetailCard* out);
	void* ctx;
	const volatile bool* quit_flag; // optional external abort
} UITextDetailOpts;

// The blocking page: UP/DOWN scroll, LEFT/RIGHT flip, B goes back. Keeps power, sleep, the status bar and the volume and
// brightness indicators alive. Returns the page shown last; the closing press does not reach the caller.
int UI_runTextDetailModal(SDL_Surface* screen, const UITextDetailOpts* o);

#endif // UI_DETAILCARD_H
