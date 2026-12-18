#ifndef CAROUSEL_DRAW_H
#define CAROUSEL_DRAW_H

// The Carousel's drawing pieces every Carousel shares (the game lists' row first): its text's line heights, its
// caption composed once into a surface (its spec's shared tail, and made ahead between frames), a sprite frame's
// upload cap, a game card's ink edge, the side edge fades, the 1-px fade strips and the black texture its sprites
// stretch, a row's slide and the two eases that run beside it (a card lighting up as the selection reaches it, the
// caption's glide to a new height).

#include "carousel_caption.h"
#include "carousel_prefetch.h" // CarWarm
#include "carousel_row.h"
#include "sdl.h"
#include "view_common.h" // Tween
#include <stdbool.h>

// The font's line at size_dp (px = size_dp × pxPerDp, rounded), dp: TTF_FontHeight(UIFont_getPx(px, bold)) / pxPerDp.
// Fetched now (the font cache may close a font between frames).
float CarDraw_lineH(float size_dp, bool bold);

typedef enum { CAR_ALIGN_CENTRE,
			   CAR_ALIGN_START,
			   CAR_ALIGN_END } CarAlign;
typedef struct {
	const char* path; // the entry's (not drawn): only its own kept caption stands in for it (CarDraw_captionKept)
	const char* over; // the line over the name (hint grey, bold, info size); NULL or "": none, and no room
	bool over_room;	  // the line over the name is configured: its room is kept when over is empty (Home's cards)
	const char* name; // in the accent, bold, name size, up to name_lines lines, the last ellipsized
	int name_lines;
	const CarRows* rows; // one line each, hint grey, info size, ellipsized
	float name_dp, info_dp;
	int w; // the column's width (px)
	CarAlign align;
	bool shadow; // a text shadow in the ground colour (over a Backdrop picture)
} CarCaptionSpec;
// The caption as one cached surface (a few kept, keyed by every field and the accent), lines CAR_ROW_GAP dp apart;
// *content_h its laid-out height (px). Owned by the cache: valid until a later call evicts it.
SDL_Surface* CarDraw_caption(const CarCaptionSpec* c, int* content_h);
// The kept caption for c, made nothing: true with it when it is c's own; else false with the newest kept one of the
// same game and look whose rows differ (*out NULL: none), to stand in while c's own is made between frames. *look: a
// hash of c but its rows, so the caller can tell one game's wait from the next.
bool CarDraw_captionKept(const CarCaptionSpec* c, SDL_Surface** out, int* content_h, Uint32* look);
// The glyph before a row (the trophy before the achievement count, the clock before the play time), or NULL.
const char* CarDraw_rowGlyph(const CarRow* r);
// The glyph at (x, y) on a line lh px tall, min(GLYPH_DP, lh) square, tinted c (shadowed when asked): its room (width +
// GLYPH_GAP_DP), 0 for none. dst NULL: only measured.
int CarDraw_glyph(SDL_Surface* dst, const char* glyph, int x, int y, int lh, SDL_Color c, bool shadow);
// The caption's height (dp) for a spec, as laid out (no surface): the reserve and the glide's target.
float CarDraw_captionH(const CarCaptionSpec* c);
// What CarDraw_prefetchCaption got done before the deadline (the caller decides whether to skip on or stop; a later
// step finds the caption kept and uploads it).
typedef enum {
	CAR_AHEAD_DONE,		 // the caption and, in sprite mode, its texture
	CAR_AHEAD_NO_ROOM,	 // the caption's cost did not fit: none made
	CAR_AHEAD_NO_UPLOAD, // the caption made or kept, its texture's cost did not fit
} CarAhead;
// c's caption made ahead (a kept one costs nothing), then in sprite mode its texture as a job of its own: the two
// together rarely fit what's left of a frame. warm: Home's, a kept caption or its same-look stand-in looked up first
// (CarDraw_captionKept) and the texture through the list (CarWarm_texture). NULL (a game list's): only c's own kept
// caption counts as kept (no stand-in is touched, so the cache keeps its eviction order), and its texture is made when
// an upload's cost still fits, with no failed list and no job accounting.
CarAhead CarDraw_prefetchCaption(const CarCaptionSpec* c, bool sprites, Uint32 deadline, CarWarm* warm);
// The spec tail every game caption shares, on c's row (screen_w px wide): across, its width under the row or beside a
// left-anchored selection from beside_left (dp) to the screen's edge inset, the name's lines and the alignment; stood
// on end (vertical), the stack's caption column stack_w px wide, STACK_CAPTION_NAME_LINES, the text against the stack
// (right: the column's end) and a shadow beside cut-outs (their pictures have no card ground under the caption's
// side). Across, the shadow stays the caller's.
void CarDraw_gameCaptionTail(CarCaptionSpec* out, const CarRowGeo* c, int screen_w, float beside_left, bool vertical,
							 bool right, int stack_w);

// The selection's caption in a sprite frame. A kept caption of the same game and look whose rows are older (its play
// time or trophies landed after the selection did) stands in for up to CAR_CAPTION_STALE_MS while the frames between
// make its own (refresh, then CarDraw_captionRefreshed): made in the frame, it would make that frame late on the Brick.
// One per row that draws a caption.
typedef struct {
	bool refresh; // the frame showed an older one: the selection's own is made next, between frames
	bool redraw;  // made between frames: one more frame shows it
	Uint32 at;	  // when the older one first stood in: past CAR_CAPTION_STALE_MS the frame makes it after all
	Uint32 look;  // whose (CarDraw_captionKept's look) at is
} CarCaptionWait;
#define CAR_CAPTION_STALE_MS 250
// c's caption for this frame: in sprite mode its kept one, else a stand-in as above, else made now; out of sprite
// mode made now (CarDraw_caption).
SDL_Surface* CarDraw_captionOrStandIn(const CarCaptionSpec* c, int* content_h, bool sprites, CarCaptionWait* w);
// The selection's own caption was made between frames: one more frame shows it.
void CarDraw_captionRefreshed(CarCaptionWait* w);
// A frame is owed to the caption: its own is still to be made between frames, or was made and not yet shown (that
// one is counted as it is asked).
bool CarDraw_captionOwed(CarCaptionWait* w);

