#ifndef UI_NOWPLAYING_H
#define UI_NOWPLAYING_H

#include "sdl.h"

// Drawing shared by the Now Playing pages (music, radio, podcast). Plain render helpers: the page passes in
// strings, sizes and surfaces, and owns the layout.

// A bordered badge ("FLAC", "RADIO", "1.5x") with its top left corner at x, y: gray text on black in font.tiny.
// box_h is its height, the text centred in it; 0 for as tall as its own text needs. Returns its width, 0 when
// there is no text to draw. out_h (NULL to ignore) gets its height, a one-line default when nothing was drawn.
int UI_renderMediaBadge(SDL_Surface* dst, const char* text, int x, int y, int box_h, int* out_h);

// The position counter after the badges ("01 - 12"): gray, at x, centred in the badges' height box_h.
void UI_renderMediaCounter(SDL_Surface* dst, const char* text, int x, int y, int box_h);

// The cover art behind the page: a square as tall as the screen at its right side, faded out along a diagonal.
// The faded picture is cached, keyed by the artwork's pointer and size, so call UI_clearArtworkBackdrop before an
// artwork surface is freed or replaced: a new one can land on the old one's address.
void UI_renderArtworkBackdrop(SDL_Surface* screen, SDL_Surface* artwork);
void UI_clearArtworkBackdrop(void);

// A progress or buffer bar on an ARGB8888 layer surface: a dark track with its first fill_w pixels white.
void UI_drawMediaBar(SDL_Surface* dst, int x, int y, int w, int h, int fill_w);

// Replace what a GPU layer shows with the surface, at its own size, and put it on screen. Frees the surface.
void UI_presentMediaLayer(SDL_Surface* surface, int x, int y, int layer);

#endif // UI_NOWPLAYING_H
