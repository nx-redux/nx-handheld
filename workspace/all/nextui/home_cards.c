// Home's cards, each composed at 0,0 into a surface of its own: Continue (or Pick a game), the Grid's games, This
// month, Most played, the Carousel's All games and Pick a game, the title card of a game with no picture, a game
// list's entries on its Grid (Home's game card) and the Tools tab's tools on its Grid (the tool's icon alone). The card cache (cachedCard) keeps each under a key of its kind, size,
// look and a stamp of what it shows, and recomposes it only when that changes. The Grid's look (pictures, title cards,
// the hairline and corners, their blits) is grid_draw's.

#include "home_internal.h"

#include "api.h"
#include "config.h"
#include "content.h"
#include "defines.h"
#include "gameinfo_text.h"
#include "gamelist.h" // GameList_entryName
#include "home_grid.h"
#include "home_name.h"
#include "home_stats.h"
#include "home_strip.h"
#include "homeart.h"
#include "menuart.h"
#include "placeholder_art.h"
#include "tiles.h"
#include "ui_accent.h"
#include "ui_fade.h"
#include "ui_font.h"
#include "view_common.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

///////////////////////////////////////
// Tiles (each composed at 0,0 into its cached surface)

#define TITLE_TILE_W_DP 140.0f // a title card's insets scale with its width over this (never above 1, tiles.c)

// A title card is drawn whole by Tiles_draw, its corners and edge a game card's. A tool's: a main-menu tile's.
int cardRadius(CardKind kind) {
	if (kind == CARD_TITLE)
		return 0;
	if (kind == CARD_TOOL)
		return (int)(TILE_RADIUS_DP * pxPerDp() + 0.5f);
	return GridDraw_radius(kind == CARD_CONTINUE || kind == CARD_PICK || kind == CARD_WELCOME);
}

// A plain (unselected) card's picture, already on s: grey at 25%, as over black, so the lit card stands out.
static void drainCard(SDL_Surface* s, int w, int h) {
	HomeArt_drain(s->pixels, w, h, s->pitch / 4, HOMEART_DRAIN_LEVEL);
}

// A card's text alpha: the lit look's own a, else the plain look's dimmed ink (white at 38%, so it reads under the lit
// card; the lines under a name at 70% of that).
#define DIM_NAME_A 97
#define DIM_SUB_A 68

// The accent as 0xRRGGBB (the theme's alpha dropped).
Uint32 accentRgb(void) {
	SDL_Color a = UI_accent();
	return (Uint32)a.r << 16 | (Uint32)a.g << 8 | a.b;
}

// Pick a game's background: an abstract picture (placeholder_art.c) in the accent's hue, made once per size and accent
// and kept (the card itself is cached too, so this runs on a size or accent change only). Two sizes kept, so a size
// change and back doesn't make it again.
static SDL_Surface* pick_art[2] = {NULL, NULL};
static Uint32 pick_art_rgb[2] = {0, 0};
static unsigned pick_art_lru[2] = {0, 0}, pick_art_clock = 0;

void pickArtFree(void) {
	for (int i = 0; i < 2; i++) {
		if (pick_art[i])
			SDL_FreeSurface(pick_art[i]);
		pick_art[i] = NULL;
	}
}

static SDL_Surface* pickArt(int w, int h) {
	Uint32 rgb = accentRgb();
	int i = -1;
	for (int k = 0; k < 2 && i < 0; k++)
		if (pick_art[k] && pick_art[k]->w == w && pick_art[k]->h == h)
			i = k;
	if (i < 0) // else the empty or least recently used one
		i = !pick_art[0] ? 0 : !pick_art[1]						? 1
						   : pick_art_lru[0] <= pick_art_lru[1] ? 0
																: 1;
	pick_art_lru[i] = ++pick_art_clock;
	SDL_Surface* art = pick_art[i];
	if (art && art->w == w && art->h == h && pick_art_rgb[i] == rgb)
		return art;
	if (art && (art->w != w || art->h != h)) {
		SDL_FreeSurface(art);
		art = pick_art[i] = NULL;
	}
	if (!art)
		art = pick_art[i] = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!art)
		return NULL;
	SDL_LockSurface(art);
	PlaceholderArt_renderRgb(art->pixels, w, h, art->pitch / 4, "nx-pick-a-game", rgb);
	SDL_UnlockSurface(art);
	SDL_SetSurfaceBlendMode(art, SDL_BLENDMODE_NONE);
	pick_art_rgb[i] = rgb;
	return art;
}

