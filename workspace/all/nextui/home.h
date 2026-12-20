#ifndef HOME_H
#define HOME_H

#include "game_grid.h"
#include "grid_draw.h"
#include "sdl.h"
#include "types.h"
#include <stdbool.h>

// The Home tab. Grid: one scrolling grid of Continue (or Pick a game), the This month and Most played cards, the pinned
// games and the shelves' games (home_grid.h), named by the name line under the top row. Carousel: one row as a game
// list's Carousel (home_carousel_layout.h: All games, the Most played and This month cards, Continue or Pick a game,
// the pinned games, the shown shelves' games) by Home's Art type, its caption under it and, with Backdrop on, the
// selected game's picture behind it; List: Continue, the pinned games and the shown shelves' games as rows, Continue
// and each shelf game tagged with why it is there; Minimal: List's rows (Continue, the pinned games, the shown shelves'
// games) as big names with their tags (minimal_body.h). Home owns the screen whenever the root is on Home; stack[0]
// stays the pins Directory. Every layout has the pinned tools on the bottom row, left of the hints (home_bar.h).

bool Home_active(void); // stack->count == 1 && MenuTabs_current() == MENU_TAB_HOME
// Body + hints. The tab row is drawn by nextui.c first; the Grid draws its own grounds and fades over and under it.
void Home_render(SDL_Surface* screen, int lastScreen);
// Returns true when it handled input (the D-pad, A, MENU); sets *dirty. Edge moves switch tab through
// GameList_switchTab. SELECT, START, L1/R1 and the rest return false for the root's own handlers.
bool Home_handleInput(unsigned long now, bool* dirty);
bool Home_animating(void); // the Grid's scroll and crossfade, the Carousel's slide (one settled frame after each)
// Between frames (GameList_prefetchIdle): the Carousel's next step either way made ahead until `deadline` (SDL ticks):
// the selection's caption when an older one stood in, the neighbours' captions, the items' looks and their textures,
// nearest first. True while more remains; false once done, or off the Carousel (the next render starts it again).
bool Home_prefetchStep(Uint32 deadline);
// Data changed (pins, rescan, menu show): rebuild the layout on the next use, the focus back on the first item.
void Home_reset(void);
// The focused game's or tool's entry (borrowed): Continue, a pin, a shelf game, the Most played card's game, a bar
// tool; NULL for Pick a game, This month, the Most played card while the stats are pending and a shelf or Most played
// game whose file went.
Entry* Home_focusedEntry(void);
// Fill `out` with up to `max_out` borrowed game entries in priority order around Home's current focus
// (focused, +1, -1, +2, -2 up to `radius`) across List, Carousel, and Grid. Returns 0 on Minimal or bar focus.
int Home_focusWindow(Entry** out, int max_out, int radius);
// Before Home's layout changes (the Layout panel): the new layout lands on the item focused now.
void Home_holdFocus(void);
// Layouts > Home layout: List (home_list_layout.h). With a Continue, Home is one pill list that gamelist.c draws as the
// frame's List over Home_listDir (Continue, the pinned games, the shown shelves' games; Home owns the input), its rows
// under the top row; without one (a fresh install) Home draws the Carousel itself and Home_isList is false.
bool Home_isList(void);
// Home is on screen as the Carousel (Layouts > Home layout: Carousel, or a List with no Continue).
bool Home_isCarousel(void);
// The Carousel's Backdrop picture (Layouts > Home > Backdrop) as the screen's bottom-most layer (carousel_picture.h),
// before the top row is drawn: the selected game's, none for Home's own cards. True while a picture shows (the top
// row's text then takes its shadows). Off the Carousel it lets the picture go.
bool Home_renderPicture(SDL_Surface* screen);
// GameList_render's frame: Home brought up to date once at its start (hold true: new shelves from the worker, a
// rebuild), then left as built until hold false, so the List the frame read (its rows, their entries) can't change
// under its row loop. The shelves arrive on a worker thread at any moment.
void Home_frameHold(bool hold);
Directory* Home_listDir(void); // NULL unless Home_isList(); entries borrowed, valid until the next rebuild
// The focused row's picture for the List (imgloader.c startLoadThumb) by Layouts > Home > List art, "" for none (the
// bottom row's tools focused, a plain folder, None). True: a fitted box (THUMB_COMPOSE_FIT), as a game list's Mix / box
// art / Wheel; false: behind the rows (Continue's resume frame, the screenshot, else the abstract picture: homeart.h
// HomeArt_listPath), also a box art setting's fallback when the card has none for the game.
bool Home_listArtPath(char* out, size_t size);
void Home_renderListHints(SDL_Surface* dst); // Home's hint bar (as Grid's and the Carousel's)
// Row `row`'s reason tag (Continue's, a shelf game's why; a pin has none): its gap and width (0: none), and the tag
// drawn its gap after x (the name's visible end), centred on the name's line (text_y, text_h); lit under the selection
// pill; a sprite over the screen when sprite, clipped to clip (the List's body: a row partly scrolled off; NULL: none),
// else into dst inside its clip rect.
int Home_listTagWidth(int row);
void Home_listDrawTag(SDL_Surface* dst, int row, int x, int text_y, int text_h, bool lit, bool sprite,
					  const SDL_Rect* clip);
void Home_quit(void); // free the drawing surfaces and Continue's entry

// A game list or the Tools tab on Grid (gridview.c hands their Grid here): Home's Grid page over the current Directory's
// entries, with its own focus and motion. A game list's tiles are Home's game cards at Layouts > Games > Art type; the
// Tools tab's the tools' icons alone, square, of one size on every screen and centred (GameGrid_computeTools). What
// differs from Home's page: no pinned tools (no bar to move to, the bottom row is the list's hints) and the name line's
// text (the Tools tab's one row: the tool's name and its place).
void Home_listGrid(const SDL_Surface* dst, int n, GameGrid* out); // dst's grid for n entries (the D-pad steps on it)
// The focus is View_selectedIndex(n); snap: a new list, tab, size or scale
void Home_listGridRender(SDL_Surface* dst, bool snap);
// Its motion's tick while drawn; not drawn: false (settled), and its cards freed once their pages leave Grid
bool Home_listGridAnimating(bool drawn);

// Home's bottom row shows: the button hints (Layouts > Button hints) or, with them hidden, the pinned tools that live on
// it (the last build's). False while Home is not shown.
bool Home_bottomRow(void);
// The bottom row's tools hold Home's focus: the layout shows no selection meanwhile (the List draws no pill).
bool Home_barFocused(void);

// The shared side margin (nx_edge.h NX_EDGE_DP, Home's HOME_EDGE) in px as Home rounds it: the Continue card's left
// edge, the bottom row's first tool, the tab row's first label.
int Home_edgePx(void);
// A pictureless game's title card at Home's scale (15 sp down to 11, Home's side inset): both Grids show it alike.
GridDrawTitle Home_gridTitleText(void);

#endif // HOME_H
