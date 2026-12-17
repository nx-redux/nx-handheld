#ifndef HOME_INTERNAL_H
#define HOME_INTERNAL_H

// Home's state and helpers its parts share: home.c owns the state, home_draw.c the pixel and text helpers,
// home_cards.c the card composers and their cache, home_gridview.c the Grid's draw, home_carousel.c the Carousel's
// draw, its animation and build state and its cached surfaces, home_minimal.c the Minimal's and the reason tags,
// home_hints.c the bottom row. Not for any other module.

#include "home.h"

#include "carousel_draw.h"
#include "carousel_place.h"
#include "defines.h"
#include "gameinfo.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_grid.h"
#include "home_layout.h"
#include "home_list_layout.h"
#include "home_name.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "menutabs_model.h"
#include "minimal_body.h"
#include "minimal_draw.h"
#include "ui_accent.h"
#include "view_common.h"

#define SEL_MS 120			  // selection crossfade
#define SLIDE_MS CAR_SLIDE_MS // the Carousel row's slide, UI_easeStandard (as the game lists' Carousel)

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

// The reason tags' cache (list_tags in home.c, filled by home_minimal.c's tagSurface)
#define LIST_TAGS 24 // twice the rows a frame draws (about 12 on the Brick at most, the window's edges included)
typedef struct {
	char text[32];
	bool lit;
	bool minimal; // the Minimal's size
	Uint32 key;	  // the tag's px and its ink
	SDL_Surface* s;
	unsigned lru;
} ListTag;

// What Home_prefetchStep builds ahead for (car_pf in home_carousel.c: armed by the Carousel's render, disarmed by
// Home_render each frame)
typedef struct {
	bool armed;
	int sel, n, screen_w;
	int first, last; // the items the frame drew within reach
} CarPrefetch;

// home.c
extern unsigned card_epoch;
extern Entry* cont;
extern char cont_preview[MAX_PATH];
extern Entry* games[HOME_MAX_PINS];
extern int ngames;
extern Entry* tools[HOME_MAX_PINS];
extern int ntools;
extern HomeGrid grid;
extern int grid_sel;
extern int grid_prev;
extern bool grid_prev_bar;
extern HomeShelfCands shelf_cands;
extern unsigned shelf_gen;
extern HomeShelfItem shelf_items[HOMESHELF_ITEMS];
extern Entry* shelf_games[HOMESHELF_ITEMS];
extern int nshelf;
extern Entry* most_entry;
extern int built_art;
extern HomeBar bar;
extern bool bar_focus;
extern int bar_place;
extern HomeCarRow car_rows[HOMECAR_MAX];
extern int car_n;
extern int car_sel;
extern bool car_snap;
extern Tween focus_tw;
extern char mosaic[4][MAX_PATH];
extern int nmosaic;
extern bool pic_shown;
extern float pos_from, pos_to;
extern Tween slide_tw;
extern unsigned slide_ms;
extern bool slide_decel;
extern bool car_retargeted;
extern HomeMinGlide min_glide;
extern bool focus_can_resume;
extern ListTag list_tags[LIST_TAGS];
extern unsigned list_tags_tick;
extern int min_sel;
extern MinBody min_body;
extern MinNames min_names;
extern MinMetrics min_m;
extern bool min_have_m;
extern MinOpen min_open;
extern bool min_sprites;
extern Tween sel_tw;
extern SDL_Surface* hint_bar;
extern char hint_key[256];
extern bool stamp_waiting;
float homeScale(void);
float homeSp(float sp);
int homeDp(float dp);
int px(float bpx);
int dpPx(float dp);
bool carousel(void);
HomeTile carTile(int i);
bool gridMode(void);
float currentPos(void);
float currentScroll(void);
bool bottomRow(void);
const HomeTile* focusedTile(void);
Entry* tileEntry(const HomeTile* t);
Entry* carEntry(int i);
bool plainDir(const HomeTile* t);
Entry* gameTracker(void);
bool opensTracker(const HomeTile* t);
void readyFocus(void);
MenuTabId pickGameTab(void);
bool xResumes(const HomeTile* t);
bool currentStats(HomeStats* st);
bool minFonts(void);
bool infoFor(const char* path, GameInfo* out);
bool infoAhead(const char* path, GameInfo* out);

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

// home_gridview.c
void overPremul(SDL_Surface* src, SDL_Surface* dst, int dx, int dy);
void shelfNameIn(int ref, HomeNameIn* in);
void tileText(const HomeTile* t, char* name, size_t nsize, char* reason, size_t rsize, char* console, size_t csize,
			  const char** path_out);
void gridSurfacesFree(void);
void gridRender(SDL_Surface* dst);

// home_hints.c
bool allOpens(void);
void renderHints(SDL_Surface* dst);

// home_carousel.c
extern CarLit home_car_lit;
extern CarGlide home_car_glide;
extern float car_aspect[HOMECAR_MAX];
extern bool car_sprites;
extern int car_uploads;
extern bool car_upload_waiting;
extern CarCaptionWait car_cap_wait;
extern int warm_nfailed;
extern CarPrefetch car_pf;
void carSurfacesFree(void);
int carBodyH(SDL_Surface* dst);
bool carIsCard(int i);
float rowFocus(void);
void carRender(SDL_Surface* dst);

// home_minimal.c
int minCount(void);
void minRender(SDL_Surface* dst);
void minMarquee(void);
bool minOpenStart(void);
void minSetSel(int sel);
void minGlideStart(int dir);
void minGlideStep(bool* dirty);

#endif