// Pick a game (nothing played yet): the accent's abstract picture full-bleed, the mark over it at 10%, the title and
// its line in white and grey; plain, the picture grey and the text dimmed, as Continue's.
static void composePick(SDL_Surface* s, int w, int h, bool lit) {
	SDL_Surface* art = pickArt(w, h);
	int name_a = lit ? 255 : DIM_NAME_A, sub_a = lit ? 255 : DIM_SUB_A;
	if (art) {
		SDL_BlitSurface(art, NULL, s, &(SDL_Rect){0, 0, w, h});
		if (!lit)
			drainCard(s, w, h);
	} else
		SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	// the mark's ink (the PNG is cropped to it) 60% of the card tall, its width following
	SDL_Surface* mark = MenuArt_get("nx_mark.png", w, (int)(h * 0.6f));
	if (mark) {
		SDL_SetSurfaceAlphaMod(mark, 26); // white at 10%
		SDL_BlitSurface(mark, NULL, s, &(SDL_Rect){(w - mark->w) / 2, (h - mark->h) / 2});
		SDL_SetSurfaceAlphaMod(mark, 255);
	}
	// heights first, then each font fetched again right before it draws (a font is only good until the next
	// UIFont_get)
	TTF_Font* big = UIFont_get(homeSp(24), false);
	int big_h = big ? TTF_FontHeight(big) : 0;
	TTF_Font* small = UIFont_get(homeSp(14), false);
	int small_h = small ? TTF_FontHeight(small) : 0;
	if (big_h > 0 && small_h > 0) {
		const char* title = "Pick a game";
		const char* sub = "Nothing played yet";
		int gap = homeDp(4);
		int y = (h - (big_h + gap + small_h)) / 2;
		big = UIFont_get(homeSp(24), false);
		drawText(s, big, title, C_WHITE, (w - textW(big, title)) / 2, y, name_a);
		y += big_h + gap;
		small = UIFont_get(homeSp(14), false);
		drawText(s, small, sub, lit ? C_GREY : C_WHITE, (w - textW(small, sub)) / 2, y, sub_a);
	}
}

// The Grid's picture kind for its tiles (Layouts > Home > Art type, as the Grid was built).
static HomeArtTile gridArtKind(void) {
	return built_art == HOME_GRID_ART_LANDSCAPE ? HOMEART_TILE_LANDSCAPE : HOMEART_TILE_SQUARE;
}

// A game list's Grid's picture kind (Layouts > Games > Art type).
static HomeArtTile listArtKind(void) {
	return CFG_getGameListGridArt() == HOME_GRID_ART_LANDSCAPE ? HOMEART_TILE_LANDSCAPE : HOMEART_TILE_SQUARE;
}

// A list's entry ref (CARD_ENTRY, CARD_TOOL); NULL out of range.
static Entry* listEntry(int ref) {
	return top && ref >= 0 && ref < top->entries->count ? top->entries->items[ref] : NULL;
}

// The Most played card's picture kind: the Grid's Art type's on the Grid, else square.
static HomeArtTile mostArtKind(void) {
	return gridMode() ? gridArtKind() : HOMEART_TILE_SQUARE;
}

// A game with no picture at all: Home's title card with its name.
static void drawTitleCard(SDL_Surface* s, int w, int h, const char* name) {
	GridDrawTitle t = Home_gridTitleText();
	GridDraw_title(s, w, h, name, &t);
}

// Continue on the Grid: its picture alone (the name line names it): the resume frame, else the screenshot, else the
// abstract picture; none at all, the title card.
static void composeContinue(SDL_Surface* s, int w, int h, int level) {
	SDL_Surface* pic = NULL;
	HomeArtState st = HomeArt_continue(cont->path, cont_preview[0] ? cont_preview : NULL, w, h, 0, &pic);
	GridDraw_picture(s, w, h, pic, level);
	if (!pic && st == HOMEART_NONE)
		drawTitleCard(s, w, h, View_displayName(cont));
}

// A pinned or shelf game on the Grid, or a game list's entry (list): its picture alone (HomeArt_tile, its Grid's Art
// type's kind; a plain folder's is its abstract picture, as a pinned folder's on Home); none at all, the title card
// with its name as its name line has it.
static void composeGame(SDL_Surface* s, int w, int h, int level, Entry* e, bool list) {
	SDL_Surface* pic = NULL;
	HomeArtState st = e ? HomeArt_tile(e->path, list ? listArtKind() : gridArtKind(), w, h, &pic) : HOMEART_NONE;
	GridDraw_picture(s, w, h, pic, level);
	char name[256];
	if (!pic && st == HOMEART_NONE && e)
		drawTitleCard(s, w, h, list ? GameList_entryName(e, name, sizeof(name)) : View_displayName(e));
}

///////////////////////////////////////
// The Grid's cards (This month, Most played): sizes in dp (pxPerDp) and sp (NX_SP); a card under 150 dp wide takes
// the small text sizes

#define CARD_PAD_DP 10.0f
#define CARD_CELL_GAP_DP 3.0f
#define CARD_ART_TOP_DP 26.0f  // the title band over the Most played card's picture
#define CARD_TOP_FADE_DP 28.0f // the band melting into the picture under it
#define CARD_GRID_TOP_DP 28.0f // This month's day grid, under its title
#define CARD_FADE_SHARE 0.55f  // the bottom fade, of the card's height
#define CARD_SMALL_DP 150.0f

static bool cardSmall(int w) {
	return w / pxPerDp() < CARD_SMALL_DP;
}

// The cards' fades: black down rows [y0, y0 + n) of s at the stops' alphas (t from 0 at y0 to 1 at the last row,
// linear between them).
static void cardGradient(SDL_Surface* s, int w, int y0, int n, const float* t, const float* a, int nstops) {
	for (int r = 0; r < n; r++) {
		float u = n > 1 ? (float)r / (n - 1) : 0.0f;
		int k = 0;
		while (k < nstops - 2 && u > t[k + 1])
			k++;
		float span = t[k + 1] - t[k], f = span > 0 ? clamp01((u - t[k]) / span) : 1.0f;
		float alpha = a[k] + (a[k + 1] - a[k]) * f;
		if (alpha > 0.0f)
			UI_dimRect(s, &(SDL_Rect){0, y0 + r, w, 1}, (Uint8)(alpha * 255.0f + 0.5f));
	}
}

