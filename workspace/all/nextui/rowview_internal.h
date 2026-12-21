#ifndef ROWVIEW_INTERNAL_H
#define ROWVIEW_INTERNAL_H

// The row's state the rowview_*.c files share: this frame's sprite flags, the blit and sprite primitives
// (rowview_draw.c), the item cache and the placeholder case (rowview_items.c), the main-menu rows (rowview_menu.c), a
// game list's card row and caption (rowview_cards.c), its cut-out row (rowview_cuts.c) and the view's units, kinds and
// Backdrop picture (rowview.c). Not for any other module (stackview.c uses rowview_shared.h).

#include "rowview_shared.h"

#include "carousel_draw.h"
#include "carousel_place.h"

#define ITEM_SLOTS 32				 // a neighbour is its selected-size surface plus the scaled copy (sideCopy)
#define ITEM_KEY (2 * MAX_PATH + 96) // the path and the drawn name both fit

// rowview_draw.c
extern CarFrame rv_frame;
extern bool sprites_used;
extern SDL_Color mark_tint;
extern SDL_Surface* stretch_scratch;
SDL_Surface* newSurface(int w, int h, bool white_ground);
void overRect(SDL_Surface* s, int x, int y, int w, int h, Uint8 grey, Uint8 alpha);
Uint8 spriteAlpha(int a);
void surfaceSprite(SDL_Surface* screen, SDL_Surface* s, const SDL_Rect* src, SDL_Rect r, int a);
void blitCentred(SDL_Surface* dst, SDL_Surface* s, int cx, int cy, float factor, Uint8 a, Uint8 c);
void drawRested(SDL_Surface* screen, SDL_Surface* (*get)(const RowGeo*, Entry*, TileKind, bool), const RowGeo* g,
				Entry* e, TileKind kind, float s, int cx, int cy, Uint8 a);
void drawTileSurface(SDL_Surface* dst, SDL_Surface* s, SDL_Rect r, int a);
// The main-menu marks drawn next in the ink easing to the Main color, lerp(ink, accent, 1 - d) by their distance d from
// the position; a game's or a folder's name (the Tools listing) in the ink (d < 0: as composed).
void RowView_setMarkLit(TileKind kind, float d);

// rowview_items.c
extern SDL_Surface* ph_shadow;
bool itemFind(const char* key, SDL_Surface** out);
SDL_Surface* itemStore(const char* key, SDL_Surface* s);
SDL_Surface* sideCopy(const char* full_key, SDL_Surface* full, float scale);

// rowview_menu.c
void rowPadBox(const RowGeo* g, int* w, int* h);
const char* toolIconFile(Entry* e, const char* name);
// Whether a tool shows its pak's own icon.png: in the item keys, so one copied in replaces the kept item.
bool toolIconOwn(Entry* e, TileKind kind, const char* name);
void drawRow(SDL_Surface* screen, const RowGeo* gp, int n, int sel, float pos, int pad_w, int pad_h);
bool prefetchItems(const RowGeo* g, int n, int sel, Uint32 deadline);

// rowview_cards.c
// The caption height the row (cards or cut-outs) is placed by, gliding toward cap_h (snap: at once)
float captionGlide(float cap_h, bool snap);
// The selection's caption being made between frames (CarDraw_captionOwed)
bool captionOwed(void);
// The game list's row still moving: a card lighting up and the one it left going out, the row following its caption's
// new height, the selection's caption owed
bool cardsAnimating(void);
// A card's caption: its spec, with the rows, the line over the name and the name it points to.
typedef struct {
	CarCaptionSpec spec;
	CarRows rows;
	char over[MAX_PATH];
	char name[256];
} CardCaption;
void captionsClear(void);
void computeGameRowGeo(SDL_Surface* screen, RowGeo* g, RowKind kind);
void cardCaption(const RowGeo* g, Entry* e, TileKind kind, bool layout, float beside_left, CardCaption* out);
void cardOverlaysClear(void);
void drawCardCaption(SDL_Surface* screen, const RowGeo* g, const CardCaption* cc, float top, float beside_left,
					 float beside_bottom);
void drawCards(SDL_Surface* screen, const RowGeo* g, int n, int sel, float pos, bool snap);
void prefetchCard(const RowGeo* g, Entry* e, TileKind k);
bool prefetchCards(const RowGeo* g, int n, int sel, Uint32 deadline);

// rowview_cuts.c
void cutFree(void);
float besideLeft(const RowGeo* g, int i);
float besideBottom(const RowGeo* g, int sel, float pos, int n);
void cutViewEnds(const RowGeo* g, float pos, int n, int* first, int* last);
void drawCuts(SDL_Surface* screen, RowGeo* g, int n, int sel, float pos, bool snap);
void prefetchCut(const RowGeo* g, int i, int sel, Entry* e, TileKind k);

// rowview.c
int textW(TTF_Font* f, const char* t);
CutMenuSlot menuSlot(RowKind kind);
TileKind kindFor(int index, Entry* e);
bool pictureRow(void);

#endif
