#ifndef UI_ICONS_H
#define UI_ICONS_H

#include <stdbool.h>
#include "sdl.h"

// Empty icon (shared between apps)
void UI_initEmptyIcon(void);
void UI_quitEmptyIcon(void);
SDL_Surface* Icons_getEmpty(bool selected);

// Load an icon from path (converted to RGBA32) and create its inverted version.
// On failure both pointers are set to NULL.
void UI_loadIconPair(const char* path, SDL_Surface** original, SDL_Surface** inverted);

// Free an original/inverted icon pair and NULL the pointers
void UI_freeIconPair(SDL_Surface** original, SDL_Surface** inverted);

// An icon with its inverted twin, for an app's icon table (folder, file formats, badges). The original is the dark
// art, drawn on the light selection pill; the inverted one is drawn on the dark page.
typedef struct {
	SDL_Surface* icon;
	SDL_Surface* inv;
} UIIconPair;

void UI_iconPairLoad(UIIconPair* pair, const char* path);
void UI_iconPairFree(UIIconPair* pair);
// The pair's icon for a row: the original when selected, the inverted one otherwise. A pair that did not load gives
// fallback's (NULL: none).
SDL_Surface* UI_iconPairGet(const UIIconPair* pair, const UIIconPair* fallback, bool selected);

#endif // UI_ICONS_H
