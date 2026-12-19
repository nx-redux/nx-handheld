#ifndef MINIMAL_DRAW_H
#define MINIMAL_DRAW_H

// The Minimal's drawing, shared by Home's (home.c, Layouts > Home layout: Minimal) and the tabs' and game lists'
// (minview.c, their Layouts rows: Minimal): big names composed once into surfaces and drawn as GPU sprites, the
// selected one solid in the accent and the others outlined, placed and faded by the body (minimal_body.h); A grows
// the selected name's band over the screen before the item opens.

#include "minimal_body.h"
#include "sdl.h"
#include <stdbool.h>

#define MIN_LEAVE_MS 120	 // A: the other names fade out first (a launch, or a list opening),
#define MIN_OPEN_GROW_MS 350 // then a launch's band grows from the selected name over the screen as it goes black
#define MIN_BAND_TINT 0.28f	 // the band: this share of the accent over black (a White accent would flash)
#define MIN_LINE_MAX 256	 // a fitted line's buffer

// The names' font and spacing at the current scale.
typedef struct {
	TTF_Font* font;
	TTF_Font* grown; // the names' font at grown_px: the selected name's marquee
	int font_h;		 // the font's height
	int ascent;		 // TTF_FontAscent(font): where a tag centres
	int pitch;		 // a line's step (the font's size and 2 dp)
	int outline;	 // the font's outline radius (the stroke it draws is about twice it)
} MinMetrics;

// From the body: font UIFont_getPx(name_px, true), grown UIFont_getPx(grown_px, true), pitch b->pitch, outline
// NX_DP(1) / 2 rounded (at least 1: the font's outline radius for a 1 dp stroke). False when a font isn't there or
// the body isn't laid out yet. A cache lookup once the fonts are open, so a page can call it every frame.
bool MinDraw_metricsFor(const MinBody* b, MinMetrics* m);

int MinDraw_textW(TTF_Font* f, const char* text);
// `in` cut to max_w with "..." (GFX_truncateText's, as the game lists' cut text) (out: MIN_LINE_MAX). Empty when
// nothing fits.
void MinDraw_ellipsize(TTF_Font* f, const char* in, char* out, int max_w);

// One name in c sized to its text plus the outline each side, in straight alpha (its ground is c at alpha 0, so the
// blended edges keep c); outlined with the font's outline set to m->outline (its glyphs then sit that far up and left,
// so the solid's are drawn that far in to match).
SDL_Surface* MinDraw_name(const MinMetrics* m, const char* text, SDL_Color c, bool outlined);

// The names composed around the selection: a list of thousands composes only the few a frame shows.
// Over twice the names a frame draws (about 12 on the Brick at most, the window's edges included).
#define MIN_NAME_SLOTS 32
typedef struct {
	bool used;
	int index;				 // its row's
	int room;				 // the width it was fitted to (a tag's change of width fits it again)
	int text_w;				 // its fitted text's width: where its tag goes
	char text[MIN_LINE_MAX]; // its fitted text: the open band and the morph draw it again
	SDL_Surface* solid;		 // in the accent
	SDL_Surface* outline;	 // in the ink (UI_getListTextColor(false))
} MinName;
typedef struct {
	MinName slot[MIN_NAME_SLOTS];
	Uint32 colors; // the accent and the ink the slots were made in (every slot dropped when either changes)
} MinNames;
// Row i's name fitted to room (MinDraw_ellipsize), composed once into a free slot or the one farthest from sel (again
// in its own slot when room changes).
MinName* MinNames_get(MinNames* c, const MinMetrics* m, int i, int sel, const char* name, int room);
void MinNames_clear(MinNames* c); // every slot freed
// Name s with its text's top left at (x, y), at alpha a: the outline (a * (1 - fill)) giving way to the solid
// (a * fill), both grown by scale from the same top left (mid-move both show, and an outline left at its own size
// would double the name's end).
void MinDraw_nameAt(const MinName* s, const MinMetrics* m, int x, int y, float a, float fill, float scale,
					const SDL_Rect* clip, bool sprite, SDL_Surface* dst);

// s into r at alpha and grey level shade: a GPU sprite clipped to clip
// when sprite (the CPU blending a dozen big names a frame held the Brick near 10 fps), else blended into dst (clipped
// by its clip rect). r's w, h: the size to draw at (0: s's own).
void MinDraw_blit(SDL_Surface* s, SDL_Rect r, float alpha, const SDL_Rect* clip, Uint8 shade, bool sprite,
				  SDL_Surface* dst);

// The launch: A on a game or a tool fades the other names out (MinOpen_othersAlpha, for the list's own draw), then
// a dark tint of the accent grows from the name's place over the screen while it goes black, the name (in the
// accent, as it was drawn) staying where it was and fading with it; then the item opens.
typedef struct {
	bool active;
	Uint32 start;
	SDL_Rect from;	   // the name's place when A was pressed
	SDL_Surface* name; // the name in the accent
	float scale;	   // the name's drawn at this (the selected name's grow; 0 reads as 1)
	SDL_Surface* band; // the band's colour (one pixel the GPU stretches),
	Uint32 band_rgb;   // and the colour it was made for
} MinOpen;
// Starts the band on the name, from its place at `from`, the name drawn at scale; false with Menu animations off (the
// item opens straight away).
bool MinOpen_startName(MinOpen* o, const MinMetrics* m, const char* name, SDL_Rect from, float scale);
// The band has gone dark: time to open the item.
bool MinOpen_done(const MinOpen* o);
// What the names other than the selected one keep of their alpha: fading out over MIN_LEAVE_MS while the band runs,
// else 1.
float MinOpen_othersAlpha(const MinOpen* o);
void MinOpen_draw(MinOpen* o, const MinMetrics* m, bool sprite, SDL_Surface* dst);
void MinOpen_free(MinOpen* o);

#endif // MINIMAL_DRAW_H