// The cards' bottom fade, so the text over it reads: clear, 85% at 55% of its height, black at the foot.
static void cardBottomFade(SDL_Surface* s, int w, int h) {
	static const float t[] = {0.0f, 0.55f, 1.0f}, a[] = {0.0f, 0.85f, 1.0f};
	int n = (int)(h * CARD_FADE_SHARE + 0.5f);
	cardGradient(s, w, h - n, n, t, a, 3);
}

// The stat cards' text at a size of theirs: on the Grid sp, in the regular face, as it always drew them; on the
// Carousel the size read as dp, in the bold face, as its own cards beside them.
static TTF_Font* cardSizeFont(float size) {
	return carousel() ? UIFont_getPx(View_dpPx(size), true) : UIFont_get(size, false);
}

// A line box of the stat cards at a size of theirs (cardSizeFont's units), px.
static int cardSizePx(float size) {
	return carousel() ? View_dpPx(size) : NX_SP(size);
}

// A line of card text at size (cardSizeFont), its top at y, cut with "..." to max_w.
static void cardText(SDL_Surface* s, float size, const char* text, SDL_Color c, int x, int y, int max_w) {
	TTF_Font* f = cardSizeFont(size);
	if (!f || !text || !text[0])
		return;
	char line[LINE_MAX];
	ellipsize(f, text, line, max_w);
	drawText(s, f, line, c, x, y, 255);
}

static int cardTextH(float size) {
	TTF_Font* f = cardSizeFont(size);
	return f ? TTF_FontHeight(f) : 0;
}

// This month: its title, the month's days 7 a row from the 1st (across under the title on a square card, its bottom
// fading under the text; on a landscape card on the right, centred top to bottom), the month's time and the
// achievements bottom-left. Selected (lit), the played days and today in the accent. Its days keep their look
// whatever Appearance > Unselected art says (a cut-out row greys the card as a whole, as its boxes).
static void composeMonth(SDL_Surface* s, int w, int h, bool lit) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	HomeStats st;
	currentStats(&st);
	float dp = pxPerDp(), pad = CARD_PAD_DP * dp, gap = CARD_CELL_GAP_DP * dp;
	bool small = cardSmall(w), wide = w > h * 1.4f;
	int text_right = w - (int)(pad + 0.5f);
	if (st.ready) {
		float cell, gx, gy;
		if (wide) {
			cell = (h - (CARD_ART_TOP_DP + CARD_PAD_DP + 4 * CARD_CELL_GAP_DP) * dp) / 5;
			float gw = 7 * cell + 6 * gap, gh = 5 * cell + 4 * gap;
			gx = w - pad - gw;
			gy = (h - gh) / 2;
			text_right = (int)(gx - pad + 0.5f);
		} else {
			cell = (w - 2 * pad - 6 * gap) / 7;
			gx = pad;
			gy = CARD_GRID_TOP_DP * dp;
		}
		int days = HomeStats_monthDays(st.window_start);
		for (int i = 0; i < days && i < HOME_DAYS; i++) {
			bool accent = false;
			int a = HomeStats_cellAlpha(&st, i, lit, &accent);
			float x = gx + (i % 7) * (cell + gap), y = gy + (i / 7) * (cell + gap);
			int x0 = (int)lroundf(x), y0 = (int)lroundf(y);
			int cw = (int)lroundf(x + cell) - x0, ch = (int)lroundf(y + cell) - y0;
			fillRounded(s, x0, y0, cw, ch, (int)lroundf(cell * 0.2f), accent ? cardBg(true) : C_WHITE, a);
		}
		if (!wide)
			cardBottomFade(s, w, h);
	}
	int x = (int)(pad + 0.5f), room = text_right - x;
	cardText(s, small ? 11 : 12, "This month", C_GREY, x, x, room);
	char value[64], ach[64] = "";
	bool played = st.ready && st.total > 0;
	if (!st.ready)
		snprintf(value, sizeof(value), PENDING);
	else if (played)
		GameInfo_durationText(st.total, value, sizeof(value));
	else
		snprintf(value, sizeof(value), "No play yet");
	if (played && CFG_getRAEnable() && CFG_getRAAuthenticated())
		snprintf(ach, sizeof(ach), "%d achievements", st.unlocks < 0 ? 0 : st.unlocks);
	float value_sp = small ? 17 : 20;
	int bottom = h - (int)(pad + 0.5f);
	if (ach[0]) {
		bottom -= cardTextH(11);
		cardText(s, 11, ach, C_GREY, x, bottom, room);
	}
	cardText(s, value_sp, value, played || !st.ready ? C_WHITE : C_GREY, x, bottom - cardTextH(value_sp), room);
}

