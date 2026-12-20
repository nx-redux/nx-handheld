#include "autoart_model.h"
#include "carousel_place.h" // CAROUSEL_ART_*
#include "config.h"			// GAME_LIST_ART_*, HOME_GRID_ART_*

#include <stdio.h>
#include <string.h>

unsigned int AutoArt_maskForLayout(AutoArtViewKind view, int list_art, int grid_art, int car_art, bool car_backdrop,
								   bool show_details) {
	unsigned int mask = 0;

	switch (view) {
	case AUTOART_VIEW_MINIMAL:
		return 0;

	case AUTOART_VIEW_LIST:
		switch (list_art) {
		case GAME_LIST_ART_SCREENSHOT:
			mask = ARTMASK_BACKGROUND;
			break;
		case GAME_LIST_ART_MIX:
			mask = ARTMASK_MIX;
			break;
		case GAME_LIST_ART_BOXART2D:
			mask = ARTMASK_BOX2D;
			break;
		case GAME_LIST_ART_WHEEL:
			mask = ARTMASK_WHEEL;
			break;
		case GAME_LIST_ART_BOXART3D:
			mask = ARTMASK_BOX3D;
			break;
		case GAME_LIST_ART_NONE:
		default:
			mask = 0;
			break;
		}
		if (show_details)
			mask |= ARTMASK_INFO;
		return mask;

	case AUTOART_VIEW_GRID:
		mask = (grid_art == HOME_GRID_ART_LANDSCAPE) ? ARTMASK_LANDSCAPE : ARTMASK_SQUARE;
		if (show_details)
			mask |= ARTMASK_INFO;
		return mask;

	case AUTOART_VIEW_CAROUSEL:
		switch (car_art) {
		case CAROUSEL_ART_SQUARE:
			mask = ARTMASK_SQUARE;
			break;
		case CAROUSEL_ART_LANDSCAPE:
			mask = ARTMASK_LANDSCAPE;
			break;
		case CAROUSEL_ART_PORTRAIT:
			mask = ARTMASK_PORTRAIT;
			break;
		case CAROUSEL_ART_BOX2D:
			mask = ARTMASK_BOX2D;
			break;
		case CAROUSEL_ART_WHEEL:
			mask = ARTMASK_WHEEL;
			break;
		case CAROUSEL_ART_MIX:
			mask = ARTMASK_MIX;
			break;
		case CAROUSEL_ART_BOX3D:
		default:
			mask = ARTMASK_BOX3D;
			break;
		}
		if (car_backdrop)
			mask |= ARTMASK_BACKGROUND;
		if (show_details)
			mask |= ARTMASK_INFO;
		return mask;
	}
	return 0;
}

int AutoArt_neighborOrder(int selected, int count, int radius, int* out, int max_out) {
	if (!out || max_out <= 0 || count <= 0 || selected < 0 || selected >= count)
		return 0;
	int n = 0;
	out[n++] = selected;
	for (int d = 1; d <= radius && n < max_out; d++) {
		if (selected + d < count && n < max_out)
			out[n++] = selected + d;
		if (selected - d >= 0 && n < max_out)
			out[n++] = selected - d;
	}
	return n;
}

void AutoArtTried_clear(AutoArtTried* t) {
	if (!t)
		return;
	memset(t, 0, sizeof(*t));
}

unsigned int AutoArtTried_get(const AutoArtTried* t, const char* path) {
	if (!t || !path || !path[0])
		return 0;
	for (int i = 0; i < AUTOART_TRIED_MAX; i++) {
		if (t->entries[i].stamp && strcmp(t->entries[i].path, path) == 0)
			return t->entries[i].mask;
	}
	return 0;
}

void AutoArtTried_mark(AutoArtTried* t, const char* path, unsigned int mask) {
	if (!t || !path || !path[0] || mask == 0)
		return;
	AutoArtTriedEntry* victim = &t->entries[0];
	for (int i = 0; i < AUTOART_TRIED_MAX; i++) {
		if (t->entries[i].stamp && strcmp(t->entries[i].path, path) == 0) {
			t->entries[i].mask |= mask;
			t->entries[i].stamp = ++t->clock;
			return;
		}
		if (t->entries[i].stamp < victim->stamp)
			victim = &t->entries[i];
	}
	snprintf(victim->path, sizeof(victim->path), "%s", path);
	victim->mask = mask;
	victim->stamp = ++t->clock;
}
