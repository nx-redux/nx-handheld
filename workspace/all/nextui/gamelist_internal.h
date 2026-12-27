#ifndef GAMELIST_INTERNAL_H
#define GAMELIST_INTERNAL_H

// What the game list screen's files share (gamelist.c and gamelist_*.c). Not for any other module.

#include <stdbool.h>
#include <stddef.h>

#include "infoband_layout.h"
#include "list_body.h"
#include "menutabs_model.h"
#include "sdl.h"
#include "types.h"
#include "ui_list.h"

// The Game Switcher's List keeps its own rows' fade (scroll_fade.h): the rows fade out over half a row (a row's
// LIST_FADE_DIV-th) at an edge with more rows past it, eased in (strong). The selection stays LIST_FADE_MARGIN rows
// clear of such an edge (ListWindow_keepMargin), so it never fades, nor its marquee.
#define LIST_FADE_DIV 2
#define LIST_FADE_MARGIN 1

// gamelist.c
extern bool gl_simple_mode;
extern ScrollTextState list_scroll;
extern int list_scroll_font_px;
extern bool list_scroll_font_bold;
extern SDL_Texture* list_hold_tex;
bool bottomRowShown(void);
bool atRoot(void);
InfoBandLayout switcherLayout(void);
ListBody shownBody(void);
Directory* shownList(void);
bool listInfoShown(void);
bool searchShown(void);
int lookCategory(void);

// gamelist_bg.c
extern bool list_art_cleared;
void resolveAndLoadBackground(Entry* entry, const char* tab_bg);
const char* tabBackground(MenuTabId tab, const Entry* entry);
void clearBackground(void);
void clearArtForGrid(SDL_Surface* screen, int lastScreen);
bool listArtBoxed(int art);
bool listHoldsGames(const Directory* list);
bool listArtFor(Directory* list, Entry* entry, char* out, size_t size);

#endif