// Most played this month: the title band, the game's picture from under it (greyed at the card's level, as any game
// picture), its top melting into the band, the bottom fade under the cleaned title (up to 2 lines) and its time this
// month. Pending: an ellipsis for the name and no picture.
static void composeMost(SDL_Surface* s, int w, int h, int level) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	HomeStats st;
	currentStats(&st);
	float dp = pxPerDp();
	bool small = cardSmall(w);
	int art_top = (int)(CARD_ART_TOP_DP * dp + 0.5f), pad = (int)(CARD_PAD_DP * dp + 0.5f);
	SDL_Surface* pic = NULL;
	if (most_entry && h > art_top)
		HomeArt_tile(most_entry->path, mostArtKind(), w, h - art_top, &pic);
	if (pic) {
		SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){0, art_top});
		GridDraw_grey(s, 0, art_top, w, h - art_top, level);
		static const float t[] = {0.0f, 0.45f, 1.0f}, a[] = {1.0f, 0.6f, 0.0f};
		cardGradient(s, w, art_top, (int)(CARD_TOP_FADE_DP * dp + 0.5f), t, a, 3);
	}
	cardBottomFade(s, w, h);
	int room = w - 2 * pad;
	cardText(s, small ? 11 : 12, "Most played", C_GREY, pad, (int)(8 * dp + 0.5f), room);
	bool known = st.ready && st.ntop > 0;
	char name[256] = PENDING, when[64] = "";
	if (known) {
		HomeStrip_cleanTitle(st.top[0].title, name, sizeof(name));
		char d[48];
		GameInfo_durationText(st.top[0].seconds, d, sizeof(d));
		snprintf(when, sizeof(when), "%s this month", d);
	}
	int bottom = h - pad;
	if (when[0]) {
		bottom -= cardTextH(11);
		cardText(s, 11, when, C_GREY, pad, bottom, room);
	}
	float name_sp = small ? 14 : 16;
	int lh = cardSizePx(small ? 17 : 19);
	TTF_Font* f = cardSizeFont(name_sp);
	if (f) {
		char lines[2][LINE_MAX];
		int nl = wrapLines(f, name, room, 2, lines);
		int fh = TTF_FontHeight(f);
		for (int i = 0; i < nl; i++) // the lines' boxes stacked up from the time, each line centred in its box
			drawText(s, f, lines[i], C_WHITE, pad, bottom - (nl - i) * lh + (lh - fh) / 2, 255);
	}
}

// The tool's bundled icon (the one mapping, in tiles.c): by its shown name, else its pak's file name, else the
// unknown-tool icon.
const char* toolIcon(Entry* e) {
	const char* file = Tiles_toolIcon(View_displayName(e));
	if (!file) {
		const char* slash = strrchr(e->path, '/');
		file = Tiles_toolIcon(slash ? slash + 1 : e->path);
	}
	return file ? file : TILE_UNKNOWN_TOOL_ICON;
}

SDL_Surface* toolIconIn(const char* file, int ink_h, SDL_Rect* ink) {
	SDL_Surface* icon = Tiles_toolIconSized(file, ink_h, ink);
	if (icon && ink->w > ink_h) // a wide one: its width to the box instead
		icon = Tiles_toolIconSized(file, ink_h * ink_h / ink->w, ink);
	return icon;
}

// A tool on the Tools tab's Grid: its icon alone in the card's middle (the selected tool's name is on the name line),
// in a box TOOL_CARD_ICON of the card's width (TOOL_CARD_ICON_MAX_DP at most), in the main menu's off-white: at full
// strength lit, dimmed to TOOL_CARD_DIM_A plain. The ink stays off-white lit: the ring marks the selection.
#define TOOL_CARD_ICON 0.6f
#define TOOL_CARD_ICON_MAX_DP 64.0f
#define TOOL_CARD_DIM_A 107 // 42%
static void composeTool(SDL_Surface* s, int w, int h, bool lit, Entry* e) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	float box = fminf(w * TOOL_CARD_ICON, TOOL_CARD_ICON_MAX_DP * pxPerDp());
	SDL_Rect ink;
	SDL_Surface* icon = e ? toolIconIn(toolIcon(e), (int)(box * TILE_TOOL_INK_K + 0.5f), &ink) : NULL;
	if (!icon || ink.w <= 0 || ink.h <= 0)
		return;
	SDL_SetSurfaceColorMod(icon, TILE_MENU_GREY, TILE_MENU_GREY, TILE_MENU_GREY);
	SDL_SetSurfaceAlphaMod(icon, lit ? 255 : TOOL_CARD_DIM_A);
	SDL_BlitSurface(icon, &ink, s, &(SDL_Rect){(w - ink.w) / 2, (h - ink.h) / 2, ink.w, ink.h});
	SDL_SetSurfaceColorMod(icon, 255, 255, 255); // MenuArt's cached surface: its mods put back
	SDL_SetSurfaceAlphaMod(icon, 255);
}

///////////////////////////////////////
// The Carousel's own cards (All games, Pick a game): sizes in dp, their text too (px = dp × pxPerDp)

#define ALL_PAD_DP 12.0f
#define ALL_TITLE_DP 12.0f
#define ALL_TITLE_TOP_DP 8.0f
#define ALL_COUNT_DP 34.0f
#define ALL_COUNT_LINE_DP 38.0f
#define ALL_SUB_DP 12.0f
#define WELCOME_PAD_DP 16.0f
#define WELCOME_GAP_DP 6.0f
#define WELCOME_TITLE_DP 22.0f
#define WELCOME_TITLE_LINE_DP 26.0f
#define WELCOME_SUB_DP 13.0f
static const SDL_Color C_PANEL = {0x12, 0x12, 0x12, 255}; // a mosaic cell's ground while its picture loads

// The font at dp's px, bold (the cards' weight); its height in *h when h is set.
static TTF_Font* cardFont(float dp, bool bold, int* h) {
	TTF_Font* f = UIFont_getPx(View_dpPx(dp), bold);
	if (h)
		*h = f ? TTF_FontHeight(f) : 0;
	return f;
}

