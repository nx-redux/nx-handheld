#ifndef GRIDVIEW_H
#define GRIDVIEW_H

#include "sdl.h"
#include <stdbool.h>

// The Grid style over the current Directory `top`: the Consoles and Collections tabs' Grid drawn here, and a game list
// whose Layouts row is Grid (the Games tab's too) and the Tools tab's Grid handed to Home's Grid code (home.h
// Home_listGrid*). GameList_render/GameList_handleInput delegate here; the tab row, the title, the top band and the
// hint bar stay theirs.

bool GridView_active(void);	  // GameList_currentStyle() == MENU_STYLE_GRID && !Home_active()
bool GridView_homeGrid(void); // a game list or the Tools tab on Grid: Home's Grid code draws it (software, over a
							  // clear screen, its own ground under the top row)
// The body (no hints): the Consoles or Collections tab's plain black, its visible tiles, the Consoles header and the
// edge fades; a game list's or the Tools tab's Home's Grid page.
void GridView_render(SDL_Surface* screen, int lastScreen);
// The D-pad only (moves, and at the root, the Games tab's included, a fresh press past an end switches tab). Returns
// true when it handled a D-pad press (sets *dirty, and *switched_tab when the tab changed); false for every other
// button.
bool GridView_handleInput(unsigned long now, bool* dirty, bool* switched_tab);
// The slide tween or the lit crossfade is running (one settled frame after each); Home's Grid code's: its page's motion.
bool GridView_animating(void);
// Compose ahead (between frames: no redraw) the tiles the last frame's grid needs next, until `deadline` (SDL
// ticks): the rows just off the body at the scroll's target and the selection's neighbours' lit looks. True while
// more remains; false once done, or when the grid it was for is gone (the next render starts it again), and always on
// Home's Grid code's.
bool GridView_prefetchStep(Uint32 deadline);
// Free the cached tile looks (the tile kinds are rowview.c's: RowView_quit frees them).
void GridView_quit(void);

#endif // GRIDVIEW_H
