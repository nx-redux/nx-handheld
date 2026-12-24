#ifndef HOMEART_INTERNAL_H
#define HOMEART_INTERNAL_H

// What homeart.c (the cache and its worker) and homeart_build.c (the pictures' building) share. Not for any other module.

#include <stdbool.h>

#include "homeart_model.h"
#include "sdl.h"

enum { KIND_CONTINUE,
	   KIND_PIN_SQUARE,
	   KIND_PIN_LANDSCAPE,
	   KIND_BOXART,	   // a cut-out Carousel's items, one kind per Art type (each its own chain): 3D box art
	   KIND_BOXART_2D, // ... 2D box art
	   KIND_WHEEL,	   // ... the wheel
	   KIND_BACKDROP,
	   KIND_BOXPH,			// the placeholder case's abstract plate (box-art pool)
	   KIND_CARD_SQUARE,	// a Carousel card's picture: .media/square -> .media/boxart2d -> screenshot -> abstract
	   KIND_CARD_LANDSCAPE, // ... .media/landscape -> .media/hero -> screenshot -> abstract
	   KIND_CARD_PORTRAIT,	// ... .media/portrait -> .media/boxart2d -> screenshot -> abstract
	   KIND_MIX };			// a cut-out Carousel's Mix (box-art pool)

// The abstract placeholder pictures' size
#define PLACEHOLDER_W 640 // a tile's (landscape)
#define PLACEHOLDER_H 360

// homeart.c
// Whether the slot being built was evicted or forgotten meanwhile (worker thread)
bool cancelled(void);
// Frees s and returns true when the build was cancelled.
bool dropIfCancelled(SDL_Surface* s);

// homeart_build.c
extern int pendingPngCount; // worker thread only
bool writeOnePendingPng(void);
SDL_Surface* loadArgb(const char* path);
void placeholderSeed(const char* rom, bool box, char* seed /* MAX_PATH */, char* path /* MAX_PATH */);
bool boxartKind(int kind);
SDL_Surface* buildPicture(int kind, const char* rom, const char* preview, int w, int h, int radius, int* ox, int* oy,
						  int* drawn);

#endif
