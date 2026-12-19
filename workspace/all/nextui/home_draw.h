#ifndef HOME_DRAW_H
#define HOME_DRAW_H

// Pixel and text helpers for ARGB8888 surfaces composed in software (home_draw.c): Home's parts and the Grid's drawing
// (grid_draw.h) share them. Alpha fills, anti-aliased rounded fills and outlines, the corner mask, and text drawn, cut
// with "..." and word-wrapped into MIN_LINE_MAX buffers.

#include "minimal_draw.h" // MinDraw_textW, MIN_LINE_MAX
#include "sdl.h"

float clamp01(float v);
int clampRadius(int r, int w, int h);
void fillRounded(SDL_Surface* s, int x, int y, int w, int h, int r, SDL_Color c, int alpha);
void strokeRounded(SDL_Surface* s, int x, int y, int w, int h, int r, int t, SDL_Color c, int alpha);
void maskCorners(SDL_Surface* s, int w, int h, int r);
static inline int textW(TTF_Font* f, const char* text) {
	return MinDraw_textW(f, text);
}
void drawText(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int alpha);
// Text in a line box of lh px whose top is y, centred in it.
void drawInLine(SDL_Surface* s, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int lh);
void ellipsize(TTF_Font* f, const char* in, char* out, int max_w);
int wrapLines(TTF_Font* f, const char* text, int max_w, int max_lines, char lines[][MIN_LINE_MAX]);
void drawCentredLines(SDL_Surface* s, TTF_Font* f, char lines[][MIN_LINE_MAX], int n, int lh, SDL_Color c, int a, int w,
					  int top, int h);

#endif // HOME_DRAW_H
