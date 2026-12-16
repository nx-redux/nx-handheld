#ifndef HOME_H
#define HOME_H

#include "sdl.h"
#include "types.h"
#include <stdbool.h>

// The Home tab's dashboard: Continue, the stats card and the pin tiles (landscape split, §9 of the layout
// reference). It owns the screen whenever the root is on Home; stack[0] stays the pins Directory. With Layouts > Home
// layout on Carousel: one row (Continue, then the pinned games) instead (home_carousel_layout.h). Every layout has the
// pinned tools on the bottom row, left of the hints (home_bar.h).

bool Home_active(void); // stack->count == 1 && MenuTabs_current() == MENU_TAB_HOME
// Body + hints. The tab row and the top band are drawn by nextui.c (the band only while Home_scrolled()).
void Home_render(SDL_Surface* screen, int lastScreen);
// Returns true when it handled input (the D-pad, A, MENU); sets *dirty. Edge moves switch tab through
// GameList_switchTab. SELECT, START, L1/R1 and the rest return false for the root's own handlers.
bool Home_handleInput(unsigned long now, bool* dirty);
bool Home_animating(void); // scroll tween, selection crossfade, card flip (one settled frame after each)
bool Home_scrolled(void);  // offset > 0: nextui.c draws the top band fade (never on the Carousel, which doesn't scroll)
// The top bar row is kept for the page (Layouts > Top row > Page title or Home > INFO Stats shown): content stays
// under it.
bool Home_topRowKept(void);
// Data changed (pins, rescan, menu show): rebuild the layout on the next use, clamp the focus, request stats.
void Home_reset(void);
// Continue's or the focused pin's entry (borrowed), NULL for the stats card and the Pick-a-game card.
Entry* Home_focusedEntry(void);
// Before Home's layout changes (the Layout panel): the new layout lands on the item focused now.
void Home_holdFocus(void);
// Layouts > Home layout: List (home_list_layout.h). With a Continue, Home is one pill list that gamelist.c draws as its
// main-menu List over Home_listDir (Continue and the pinned games; Home owns the input); without one (a fresh install)
// Home draws the Carousel's Pick a game itself and Home_isList is false.
bool Home_isList(void);
Directory* Home_listDir(void); // NULL unless Home_isList(); entries borrowed, valid until the next rebuild
int Home_listTop(void);		   // the first row's top (px): under the strip
// The selected game's picture for the List's background (imgloader.c startLoadThumb; homeart.h HomeArt_listPath), ""
// for a plain folder and while the bottom row's tools hold the focus (the List shows no selection then).
void Home_listArtPath(char* out, size_t size);
void Home_renderListStrip(SDL_Surface* dst); // the stats strip, left-aligned over the rows
bool Home_listHasStrip(void);
void Home_renderListHints(SDL_Surface* dst); // Home's hint bar (as Grid's and the Carousel's)
// The "Continue" tag after Continue's name: its width with the gap before it, and the tag drawn that gap after x (the
// name's end), centred on the text line (text_y, text_h); lit under the selection pill; a sprite over the screen when
// sprite (else into dst).
int Home_listTagWidth(void);
void Home_listDrawTag(SDL_Surface* dst, int x, int text_y, int text_h, bool lit, bool sprite);
void Home_quit(void); // free the drawing surfaces and Continue's entry

// Home's bottom row shows: the button hints (Layouts > Button hints) or, with them hidden, the pinned tools that live on
// it (the last build's). False while Home is not shown.
bool Home_bottomRow(void);
// The bottom row's tools hold Home's focus: the layout shows no selection meanwhile (the List draws no pill).
bool Home_barFocused(void);

// The shared side margin (nx_edge.h NX_EDGE_DP, Home's HOME_EDGE) in px as Home rounds it: the Continue card's left
// edge, the bottom row's first tool, the tab row's first label.
int Home_edgePx(void);

#endif // HOME_H
