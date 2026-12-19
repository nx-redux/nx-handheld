#ifndef UI_BUTTONHINTBAR_H
#define UI_BUTTONHINTBAR_H

#include "sdl.h"

// Render the bottom button hint bar: full-width semi-transparent background,
// hardware hints first (priority), then the caller's NULL-terminated
// {button, hint} pairs, up to 4 hints total; over that, or wider than the
// screen, the least needed are dropped (UI_hintDropRank: B, A, MENU, Y, X,
// START, SELECT, the rest; never a hardware hint). Returns the total hint width.
// The scrim is black at 80% (alpha 204): the other apps'.
int UI_renderButtonHintBar(SDL_Surface* dst, char** pairs);
// The main menu's pages (the tab roots, the game lists, Home, the Game Switcher): the bottom row's ground black at 90%,
// as their top row's.
#define UI_MENU_BAR_ALPHA 230
// The same with a chosen scrim alpha (UI_MENU_BAR_ALPHA on the main menu's pages).
int UI_renderButtonHintBarEx(SDL_Surface* dst, char** pairs, Uint8 scrim_alpha);
// The same with the first glyph's circle at x = left; left < 0 (every other call): in line with the list rows' text
// (UI_listTextX).
int UI_renderButtonHintBarAt(SDL_Surface* dst, char** pairs, Uint8 scrim_alpha, int left);
// The hints alone (no scrim), the last one ending at `right`: at most max_hints of the caller's pairs and no wider
// than room, dropped in UI_hintDropRank order, hardware hints first and never dropped; drawn in pad order on the
// bar's line (as UI_renderButtonHintBarAt's). Returns the drawn width.
int UI_renderButtonHintsEnd(SDL_Surface* dst, char** pairs, int right, int room, int max_hints);

// y of the hint icons' top in a screen of screen_h rows (the bar is SCALE1(BUTTON_SIZE + 2 x BUTTON_MARGIN)
// tall at the bottom, its icons centred in it): where a list's band ends (LIST-LAYOUT §10.2).
int UI_buttonHintIconTop(int screen_h);
// y of the hint bar's top (its scrim) in a screen of screen_h rows.
int UI_buttonHintBarTop(int screen_h);

#endif // UI_BUTTONHINTBAR_H