// The library's count: the shelves' last result ("" before the first one).
static bool libraryGames(int* games) {
	*games = shelf_cands.games;
	return shelf_gen != 0;
}

// The All games card's mosaic cell k (2 x 2 from art_top, gap apart): its rect.
static SDL_Rect mosaicCell(int w, int h, int art_top, int gap, int k) {
	int cw = (w - gap) / 2, ch = (h - art_top - gap) / 2;
	int col = k % 2, row = k / 2;
	return (SDL_Rect){col ? cw + gap : 0, art_top + (row ? ch + gap : 0), col ? w - cw - gap : cw,
					  row ? h - art_top - ch - gap : ch};
}

// All games: four recent games' pictures as a 2 x 2 mosaic under the title band, 3 dp of black between them (greyed at
// the card's level, as any game picture), the band melting into them, then the bottom fade under the library's
// count and "games · N consoles".
static void composeAll(SDL_Surface* s, int w, int h, int level) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	float dp = pxPerDp();
	int art_top = (int)(CARD_ART_TOP_DP * dp + 0.5f), gap = (int)(CARD_CELL_GAP_DP * dp + 0.5f);
	for (int k = 0; k < 4 && h > art_top + gap; k++) {
		SDL_Rect r = mosaicCell(w, h, art_top, gap, k);
		if (r.w <= 0 || r.h <= 0)
			continue;
		SDL_FillRect(s, &r, SDL_MapRGBA(s->format, C_PANEL.r, C_PANEL.g, C_PANEL.b, 255));
		SDL_Surface* pic = NULL;
		if (k < nmosaic)
			HomeArt_tile(mosaic[k], HOMEART_TILE_SQUARE, r.w, r.h, &pic);
		if (pic)
			SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){r.x, r.y});
	}
	if (h > art_top)
		GridDraw_grey(s, 0, art_top, w, h - art_top, level);
	static const float t[] = {0.0f, 0.45f, 1.0f}, a[] = {1.0f, 0.6f, 0.0f};
	cardGradient(s, w, art_top, (int)(CARD_TOP_FADE_DP * dp + 0.5f), t, a, 3);
	cardBottomFade(s, w, h);
	int pad = View_dpPx(ALL_PAD_DP), room = w - 2 * pad;
	char line[LINE_MAX];
	TTF_Font* f = cardFont(ALL_TITLE_DP, true, NULL);
	if (f) {
		ellipsize(f, "All games", line, room);
		drawText(s, f, line, C_GREY, pad, View_dpPx(ALL_TITLE_TOP_DP), 255);
	}
	int games = 0, sub_h = 0;
	char count[32], sub[64];
	if (libraryGames(&games))
		snprintf(count, sizeof(count), "%d", games);
	else
		snprintf(count, sizeof(count), PENDING);
	snprintf(sub, sizeof(sub), "games" HOMENAME_SEP "%d consoles", Content_consoleCount());
	int bottom = h - pad;
	f = cardFont(ALL_SUB_DP, true, &sub_h);
	if (f) {
		ellipsize(f, sub, line, room);
		drawText(s, f, line, C_GREY, pad, bottom - sub_h, 255);
	}
	int count_h = 0, lh = View_dpPx(ALL_COUNT_LINE_DP);
	f = cardFont(ALL_COUNT_DP, true, &count_h);
	if (f) { // in its line box over the line under it
		ellipsize(f, count, line, room);
		drawText(s, f, line, C_WHITE, pad, bottom - sub_h - lh + (lh - count_h) / 2, 255);
	}
}

// Pick a game (nothing played yet): "N games ready" and where the last game will wait, at the card's foot.
static void composeWelcome(SDL_Surface* s, int w, int h) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	int pad = View_dpPx(WELCOME_PAD_DP), room = w - 2 * pad, sub_h = 0;
	TTF_Font* f = cardFont(WELCOME_SUB_DP, true, &sub_h);
	if (!f || room <= 0)
		return;
	char lines[2][LINE_MAX];
	int nl = wrapLines(f, "The last game you play waits here", room, 2, lines);
	int y = h - pad - nl * sub_h;
	for (int i = 0; i < nl; i++)
		drawText(s, f, lines[i], C_GREY, pad, y + i * sub_h, 255);
	int games = 0, title_h = 0, lh = View_dpPx(WELCOME_TITLE_LINE_DP);
	char title[64], line[LINE_MAX];
	if (libraryGames(&games))
		snprintf(title, sizeof(title), "%d games ready", games);
	else
		snprintf(title, sizeof(title), PENDING);
	f = cardFont(WELCOME_TITLE_DP, true, &title_h);
	if (f) {
		int top = y - View_dpPx(WELCOME_GAP_DP) - lh;
		ellipsize(f, title, line, room);
		drawText(s, f, line, C_WHITE, pad, top + (lh - title_h) / 2, 255);
	}
}

///////////////////////////////////////
// Card cache

// Home's cards and a list's (CARD_ENTRY, CARD_TOOL) each keep a share of their own, so neither evicts the other's: Home
// comes back to its composed cards, and a list always finds room for the tiles it draws (a game list's at most 20 a
// frame, two looks each; a tool's look changes only with the selection, so the Tools tab's tiles take one each).
#define CARD_HOME_MAX 48
#define CARD_LIST_MAX 48
#define CARD_CACHE_MAX (CARD_HOME_MAX + CARD_LIST_MAX)

