#ifndef HOME_INTERNAL_H
#define HOME_INTERNAL_H

// Home's state and helpers its parts share: home.c owns the state, home_draw.c the pixel and text helpers (declared in
// home_draw.h, which other modules share), home_cards.c the card composers and their cache, home_gridview.c the Grid's
// draw and its page's motion (Home's page and a list's), home_carousel.c the Carousel's draw, its animation and
// build state and its cached surfaces, home_minimal.c the Minimal's and the reason tags, home_hints.c the bottom row.
// Not for any other module.

#include "home.h"

#include "carousel_draw.h"
#include "carousel_place.h"
#include "carousel_prefetch.h"
#include "defines.h"
#include "game_grid.h"
#include "gameinfo.h"
#include "grid_draw.h"
#include "home_bar.h"
#include "home_carousel_layout.h"
#include "home_draw.h"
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

#define SEL_MS 120 // selection crossfade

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
			   CARD_ALL,			 // the Carousel's All games
			   CARD_WELCOME,		 // the Carousel's Pick a game
			   CARD_TITLE,			 // a Carousel game with no picture at all: its name (ref: its item)
			   CARD_ENTRY,			 // a game list's entry on its Grid (ref: its index in top->entries)
			   CARD_TOOL } CardKind; // a tool on the Tools tab's Grid, its icon alone (ref: its index in top->entries)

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

// home.c
extern unsigned card_epoch;
extern Entry* cont;
extern char cont_preview[MAX_PATH];
extern Entry* games[HOME_MAX_PINS];
extern int ngames;
extern Entry* tools[HOME_MAX_PINS];
extern int ntools;
extern HomeGrid grid;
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
extern CarSlide home_slide;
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
extern SDL_Surface* hint_bar;
extern char hint_key[256];
extern bool stamp_waiting;
float homeScale(void);
float homeSp(float sp);
int homeDp(float dp);
int px(float bpx);
bool carousel(void);
HomeTile carTile(int i);
bool gridMode(void);
float currentPos(void);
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

// home_cards.c
int cardRadius(CardKind kind);
Uint32 accentRgb(void);
void pickArtFree(void);
const char* toolIcon(Entry* e);
// A tool icon's file sized to its pixels ink_h tall, a wide one to ink_h wide instead (*ink: those pixels' rect in it;
// MenuArt's, not to be freed). NULL when the file is missing.
SDL_Surface* toolIconIn(const char* file, int ink_h, SDL_Rect* ink);
void cardCacheClear(void);
// The tiles a list's Grid page (a game list's, the Tools tab's) draws this frame: its cards' room in the cache (a share
// apart from Home's)
void cardCacheListTiles(int n);
void cardCacheListFree(CardKind kind); // a list's cards of that kind (CARD_ENTRY, CARD_TOOL), once off Grid
Uint32 fnvStr(Uint32 h, const char* s);
SDL_Surface* cachedCard(CardKind kind, int ref, int w, int h, int look);

// home_gridview.c
// A Grid page's look crossfade and scroll: Home's, and a list's (a game list's, the Tools tab's)
typedef struct {
	Tween look;		// SEL_MS: the tiles' looks crossfade from the last focus
	float from, to; // the page's scroll, screen px
	Tween scroll;	// HOMEGRID_SCROLL_MS on UI_easeStandard; a held D-pad's repeats retarget it
} GridMotion;
// The looks crossfade from the last focus, and the scroll eases from where it is to target (no tween when it is there)
void gridMotionFocus(GridMotion* m, float target);
void gridMotionSnap(GridMotion* m, float target); // settled at target, both tweens off
float gridMotionScroll(const GridMotion* m);
// The frame's tick: true while either tween runs and on the settled frame as it clears
bool gridMotionTick(GridMotion* m);
// What a frame of a Grid page draws
typedef struct {
	HomeGridBands b;
	float scroll_end;
	const GameGrid* list; // NULL: Home's items (grid); else the current Directory's entries
	bool tools;			  // the list is the Tools tab's: its tiles are the tools' icons (CARD_TOOL), not games
	int sel, prev;		  // the focus and the tile the looks crossfade from; -1: none (Home's bar holds it)
	const GridMotion* m;
	bool bottom_row; // false: black at 90 % under the view
} GridPage;
void shelfNameIn(int ref, HomeNameIn* in);
void tileText(const HomeTile* t, char* name, size_t nsize, char* reason, size_t rsize, char* console, size_t csize,
			  const char** path_out);
void gridSurfacesFree(void);
void gridRender(SDL_Surface* dst, const GridPage* pg);

// home_hints.c
bool allOpens(void);
void hintsSurfacesFree(void);
void renderHints(SDL_Surface* dst);

// home_carousel.c
void carSurfacesFree(void);
void carRebuilt(int at, int old_sel);
// This frame draws the Carousel as GPU sprites (set by carFrameBegin)
bool carSprites(void);
// A frame's start (Home_render): sprites or not, the prefetch disarmed until a row drawn this frame arms it again
void carFrameBegin(bool sprites);
// The Carousel still moving (Home's tick): an item lighting up, the row following its caption's height, the row greying
// as the bottom row takes the focus, the Backdrop picture's crossfade (pic_mine: Home owns it) and the rows' ground
// easing, the selection's caption owed or a texture left for a later frame
bool carAnimating(bool pic_mine);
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
