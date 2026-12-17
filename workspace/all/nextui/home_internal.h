#ifndef HOME_INTERNAL_H
#define HOME_INTERNAL_H

// Home's state and helpers its parts share: home.c owns the state, home_draw.c the pixel and text helpers,
// home_cards.c the card composers and their cache. Not for any other module.

#include "home.h"

#include "defines.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "minimal_draw.h"
#include "ui_accent.h"

#define LINE_MAX MIN_LINE_MAX
#define PENDING "\xE2\x80\xA6" // U+2026: a card's or the name line's value before the stats arrive

static const SDL_Color C_WHITE = {255, 255, 255, 255};
static const SDL_Color C_BLACK = {0, 0, 0, 255};
static const SDL_Color C_GREY = {0x99, 0x99, 0x99, 255}; // COLOR_GRAY, the hint grey

// A card's ground and ink: black / white plain, the accent / its ink lit (selected), opaque (only the List pill wears
// Color 1's opacity).
static inline SDL_Color opaque(SDL_Color c) {
	c.a = 255;
	return c;
}
static inline SDL_Color cardBg(bool lit) {
	return lit ? opaque(UI_accent()) : C_BLACK;
}
static inline SDL_Color cardInk(bool lit) {
	return lit ? opaque(UI_onAccent()) : C_WHITE;
}

typedef enum { CARD_CONTINUE, // the Grid's Continue, Pick a game, pins, shelf games and cards (the Carousel's too)
			   CARD_PICK,
			   CARD_GAME,
			   CARD_SHELF,
			   CARD_MONTH,
			   CARD_MOST,
			   CARD_ALL,			  // the Carousel's All games
			   CARD_WELCOME,		  // the Carousel's Pick a game
			   CARD_TITLE } CardKind; // a Carousel game with no picture at all: its name (ref: its item)

// A Carousel card's look in greyscale as a whole: a cut-out row's side item greying with the boxes (or'd into a look).
#define CARD_LOOK_GREY 0x10000

// home.c
extern unsigned card_epoch;
extern Entry* cont;
extern char cont_preview[MAX_PATH];
extern Entry* games[HOME_MAX_PINS];
extern HomeGrid grid;
extern HomeShelfCands shelf_cands;
extern unsigned shelf_gen;
extern Entry* shelf_games[HOMESHELF_ITEMS];
extern Entry* most_entry;
extern int built_art;
extern int car_n;
extern char mosaic[4][MAX_PATH];
extern int nmosaic;
extern bool stamp_waiting;
float homeScale(void);
float homeSp(float sp);
int homeDp(float dp);
int px(float bpx);
int dpPx(float dp);
bool carousel(void);
bool gridMode(void);
Entry* carEntry(int i);
bool currentStats(HomeStats* st);

// home_draw.c
float clamp01(float v);
int clampRadius(int r, int w, int h);
void fillRounded(SDL_Surface* s, int x, int y, int w, int h, int r, SDL_Color c, int alpha);
void strokeRounded(SDL_Surface* s, int x, int y, int w, int h, int r, int t, SDL_Color c, int alpha);
void maskCorners(SDL_Surface* s, int w, int h, int r);
static inline int textW(TTF_Font* f, const char* text) {
	return MinDraw_textW(f, text);
}
void drawText(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int alpha);
void ellipsize(TTF_Font* f, const char* in, char* out, int max_w);
int wrapLines(TTF_Font* f, const char* text, int max_w, int max_lines, char lines[][LINE_MAX]);

// home_cards.c
int cardRadius(CardKind kind);
void drawInLine(SDL_Surface* s, TTF_Font* f, const char* text, SDL_Color c, int x, int y, int lh);
Uint32 accentRgb(void);
void pickArtFree(void);
const char* toolIcon(Entry* e);
void cardCacheClear(void);
Uint32 fnvStr(Uint32 h, const char* s);
SDL_Surface* cachedCard(CardKind kind, int ref, int w, int h, int look);
void blitCardOver(SDL_Surface* dst, SDL_Surface* surf, SDL_Surface* under, SDL_Rect r, int alpha, Uint8 dim,
				  int radius);
void blitCard(SDL_Surface* dst, SDL_Surface* surf, SDL_Rect r, int alpha, int radius);

#endif