typedef struct {
	bool used;
	CardKind kind;
	int ref, w, h;
	float scale;
	int look;	  // the Carousel's plain (0) or lit (1); the Grid's grey level, or This month's and Pick a game's lit
	Uint32 stamp; // what the card shows (see cardStamp)
	Uint32 epoch; // stampEpoch() when stamp was taken
	bool settled; // nothing stamp read was still on its way: kept while the epoch holds
	bool full;	  // the composed look is a settled one (cachedCard holds it while its game's lookups come back)
	Uint32 ident; // its game's path (cardIdent)
	unsigned lru;
	SDL_Surface* surf;
} CardSlot;

static CardSlot card_cache[CARD_CACHE_MAX];
static unsigned card_lru = 0;

void cardCacheClear(void) {
	for (int i = 0; i < CARD_CACHE_MAX; i++) {
		GFX_freeSurfaceAndTexture(card_cache[i].surf); // a Carousel card may have its sprite texture
		card_cache[i] = (CardSlot){0};
	}
}

// The tiles a list's Grid page draws (cardCacheListTiles)
static int list_tiles = 0;

void cardCacheListTiles(int n) {
	list_tiles = n > 0 ? n : 0;
}

// A list's cards (a game list's, the Tools tab's) share the cache's list share
static bool listCard(CardKind kind) {
	return kind == CARD_ENTRY || kind == CARD_TOOL;
}

void cardCacheListFree(CardKind kind) {
	for (int i = 0; i < CARD_CACHE_MAX; i++) {
		if (card_cache[i].used && card_cache[i].kind == kind) {
			GFX_freeSurfaceAndTexture(card_cache[i].surf);
			card_cache[i] = (CardSlot){0};
		}
	}
}

// A share's room: every tile drawn in two looks (a crossfade's). The Carousel composes only its own cards and the games
// with no picture.
static int cardCacheLimit(bool list) {
	int n = list ? 2 * list_tiles + 2 : carousel() ? 2 * car_n + 4
												   : 2 * grid.n + 2;
	int max = list ? CARD_LIST_MAX : CARD_HOME_MAX;
	return n < max ? n : max;
}

// Home's stamps hash a NULL string as "" (View_fnvStr's Grid rule hashes it apart): kept, so the card stamps don't
// change.
Uint32 fnvStr(Uint32 h, const char* s) {
	return View_fnvStr(h, s ? s : "");
}


// gen = HomeArt_lastGen() of pic's lookup: a re-decoded art (after HomeArt_forget) may reuse the old pointer
static Uint32 artStamp(Uint32 h, HomeArtState st, SDL_Surface* pic, unsigned gen) {
	if (st == HOMEART_LOADING)
		stamp_waiting = true;
	h = View_fnv(h, &st, sizeof(st));
	h = View_fnv(h, &gen, sizeof(gen));
	return View_fnv(h, &pic, sizeof(pic));
}
// What a settled card's stamp is kept against: Home's own changes (rebuild, relayout, a show), a picture loaded or
// forgotten, the wall-clock minute (the relative "Today" / "3 days ago", a wake from sleep), Layouts > Home > INFO and
// the theme's accent. Cheap (no lock), so cachedCard skips cardStamp's lookups (HomeArt's mutex and slot compares,
// GameInfo's, the names) for every visible card every frame.
static Uint32 stampEpoch(void) {
	Uint32 e = 2166136261u;
	e = View_fnv(e, &card_epoch, sizeof(card_epoch));
	unsigned art = HomeArt_changes();
	e = View_fnv(e, &art, sizeof(art));
	long long minute = (long long)time(NULL) / 60;
	e = View_fnv(e, &minute, sizeof(minute));
	bool info[2] = {CFG_getInfoAch(INFO_PAGE_HOME), CFG_getInfoTime(INFO_PAGE_HOME)};
	e = View_fnv(e, info, sizeof(info));
	SDL_Color bg = cardBg(true), ink = cardInk(true);
	e = View_fnv(e, &bg, sizeof(bg));
	return View_fnv(e, &ink, sizeof(ink));
}

