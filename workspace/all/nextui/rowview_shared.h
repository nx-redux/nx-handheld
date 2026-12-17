#ifndef ROWVIEW_SHARED_H
#define ROWVIEW_SHARED_H

// rowview.c's item surfaces and the main-menu count line, shared with the Vertical orientation (stackview.c): the
// same frameless slots (SP8: Consoles' logo slot, Collections' names, Tools' icon and name), the game lists' cards and
// cut-outs (box art, wheels, Mix pictures, the placeholder case) as the Carousel row draws them, all cached the same
// way, the same "N games" line with its glide and fade, and the game caption beside a stack. Not for any other module.

#include "api.h"
#include "cutout_place.h"
#include "config.h"
#include "defines.h"
#include "sdl.h"
#include "row_model.h"
#include "tiles.h"
#include "types.h"
#include "view_common.h" // the timing and units both views use
#include <stdbool.h>

// Prefetch (built between frames, never forcing one): it may run through a single step's slide once the slide is this
// far through, and stops at the caller's deadline (SDL ticks, wrap-safe).
#define PREFETCH_SLIDE_SHARE 0.6f
static inline bool RowView_pastDeadline(Uint32 deadline) {
	return (Sint32)(SDL_GetTicks() - deadline) >= 0;
}
// A job ahead is only started when what it usually costs still fits before the deadline: a caption (its text, ~5-8 ms
// on the Brick) or a texture upload begun with 2 ms left ran past the next frame's start, a late frame. Costs are
// learned per kind (RowView_jobDone with the job's start ticks; a cache hit, under a ms, teaches nothing).
typedef enum { PF_JOB_CAPTION,
			   PF_JOB_ITEM,
			   PF_JOB_COUNT } PrefetchJob;
bool RowView_jobFits(Uint32 deadline, PrefetchJob job);
void RowView_jobDone(PrefetchJob job, Uint32 t0);

typedef enum { CAP_NONE,
			   CAP_GAME } CapKind;

// A game list's Carousel row, Horizontal, in dp: its cards (a card Art type) or its cut-outs (a cut-out Art type,
// cut), centred, or left-anchored on a profile that asks for it.
typedef struct {
	int art;		// CAROUSEL_ART_*
	float aspect;	// a card's width over its height; a cut-out's usual one (Cut_kindAspect)
	bool cut;		// cut-outs (kind ROW_BACKDROP_BOX): pictures fitted whole, each spaced by its drawn width
	bool left;		// left-anchored (lp), else centred (place, or slot for cut-outs)
	CarPlace place; // centred cards
	CutRow slot;	// centred cut-outs: the slot, the side items' step and the caption gap
	float box;		// the box the row is placed in (dp)
	CarLeft lp;		// left-anchored
	float reach;	// steps out an item draws
	CarText text;	// the caption's sizes
	float name_h;	// the caption name's line
	float row_h;	// an info row's line
	float over_h;	// the line over the name and its gap; 0 without one
	int rows;		// centred: the info rows the caption keeps room for
} CarRowGeo;

// Where the items sit and how big they are (px), for one frame.
typedef struct {
	RowKind kind;
	CapKind cap;
	RowSizes sz;		// the slot (dp) and its neighbour scale
	int cx, cy;			// the selection's centre (px): the row's centre, or a stack's selection
	int full_w, full_h; // the centre item at rest (px)
	int side_w, side_h; // a neighbour at rest (px)
	float k;			// a Backdrop slot's content scale: min(1, slot_w / spec slot_w)
	bool vertical;		// a Vertical stack's slots (stackview.c): their own cache keys, and a logo-less console's
						// count under at least a half-slot "logo" (§8f.3)
	CarRowGeo car;		// a game list's Carousel (kind ROW_CAROUSEL, or ROW_BACKDROP_BOX): its Art type and caption
						// sizes, and the row's place (not vertical): full_w x full_h is its selected card (side_w x
						// side_h its first side card), or the room a cut-out is fitted into
} RowGeo;


// The selected item as drawn this frame (px offsets from g->cx / g->cy), for the count line on it.
typedef struct {
	int dx, dy;
	float scale, alpha;
	bool visible;
} RowPlace;

// The spec slot widths a slot's content scale k divides by (min(1, slot_w / spec)).
#define ROWVIEW_LOGO_SLOT_W_SPEC 330.0f
#define ROWVIEW_TOOL_SLOT_W_SPEC 150.0f
#define ROWVIEW_COLL_SLOT_W_SPEC 300.0f	   // Horizontal Collections: twice the tool slot, the text scale unchanged
#define ROWVIEW_TOOLROW_SLOT_W_SPEC 240.0f // Horizontal Tools: the wider slot, its content scaled by the factor below
#define ROWVIEW_TOOLROW_CONTENT 1.3f

// Tile kinds per index of the current list (worked out on first sight, kept per list and tab generation).
void RowView_syncKinds(int n);
TileKind RowView_kindFor(int index, Entry* e);
// A frameless slot item (Consoles, Collections, Tools) at a rest size: the selected one, or a neighbour (side). Cached.
SDL_Surface* RowView_slotItem(const RowGeo* g, Entry* e, TileKind kind, bool side);
// The main-menu marks' Main color for the items drawn next, by their distance d from the row's position (d < 0: none)
void RowView_setMarkLit(TileKind kind, float d);
// s centred on (cx, cy), scaled by factor (1:1 at 1), at alpha a, onto an opaque dst.
void RowView_blitItem(SDL_Surface* dst, SDL_Surface* s, int cx, int cy, float factor, Uint8 a);
// The main-menu "N games" line for the selection `sel` drawn at `at` (Consoles: under the selection's logo as drawn,
// gliding; Collections: on the item, fading in). Nothing for other kinds. `snap`: a new list, tab or screen.
void RowView_drawCount(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int sel, const RowPlace* at,
					   bool snap);

