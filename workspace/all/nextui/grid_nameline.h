#ifndef GRID_NAMELINE_H
#define GRID_NAMELINE_H

// The Grid's name line under the top row, drawn by Home's Grid code (home_gridview.c) for Home's page and a game
// list's: its parts shaped for both (a place after the name, a console and a glyph before the facts). One surface
// (w x h, clear ground) made again only when its key (every field, the accent) changes, so a frame only blits it.
// Nothing here reads Home's state.

#include "sdl.h"
#include <stdbool.h>

// Text fields: NULL or "" for none.
typedef struct {
	// Two rows: head (accent, cut first) + tail (grey, whole) over lead (grey) + glyph + body (grey, cut). One row
	// (Home's wide screens): head, then " · " and facts or facts_short (facts when NULL) by HomeName_fit.
	bool two_rows;
	const char *head, *tail, *lead, *glyph, *body, *facts, *facts_short;
	int head_px, body_px; // regular faces (TEXT_HOME_NAME / TEXT_HOME_REASON)
	int row1_h, row2_h;	  // px; text centred in each (drawInLine)
	int x, room, w, h;	  // text start, row 1's room, the surface's size
	int room2;			  // row 2's room when row 1 is shown (0: same as room); used when row 1 sits beside status icons
	SDL_Color accent;
} GridNameSpec;
typedef struct {
	SDL_Surface* s;
	Uint32 key;
} GridNameCache;
// The line for spec, kept in c (made again when the spec changes). NULL: no room or memory.
SDL_Surface* GridName_surface(GridNameCache* c, const GridNameSpec* spec);
void GridName_free(GridNameCache* c);

#endif // GRID_NAMELINE_H