// A stamp of the data a card's composition reads (the same lookups compose does, all cached and cheap). The cache
// outlives rebuilds (and so Home visits), so this must cover every input compose reads beyond the slot's key (kind, ref,
// w, h, homeScale(), look).
static Uint32 cardStamp(CardKind kind, int ref, int w, int h, int look) {
	Uint32 hs = 2166136261u;
	SDL_Surface* pic = NULL;
	// the accent, where a look draws in it: This month's lit days, a title card's lit ink (Pick a game's picture stamps
	// its own); the game levels never use it
	if ((look & ~CARD_LOOK_GREY) && (kind == CARD_MONTH || kind == CARD_TITLE)) {
		SDL_Color bg = cardBg(true), ink = cardInk(true);
		hs = View_fnv(hs, &bg, sizeof(bg));
		hs = View_fnv(hs, &ink, sizeof(ink));
	}
	switch (kind) {
	case CARD_CONTINUE: {
		HomeArtState as = HomeArt_continue(cont->path, cont_preview[0] ? cont_preview : NULL, w, h, 0, &pic);
		hs = artStamp(hs, as, pic, HomeArt_lastGen()); // right after the lookup it describes
		hs = fnvStr(hs, cont->path);
		hs = fnvStr(hs, cont_preview);
		hs = fnvStr(hs, View_displayName(cont));
		break;
	}
	case CARD_PICK: {
		Uint32 rgb = accentRgb(); // its picture is in the accent
		hs = View_fnv(hs, &rgb, sizeof(rgb));
		break;
	}
	case CARD_GAME:
	case CARD_SHELF: {
		Entry* e = kind == CARD_GAME ? games[ref] : shelf_games[ref];
		HomeArtTile art = gridArtKind();
		HomeArtState as = HomeArt_tile(e->path, art, w, h, &pic);
		hs = artStamp(hs, as, pic, HomeArt_lastGen()); // right after the lookup it describes
		hs = View_fnv(hs, &art, sizeof(art));
		hs = fnvStr(hs, e->path);
		hs = fnvStr(hs, View_displayName(e));
		break;
	}
	case CARD_TOOL:
		hs = fnvStr(hs, listEntry(ref)->path); // cachedCard draws no card without one
		hs = fnvStr(hs, toolIcon(listEntry(ref)));
		break;
	case CARD_ENTRY: {
		Entry* e = listEntry(ref); // cachedCard draws no card without one
		HomeArtTile art = listArtKind();
		HomeArtState as = HomeArt_tile(e->path, art, w, h, &pic);
		hs = artStamp(hs, as, pic, HomeArt_lastGen()); // right after the lookup it describes
		hs = View_fnv(hs, &art, sizeof(art));
		hs = fnvStr(hs, e->path);
		char name[256];
		hs = fnvStr(hs, GameList_entryName(e, name, sizeof(name))); // its title card's
		break;
	}
	case CARD_MONTH:
	case CARD_MOST: {
		HomeStats st;
		currentStats(&st);
		int v[6] = {st.ready, st.today, st.total, st.unlocks, CFG_getRAEnable() && CFG_getRAAuthenticated(),
					carousel()}; // the text's units (cardSizeFont)
		hs = View_fnv(hs, v, sizeof(v));
		if (kind == CARD_MONTH) {
			hs = View_fnv(hs, st.days, sizeof(st.days));
			hs = View_fnv(hs, &st.window_start, sizeof(st.window_start));
			break;
		}
		bool known = st.ready && st.ntop > 0;
		hs = fnvStr(hs, known ? st.top[0].path : "");
		hs = fnvStr(hs, known ? st.top[0].title : "");
		int secs = known ? st.top[0].seconds : 0;
		hs = View_fnv(hs, &secs, sizeof(secs));
		hs = fnvStr(hs, most_entry ? most_entry->path : "");
		int art_top = (int)(CARD_ART_TOP_DP * pxPerDp() + 0.5f);
		if (most_entry && h > art_top) {
			HomeArtTile art = mostArtKind();
			HomeArtState as = HomeArt_tile(most_entry->path, art, w, h - art_top, &pic);
			hs = artStamp(hs, as, pic, HomeArt_lastGen());
			hs = View_fnv(hs, &art, sizeof(art));
		}
		break;
	}
	case CARD_ALL: {
		int v[3] = {shelf_cands.games, shelf_gen != 0, Content_consoleCount()};
		hs = View_fnv(hs, v, sizeof(v));
		float dp = pxPerDp();
		int art_top = (int)(CARD_ART_TOP_DP * dp + 0.5f), gap = (int)(CARD_CELL_GAP_DP * dp + 0.5f);
		for (int k = 0; k < nmosaic && h > art_top + gap; k++) {
			SDL_Rect r = mosaicCell(w, h, art_top, gap, k);
			HomeArtState as = HomeArt_tile(mosaic[k], HOMEART_TILE_SQUARE, r.w, r.h, &pic);
			hs = artStamp(hs, as, pic, HomeArt_lastGen());
			hs = fnvStr(hs, mosaic[k]);
		}
		break;
	}
	case CARD_WELCOME: {
		int v[2] = {shelf_cands.games, shelf_gen != 0};
		hs = View_fnv(hs, v, sizeof(v));
		break;
	}
	case CARD_TITLE: {
		Entry* e = carEntry(ref);
		hs = fnvStr(hs, e ? e->path : "");
		hs = fnvStr(hs, e ? View_displayName(e) : "");
		break;
	}
	}
	return hs;
}

// A Carousel game with no picture at all (HomeArt couldn't make one): its name as a game list's card shows it, on a
// clear ground (its rounded base leaves the corners clear).
static void composeTitle(SDL_Surface* s, int w, int h, bool lit, int i) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, 0);
	Entry* e = carEntry(i);
	if (!e)
		return;
	float k = w / pxPerDp() / TITLE_TILE_W_DP;
	TileSpec t = {.kind = TILE_TITLE, .name = View_displayName(e), .carousel = true, .drained = true};
	t.scale = k > 1.0f ? 1.0f : k;
	Tiles_draw(s, (SDL_Rect){0, 0, w, h}, &t, lit ? 1.0f : 0.0f);
}

