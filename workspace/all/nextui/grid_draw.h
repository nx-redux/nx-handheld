#ifndef GRID_DRAW_H
#define GRID_DRAW_H

// The Grid's card look, selection ring and grounds: Home's Grid draws with them (home_cards.c, home_gridview.c), and
// the game lists' Grid is drawn by Home's Grid code, so both share one look. Software on ARGB8888 surfaces: a card is
// composed once into a surface of its own and cached (drawn again only when what it shows changes), so its picture,
// title, hairline and corners cost nothing per frame; the blits lay a cached card or a premultiplied layer over a
// software screen. Nothing here reads Home's state.

#include "sdl.h"
#include <stdbool.h>

#define GRIDDRAW_RADIUS_DP 8.0f		  // a card's corners
#define GRIDDRAW_WIDE_RADIUS_DP 12.0f // Continue's (or Pick a game's in its place): rounder than the tiles beside it
#define GRIDDRAW_EDGE_DP 1.0f
#define GRIDDRAW_EDGE_ALPHA 36	  // the hairline: white at 14 %
#define GRIDDRAW_GROUND_ALPHA 230 // black under the top row while scrolled, and under a dropped bottom row
#define GRIDDRAW_FADE_EDGE 0.9f	  // the smoothstep fades' dark end

// A card's corner radius, px (wide: Continue's).
int GridDraw_radius(bool wide);
// The card's ground: pic (NULL: none) at 0,0 on black, greyed to level (HOMEGRID_ART_COLOUR leaves it as it is).
void GridDraw_picture(SDL_Surface* s, int w, int h, SDL_Surface* pic, int level);
// A picture already on s at (x, y, w, h) greyed to level (HomeArt_drain); HOMEGRID_ART_COLOUR leaves it as it is.
void GridDraw_grey(SDL_Surface* s, int x, int y, int w, int h, int level);
// A game with no picture at all: its name centred, sp_max down to sp_min until its longest word fits between side px
// insets, up to 3 lines.
typedef struct {
	float sp_max, sp_min;
	int side;
} GridDrawTitle;
void GridDraw_title(SDL_Surface* s, int w, int h, const char* name, const GridDrawTitle* t);
// A composed card's frame: the hairline just inside its edge, then its corners masked to radius (a card's only alpha).
void GridDraw_finish(SDL_Surface* s, int w, int h, int radius);
// The selection ring outside r, as the bottom row's: black next to the card, then the accent (HOMEGRID_RING_OUT_DP in
// all), at alpha; radius is the card's.
void GridDraw_ring(SDL_Surface* dst, SDL_Rect r, int alpha, int radius);
// Premultiplied src over dst at (dx, dy): words drawn on clear and laid back over the tiles keep their edges. dst's
// clip rect is ignored; src's rows outside dst and its columns past dst's right edge are skipped, but dx must be >= 0.
void GridDraw_overPremul(SDL_Surface* src, SDL_Surface* dst, int dx, int dy);
// A cached card at (r.x, r.y), only its four corners blended. under (optional): the card's other look, drawn in the same
// pass with surf at alpha over it (a look crossfade); radius: the corners it was composed with.
void GridDraw_blitOver(SDL_Surface* dst, SDL_Surface* surf, SDL_Surface* under, SDL_Rect r, int alpha, int radius);
void GridDraw_blit(SDL_Surface* dst, SDL_Surface* surf, SDL_Rect r, int alpha, int radius);

#endif // GRID_DRAW_H