// A game list's Carousel or Backdrop (either orientation) draws this frame as GPU sprites: one with items, and no
// context menu open (it draws over the body on the screen). Its picture, items, caption and edge fade are then sprites
// and the screen's body holds nothing that moves.
bool RowView_gameSprites(void);
// Whether prefetch must wait: B's exit fade, or the picture's crossfade when it runs on the CPU (in sprite mode it is
// the GPU's, and a held D-pad's steps keep it running).
bool RowView_prefetchBlocked(void);
// The frame showed an older caption of the selection (its info rows since changed, sprite mode): prefetch makes the
// selection's own first, then RowView_captionRefreshed (one more frame shows it).
bool RowView_captionStale(void);
void RowView_captionRefreshed(void);
// Build one main-menu item ahead at the selected size (side false) or a neighbour's (a cache hit builds nothing).
void RowView_prefetchItem(const RowGeo* g, Entry* e, TileKind kind, bool side);
// A game list's vertical stack (stackview.c): g for its selected item, w x h dp (cards: cut false; cut-outs: their
// slot), its neighbours' scale and the gap; the Art type and caption sizes the row's. stackview sets cx and cy.
void RowView_gameStackGeo(bool cut, float w, float h, float scale, float gap, RowGeo* g);
// A card at r (px), lit by lit, at alpha (over the picture its corners clear and its alpha toward it; on black faded by a
// black layer), drawn as the card row's: its unlit look grey or in colour by Appearance > Unselected art, never
// darkened.
void RowView_drawStackCard(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, SDL_Rect r, float lit,
						   float alpha, bool selected);
// A cut-out stack's items' drawn heights at full size (dp, per index of the n items): each picture fitted whole in the
// slot, its kind's usual shape until it loads. Items ask_first .. ask_last have their pictures asked for first, so a
// shape that became known places them this frame. NULL when it can't keep them (out of memory).
const float* RowView_stackCutHeights(const RowGeo* g, int n, int ask_first, int ask_last);
// Cut-out i centred on (cx, cy) px at its drawn size times scale, at alpha, greying by its saturation sat (its grey copy
// under the colour one): its box art, or the placeholder case. After RowView_stackCutHeights this frame.
void RowView_drawStackCut(SDL_Surface* screen, const RowGeo* g, int i, int cx, int cy, float scale, float alpha,
						  float sat, bool selected);
// Item i's look made ahead (and its textures in sprite mode): a card's, or a cut-out's picture or placeholder case.
void RowView_prefetchStackItem(const RowGeo* g, int i);
// The game caption beside a stack: the console line over the name (the Games tab's, as the row's), the name in the
// accent in up to 3 lines, then each info row on a line of its own, from x in a column w px wide (right: its text
// against the column's end), centred on cy and kept inside the body (body_top, body_h). One cached surface.
void RowView_drawSideCaption(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int x, int w, int cy,
							 int body_top, int body_h, bool right);
// The same caption made ahead (stackview's prefetch), then (sprite mode) its texture if that still fits before the
// deadline: false when it didn't (stop for this frame).
bool RowView_prefetchSideCaption(const RowGeo* g, Entry* e, TileKind kind, int w, bool right, Uint32 deadline);

// The Consoles tab's controller art (Layouts > Consoles background): console e's pad fitted in box_w x box_h px,
// centred on (cx, cy), scaled with its item, at Pad_alpha(d) (0.6 focused, gone a step away). Nothing for other kinds,
// a console without a pad, or the setting off. Drawn just before the item's logo.
void RowView_drawPad(SDL_Surface* screen, Entry* e, TileKind kind, int box_w, int box_h, int cx, int cy, float scale,
					 float d);
// Console e's pad id (Pad_idForFolder), or NULL; for a stack's spacing.
const char* RowView_padId(Entry* e, TileKind kind);
// Load ahead (a cache hit loads nothing) the pad RowView_drawPad would draw for console e in box_w x box_h px.
// Consoles: queue the logos and controllers around sel on the art loader (artloader.h), nearest first.
// Consoles in sprite mode: its logo as a GPU sprite (the selection's crisp one once decoded, else the half/quarter level
// scaled by the GPU). False when it is not that case (draw as before).
bool RowView_drawConsoleLogo(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int cx, int cy, float scale,
							 Uint8 a, bool selected);
void RowView_warmConsoleArt(int slot_w, int slot_h, int pad_w, int pad_h, int sel);
void RowView_prefetchPad(Entry* e, TileKind kind, int box_w, int box_h);
// The Consoles "N games" line's height (px) for this geometry's text scale.
int RowView_countLineH(const RowGeo* g);

// A Vertical stack's Consoles "N games" on its own item e (centre cx, cy px, live scale, d steps from the position):
// 8 dp under the item's logo as drawn, scaled with it, fading 1 − d (Stack_countOn). Nothing for other kinds. The
// stack draws it on the items within a step of the position, instead of RowView_drawCount's fixed-slot glide.
void RowView_drawItemCount(SDL_Surface* screen, const RowGeo* g, Entry* e, TileKind kind, int cx, int cy, float scale,
						   float d);

#endif