static void composeCardKind(SDL_Surface* s, CardKind kind, int w, int h, int grey_look, int ref) {
	PLAT_freeSurfaceTexture(s); // a Carousel card's sprite texture holds the old look: made again on its next use
	SDL_SetClipRect(s, &(SDL_Rect){0, 0, w, h});
	int look = grey_look & ~CARD_LOOK_GREY;
	switch (kind) {
	case CARD_CONTINUE:
		composeContinue(s, w, h, look);
		break;
	case CARD_PICK:
		composePick(s, w, h, look != 0);
		break;
	case CARD_GAME:
		composeGame(s, w, h, look, games[ref], false);
		break;
	case CARD_SHELF:
		composeGame(s, w, h, look, shelf_games[ref], false);
		break;
	case CARD_ENTRY:
		composeGame(s, w, h, look, listEntry(ref), true);
		break;
	case CARD_TOOL:
		composeTool(s, w, h, look != 0, listEntry(ref));
		break;
	case CARD_MONTH:
		composeMonth(s, w, h, look != 0);
		break;
	case CARD_MOST:
		composeMost(s, w, h, look);
		break;
	case CARD_ALL:
		composeAll(s, w, h, look);
		break;
	case CARD_WELCOME:
		composeWelcome(s, w, h);
		break;
	case CARD_TITLE:
		composeTitle(s, w, h, look != 0, ref);
		break;
	}
	if (kind != CARD_TITLE) // a title card has a game card's own
		GridDraw_finish(s, w, h, cardRadius(kind));
	if (grey_look & CARD_LOOK_GREY) // the whole card in greyscale, its text and This month's accent included
		HomeArt_drain(s->pixels, w, h, s->pitch / 4, HOMEGRID_ART_COLOUR);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
}

// The game a card shows, hashed (0 for Pick a game).
static Uint32 cardIdent(CardKind kind, int ref) {
	const char* path = NULL;
	if (kind == CARD_CONTINUE)
		path = cont ? cont->path : NULL;
	else if (kind == CARD_GAME)
		path = games[ref]->path;
	else if (kind == CARD_TITLE)
		path = carEntry(ref) ? carEntry(ref)->path : NULL;
	else if (kind == CARD_SHELF)
		path = shelf_games[ref]->path;
	else if (listCard(kind))
		path = listEntry(ref) ? listEntry(ref)->path : NULL;
	else if (kind == CARD_MOST)
		path = most_entry ? most_entry->path : NULL;
	return path ? fnvStr(2166136261u, path) : 0;
}

// The card's cached surface for this look, recomposed only when its key changed. A settled card's stamp is kept while
// stampEpoch() holds; one still waiting on a lookup is stamped again each frame until it settles. A settled look of the
// same game is held while a lookup comes back again (its picture evicted while the card kept its stamp, a fetched
// picture after HomeArt_forget, its info evicted from GameInfo's cache), so it never flashes to its loading look.
SDL_Surface* cachedCard(CardKind kind, int ref, int w, int h, int look) {
	if (kind == CARD_PICK || kind == CARD_MONTH || kind == CARD_MOST || kind == CARD_ALL || kind == CARD_WELCOME)
		ref = -1;
	bool list = listCard(kind);
	if (list && !listEntry(ref))
		return NULL;
	Uint32 epoch = stampEpoch();
	CardSlot *free_slot = NULL, *lru = NULL; // a free slot, and the least recently used card of this card's share
	int used = 0;							 // the cards of this card's share
	for (int i = 0; i < CARD_CACHE_MAX; i++) {
		CardSlot* c = &card_cache[i];
		if (!c->used) {
			if (!free_slot)
				free_slot = c;
			continue;
		}
		bool mine = listCard(c->kind) == list;
		used += mine;
		if (c->kind == kind && c->ref == ref && c->w == w && c->h == h && c->scale == homeScale() && c->look == look) {
			// a list's entry ref may name another game since (another list, a rename): its game is looked at again
			if (!c->settled || c->epoch != epoch || (list && c->ident != cardIdent(kind, ref))) {
				stamp_waiting = false;
				Uint32 stamp = cardStamp(kind, ref, w, h, look);
				bool waiting = stamp_waiting;
				Uint32 ident = cardIdent(kind, ref);
				bool hold = waiting && c->full && c->ident == ident;
				if (c->stamp != stamp && !hold) { // same card, new content: recompose in place
					c->stamp = stamp;
					c->full = !waiting;
					composeCardKind(c->surf, kind, w, h, look, ref);
				}
				c->settled = !waiting;
				c->epoch = epoch;
				c->ident = ident;
			}
			c->lru = ++card_lru;
			return c->surf;
		}
		if (mine && (!lru || c->lru < lru->lru))
			lru = c;
	}
	// a free slot while the share is under its limit, else the share's least recently used card (the shares add up to
	// the cache, so a share under its limit always finds a free slot)
	CardSlot* victim = free_slot && used < cardCacheLimit(list) ? free_slot : lru;
	if (!victim)
		return NULL;
	if (victim->surf && (victim->surf->w != w || victim->surf->h != h)) {
		GFX_freeSurfaceAndTexture(victim->surf);
		victim->surf = NULL;
	}
	if (!victim->surf)
		victim->surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!victim->surf) {
		victim->used = false;
		return NULL;
	}
	SDL_Surface* surf = victim->surf;
	stamp_waiting = false;
	Uint32 stamp = cardStamp(kind, ref, w, h, look);
	*victim = (CardSlot){.used = true, .kind = kind, .ref = ref, .w = w, .h = h, .scale = homeScale(), .look = look, .stamp = stamp, .epoch = epoch, .settled = !stamp_waiting, .full = !stamp_waiting, .ident = cardIdent(kind, ref), .lru = ++card_lru, .surf = surf};
	composeCardKind(surf, kind, w, h, look, ref);
	return surf;
}
