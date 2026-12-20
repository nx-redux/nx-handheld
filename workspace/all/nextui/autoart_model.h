#ifndef AUTOART_MODEL_H
#define AUTOART_MODEL_H

#include <stdbool.h>
#include <stddef.h>

#include "art_fetch_mask.h"

// Pure layout-to-slot-mask mapping, neighbor ordering, and per-session tried-mask
// cache for nextui's background "Fetch while browsing" controller. Host-tested.

typedef enum {
	AUTOART_VIEW_MINIMAL = 0,
	AUTOART_VIEW_LIST,
	AUTOART_VIEW_GRID,
	AUTOART_VIEW_CAROUSEL,
} AutoArtViewKind;

// Compute the ARTMASK_* bitmask needed for the active view & settings:
// - Minimal: 0 (no art or details fetched)
// - List: only what list_art needs (GAME_LIST_ART_NONE -> 0) (+ INFO when show_details)
// - Grid: SQUARE or LANDSCAPE (+ INFO when show_details)
// - Carousel: card/cut-out slot (+ BACKGROUND when car_backdrop) (+ INFO when show_details)
unsigned int AutoArt_maskForLayout(AutoArtViewKind view, int list_art, int grid_art, int car_art, bool car_backdrop,
								   bool show_details);

// Fill `out` with up to `max_out` indices in priority order around `selected` within [0, count):
// selected, selected+1, selected-1, selected+2, selected-2, ... up to `radius`. Returns count written.
int AutoArt_neighborOrder(int selected, int count, int radius, int* out, int max_out);

#define AUTOART_TRIED_MAX 256

typedef struct {
	char path[512];
	unsigned int mask;
	unsigned int stamp;
} AutoArtTriedEntry;

typedef struct {
	AutoArtTriedEntry entries[AUTOART_TRIED_MAX];
	unsigned int clock;
} AutoArtTried;

void AutoArtTried_clear(AutoArtTried* t);
unsigned int AutoArtTried_get(const AutoArtTried* t, const char* path);
void AutoArtTried_mark(AutoArtTried* t, const char* path, unsigned int mask);

#endif // AUTOART_MODEL_H
