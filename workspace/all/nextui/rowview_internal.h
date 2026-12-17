#ifndef ROWVIEW_INTERNAL_H
#define ROWVIEW_INTERNAL_H

// The row's state the rowview_*.c files share: this frame's sprite flags, the blit and sprite primitives
// (rowview_draw.c), the item cache and the placeholder case (rowview_items.c), the main-menu rows (rowview_menu.c) and
// the view's units and kinds (rowview.c). Not for any other module (stackview.c uses rowview_shared.h).

#include "rowview_shared.h"

#define ITEM_SLOTS 32				 // a neighbour is its selected-size surface plus the scaled copy (sideCopy)
#define ITEM_KEY (2 * MAX_PATH + 96) // the path and the drawn name both fit

// rowview_draw.c
extern bool sprite_mode;
extern bool sprites_used;
extern bool draw_selected;
extern SDL_Color mark_tint;
extern bool art_waiting;
extern SDL_Surface* stretch_scratch;
extern SDL_Surface* black_px;
SDL_Surface* newSurface(int w, int h, bool white_ground);
void overRect(SDL_Surface* s, int x, int y, int w, int h, Uint8 grey, Uint8 alpha);
bool uploadAllowed(SDL_Surface* s, bool selected);
void prefetchTexture(SDL_Surface* s, bool sprites);
SDL_Texture* blackTexture(void);
Uint8 spriteAlpha(int a);
void surfaceSprite(SDL_Surface* screen, SDL_Surface* s, const SDL_Rect* src, SDL_Rect r, int a);
void blitCentred(SDL_Surface* dst, SDL_Surface* s, int cx, int cy, float factor, Uint8 a, Uint8 c);
void drawRested(SDL_Surface* screen, SDL_Surface* (*get)(const RowGeo*, Entry*, TileKind, bool), const RowGeo* g,
				Entry* e, TileKind kind, float s, int cx, int cy, Uint8 a);
void drawTileSurface(SDL_Surface* dst, SDL_Surface* s, SDL_Rect r, int a);

// rowview_items.c
extern SDL_Surface* ph_shadow;
bool itemFind(const char* key, SDL_Surface** out);
SDL_Surface* itemStore(const char* key, SDL_Surface* s);
void itemsClear(void);
SDL_Surface* sideCopy(const char* full_key, SDL_Surface* full, float scale);
SDL_Surface* placeholderCase(Entry* e, int w, int h, unsigned* gen);

// rowview_menu.c
void rowPadBox(const RowGeo* g, int* w, int* h);
const char* toolIconFile(Entry* e, const char* name);
void slotNamesClear(void);
void slotDpFree(void);
void mipsClear(void);
void itemCountsClear(void);
void drawRow(SDL_Surface* screen, const RowGeo* gp, int n, int sel, float pos, int pad_w, int pad_h);
bool prefetchItems(const RowGeo* g, int n, int sel, Uint32 deadline);

// rowview.c
int dpToPx(float dp);
int textW(TTF_Font* f, const char* t);
CutMenuSlot menuSlot(RowKind kind);
TileKind kindFor(int index, Entry* e);

#endif