// One sprite frame's bookkeeping: whether it draws sprites, the selection's texture always allowed (selected: set
// while the selection's item or caption is drawn), how many textures it made (uploads: past the first, only the
// selection's are allowed), and whether one waited (the caller keeps the redraws coming). An upload costs ~3-5 ms on
// the Brick, and a held D-pad lands several pictures from the art thread at once: past the first, each shows a frame
// or two later.
typedef struct {
	bool sprites, selected, waiting;
	int uploads;
} CarFrame;
// A frame starts: sprites or not, no upload made, none waiting (selected is the drawing code's, set and cleared
// around each item).
void CarFrame_begin(CarFrame* f, bool sprites);
// Whether s may get its texture this frame: it has one, it is the selection's, or none other has been made (counted);
// else waiting is set.
bool CarFrame_allow(CarFrame* f, SDL_Surface* s);

// A game card's ink edge at w x h px (Tiles_inkEdgeOverlay), one kept and made again at another size. NULL: no memory
// (a later call tries again). Owned here: freed by CarDraw_quit.
SDL_Surface* CarDraw_inkEdge(int w, int h);

// The edge fades: CAR_EDGE_FADE_DP (CarDraw_edgeFadeW px) at the left and / or right screen edge over rows
// [top, top + h) px, fading what is drawn there into the ground under it: a black gradient (transparent inside), or
// while the Backdrop picture shows its own pixels (CarPicture_edges) at that gradient's alpha. GPU sprites in sprite
// mode, else blended into the screen.
int CarDraw_edgeFadeW(int screen_w);
void CarDraw_edgeFades(SDL_Surface* screen, int top, int h, bool left, bool right, bool sprites);
// A game row's edge fades (carousel_row.h, the box's top box_y dp under the screen's): centred, both sides always, over
// every item's band (cards: the row shifted down by shift, Car_shift; cut-outs: the selected slot's top at sel_top, dp
// in the box); left-anchored, over the side items only, each side while a game lies past it (cut-outs: by their n
// widths extent).
void CarDraw_cardFades(SDL_Surface* screen, const CarRowGeo* c, float box_y, int n, float pos, float shift,
					   bool sprites);
void CarDraw_cutFades(SDL_Surface* screen, const CarRowGeo* c, float box_y, const float* extent, int n, float pos,
					  float sel_top, bool sprites);

// A 1-px strip (1 x len vertical, len x 1 horizontal) of black at a per-pixel alpha, kept as a surface and its
// texture: made again when its key, length or orientation changes.
typedef struct {
	SDL_Surface* s;
	int len;
	Uint32 key;
	bool vertical;
} CarStrip;
// The strip's texture for alpha (len entries, from the strip's top or left), stretched by the GPU over a band; key:
// what the table is made from besides len (0: nothing), so a changed table is made again. NULL: no memory (a later
// call tries again).
SDL_Texture* CarStrip_texture(CarStrip* c, int len, bool vertical, const Uint8* alpha, Uint32 key);
void CarStrip_free(CarStrip* c);
// One opaque black pixel, stretched by the GPU wherever black goes over (or under) the sprites. NULL: no memory.
SDL_Texture* CarDraw_blackTexture(void);

// How lit each item is: 1 on the selection, eased in over CAR_LIT_MS (ease-out 0, 0, 0.58, 1) as it arrives and out
// from the one it left; snap sets the selection at once.
typedef struct {
	int from, to;
	Tween tw;
} CarLit;
void CarLit_select(CarLit* l, int sel, bool snap);
float CarLit_of(const CarLit* l, int i);
bool CarLit_animating(const CarLit* l);

// The caption's drawn height gliding over CAR_GLIDE_MS (UI_easeStandard) toward a new target; snap: at once.
typedef struct {
	float from, to;
	Tween tw;
} CarGlide;
void CarGlide_to(CarGlide* g, float target, bool snap);
float CarGlide_value(const CarGlide* g);

// A row's position (items, the selection's index) easing from one selection to the next over ms (CAR_SLIDE_MS,
// UI_easeStandard; decel: the Minimal's decelerating settle, UI_easeOutCubic), retargeted from where it is by a held
// D-pad's repeats. Zeroed: at rest on 0.
typedef struct {
	float from, to;
	Tween tw;
	bool retargeted; // the slide began while another ran (a held D-pad's repeats)
	bool decel;
	Uint32 ms;
} CarSlide;
// The slide toward sel from the position reached (CAR_SLIDE_MS, UI_easeStandard; retargeted when one was still
// running); snap: at rest on sel at once.
void CarSlide_to(CarSlide* s, float sel, bool snap);
// The Minimal's settle: from `from` into `to` over ms, decelerating; at rest at once with Menu animations off or
// nowhere to go.
void CarSlide_settle(CarSlide* s, float from, float to, Uint32 ms);
float CarSlide_pos(const CarSlide* s);
// The frame's tick: true while the slide runs and on one settled frame as it clears (tweenTick), at rest on its target.
bool CarSlide_tick(CarSlide* s);
// Whether work between frames may run: not through the first share of a single step's slide (a held D-pad's
// retargeted slide never gets that far, so it builds for its target).
bool CarSlide_gate(const CarSlide* s, float share);

// Free the kept captions, the fades, the ink edge and the black texture.
void CarDraw_quit(void);

#endif
