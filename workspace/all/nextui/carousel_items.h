#ifndef CAROUSEL_ITEMS_H
#define CAROUSEL_ITEMS_H

// A Carousel's cut-out items as every Carousel draws them (a game list's row and stack, Home's row and stack): a game's
// picture fitted whole by the Art type (HomeArt_boxart), else the placeholder case. Each caller keeps its pictures'
// shapes where it keeps shapes, sizes its items by them, and asks for a picture before or after sizing as its own
// layout needs; the rounding and blitting of what it draws stay its own.

#include "sdl.h"
#include <stdbool.h>

// A cut-out picture's state: its generation, where the picture's own top-left sits in its surface (px, the shadow's
// padding each side), the kind of picture drawn (CAROUSEL_ART_*), whether it is still loading (nothing drawn yet), and
// its shape, width over height (0: not known yet).
typedef struct {
	unsigned gen;
	int ox, oy, drawn;
	bool loading;
	float aspect;
} CutPic;

// path's cut-out picture for Art type art at full_w x full_h px (HomeArt_boxart), READY, else NULL (path NULL: none
// looked up). Its shape in out: the picture's, CUT_PLACEHOLDER_ASPECT when it has none, 0 while it loads.
SDL_Surface* CarItems_cutPicture(const char* path, int art, int full_w, int full_h, CutPic* out);

// What a cut-out draws: its picture or the placeholder case, gen the surface's (for its grey copy), k its scale from
// the surface's px to the drawn size, floor_dy its drop to the slot's floor (dp at full size).
typedef struct {
	SDL_Surface* s;
	unsigned gen;
	float k;
	float floor_dy;
} CutLook;

// A cut-out's look at scale from its picture s as asked for (pic its state), in its place w_dp x h_dp at full size:
// the picture drawn at its place's width, a wheel on the floor of a slot floor_h_dp tall (0: centred); without one,
// path's placeholder case in a room room_w_px wide (CarItems_cutCase). False while there is nothing to draw (loading,
// the case's plate being made, or no game: path NULL and no picture).
bool CarItems_cutLook(SDL_Surface* s, const CutPic* pic, const char* path, float w_dp, float h_dp, int room_w_px,
					  float floor_h_dp, float scale, CutLook* out);

// path's placeholder case, the place's h_dp tall, fitted in a room room_w_px wide, gen its own (RowView_placeholderCase);
// NULL while it's made or without a game (path NULL).
SDL_Surface* CarItems_cutCase(const char* path, int room_w_px, float h_dp, unsigned* gen);

#endif
