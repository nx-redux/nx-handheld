// The Carousel's shared drawing: line heights measured in the UI font, the caption composed once per look into a
// small cache (composing one is several ms on the Brick, so a frame mostly finds it made), the side edge fades as one
// cached gradient each, a sprite frame's upload cap, a game card's ink edge, the 1-px fade strips and the black texture
// every Carousel's sprites stretch, a row's slide and the lit and glide eases that run beside it.

#include "carousel_draw.h"

#include "api.h"
#include "carousel_picture.h"
#include "carousel_place.h"
#include "defines.h"
#include "infoband.h" // InfoBand_blitShadowed
#include "menuart.h"
#include "stack_model.h" // STACK_CAPTION_NAME_LINES
#include "tiles.h"
#include "ui_accent.h"
#include "ui_ease.h"
#include "ui_fade.h"
#include "ui_font.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define GLYPH_ACH "menu_icon_achievements.png" // before the achievement count
#define GLYPH_TIME "menu_icon_gametime.png"	   // before the play time
#define GLYPH_DP 12.0f						   // a row's glyph: this, or the line's height if that is less
#define GLYPH_GAP_DP 6.0f					   // between the glyph and its text
#define SHADOW_ALPHA 153					   // a text shadow: the ground's black at 60 %
#define LINE_MAX 1024						   // a row's text: its lines joined
#define CAPTION_SLOTS 4						   // the selection's and its two neighbours' (made ahead), and one going out
#define CAPTION_KEY 2048

float CarDraw_lineH(float size_dp, bool bold) {
	TTF_Font* f = UIFont_getPx(View_dpPx(size_dp), bold);
	return f ? TTF_FontHeight(f) / pxPerDp() : 0;
}

///////////////////////////////////////
// The caption

static int rowCount(const CarCaptionSpec* c) {
	return c->rows ? c->rows->n : 0;
}

// The glyph before a row: its first line's (the trophy before the achievement count, the clock before the play time).
const char* CarDraw_rowGlyph(const CarRow* r) {
	if (r->n <= 0)
		return NULL;
	return r->line[0].kind == CARLINE_ACH ? GLYPH_ACH : r->line[0].kind == CARLINE_TIME ? GLYPH_TIME
																						: NULL;
}

static int nameAnchor(const CarCaptionSpec* c) {
	return c->align == CAR_ALIGN_START ? 0 : c->align == CAR_ALIGN_END ? c->w
																	   : c->w / 2;
}

static int nameAlign(const CarCaptionSpec* c) {
	return c->align == CAR_ALIGN_START ? -1 : c->align == CAR_ALIGN_END ? 1
																		: 0;
}

// The name's lines as it wraps in the column (at most name_lines); 0 without a name.
static int nameLines(const CarCaptionSpec* c) {
	if (!View_hasText(c->name) || c->w <= 0)
		return 0;
	TTF_Font* f = UIFont_getPx(View_dpPx(c->name_dp), true);
	int fh = f ? TTF_FontHeight(f) : 0;
	if (fh <= 0)
		return 0;
	SDL_Color any = {0, 0, 0, 255};
	return Tiles_textBlockColor(NULL, f, c->name, nameAnchor(c), nameAlign(c), 0, c->w, c->name_lines, any, false) / fh;
}

// Split a multi-segment info row (e.g. genre + release) into two clean lines when the joined form overflows
// avail_w, dropping the " · " joiner between line 1 and line 2. Returns 1 if it fits on one line, 2 if split.
static int splitRowLines(TTF_Font* fi, const CarRow* row, int avail_w, char* line1, size_t s1, char* line2, size_t s2) {
	char joined[LINE_MAX];
	CarCap_rowText(row, joined, sizeof(joined));
	int tw = 0;
	if (fi && View_hasText(joined))
		GFX_measureText(fi, joined, &tw, NULL);
	if (row->n < 2 || tw <= avail_w) {
		if (line1)
			snprintf(line1, s1, "%s", joined);
		if (line2 && s2 > 0)
			line2[0] = '\0';
		return 1;
	}
	// Line 1: first segment (e.g. genre); Line 2: remaining segments joined by " · " (e.g. year · publisher)
	if (line1)
		snprintf(line1, s1, "%s", row->line[0].text);
	if (line2 && s2 > 0) {
		CarRow rest = {.n = 0};
		for (int i = 1; i < row->n && rest.n < CARCAP_MAX_LINES; i++)
			rest.line[rest.n++] = row->line[i];
		CarCap_rowText(&rest, line2, s2);
	}
	return 2;
}

// Measure a single info row's wrapped line count (1..max_lines).
static int measureInfoRow(const CarCaptionSpec* c, TTF_Font* fi, const CarRow* row, int max_lines) {
	if (max_lines <= 1 || !fi || c->w <= 0)
		return 1;
	int lh = TTF_FontHeight(fi);
	if (lh <= 0)
		return 1;
	char text[LINE_MAX];
	CarCap_rowText(row, text, sizeof(text));
	if (!View_hasText(text))
		return 1;
	const char* glyph = CarDraw_rowGlyph(row);
	int icon_room = CarDraw_glyph(NULL, glyph, 0, 0, lh, COLOR_GRAY, false);
	int avail_w = (icon_room > 0 && c->align == CAR_ALIGN_START) ? c->w - icon_room : c->w;
	if (avail_w <= 0)
		return 1;
	if (row->n >= 2)
		return splitRowLines(fi, row, avail_w, NULL, 0, NULL, 0);
	int h = Tiles_textBlockColor(NULL, fi, text, 0, -1, 0, avail_w, max_lines, COLOR_GRAY, false);
	int lines = h / lh;
	return lines < 1 ? 1 : (lines > max_lines ? max_lines : lines);
}

static int captionHeightPx(bool over, int nl, int nr, const int* rl, int name_lh, int row_h, int gap) {
	int parts = (over ? 1 : 0) + (nl > 0 ? 1 : 0) + nr;
	int info_lines = 0;
	for (int r = 0; r < nr; r++)
		info_lines += rl[r];
	return (over ? row_h : 0) + nl * name_lh + info_lines * row_h + (parts > 1 ? (parts - 1) * gap : 0);
}

// Compute actual name lines and per-row info lines, trimming extra wrap lines if max_h is set and tight.
static int fitCaptionPx(const CarCaptionSpec* c, int* out_nl, int out_rl[CARCAP_MAX_ROWS], int* out_row_h) {
	int gap = View_dpPx(CAR_ROW_GAP);
	bool over = View_hasText(c->over) || c->over_room;
	int nl = nameLines(c);
	TTF_Font* fn = UIFont_getPx(View_dpPx(c->name_dp), true);
	int name_lh = fn ? TTF_FontHeight(fn) : 0;
	TTF_Font* fi = UIFont_getPx(View_dpPx(c->info_dp), false);
	int row_h = fi ? TTF_FontHeight(fi) : 0;
	if (out_row_h)
		*out_row_h = row_h;
	int nr = rowCount(c);
	int max_info = c->info_lines > 1 ? c->info_lines : 1;
	for (int r = 0; r < nr; r++)
		out_rl[r] = measureInfoRow(c, fi, &c->rows->row[r], max_info);

	int h = captionHeightPx(over, nl, nr, out_rl, name_lh, row_h, gap);
	if (c->max_h > 0 && h > c->max_h) {
		while (nl > 2 && h > c->max_h) {
			nl--;
			h = captionHeightPx(over, nl, nr, out_rl, name_lh, row_h, gap);
		}
		for (int r = nr - 1; r >= 0 && h > c->max_h; r--) {
			while (out_rl[r] > 1 && h > c->max_h) {
				out_rl[r]--;
				h = captionHeightPx(over, nl, nr, out_rl, name_lh, row_h, gap);
			}
		}
		while (nl > 1 && h > c->max_h) {
			nl--;
			h = captionHeightPx(over, nl, nr, out_rl, name_lh, row_h, gap);
		}
	}
	if (out_nl)
		*out_nl = nl;
	return h;
}

float CarDraw_captionH(const CarCaptionSpec* c) {
	int rl[CARCAP_MAX_ROWS];
	return fitCaptionPx(c, NULL, rl, NULL) / pxPerDp();
}

// text cut with "..." to max_w (GFX_truncateText's, as every cut list text); empty when nothing fits
static void ellipsize(TTF_Font* f, const char* in, char* out, size_t size, int max_w) {
	out[0] = '\0';
	if (!f || max_w <= 0 || !View_hasText(in))
		return;
	int w = 0;
	GFX_measureText(f, in, &w, NULL);
	if (w <= max_w) {
		snprintf(out, size, "%s", in);
		return;
	}
	char cut[LINE_MAX + 8];
	if (GFX_truncateText(f, in, cut, sizeof(cut), max_w, 0) <= max_w && strcmp(cut, "...") != 0)
		snprintf(out, size, "%s", cut);
}

// s's colour mod set to c while it is blitted at (x, y), with the shadow when asked; s (a shared cached icon) left
// with its own mods.
static void blitTinted(SDL_Surface* s, SDL_Surface* dst, int x, int y, SDL_Color c, bool shadow) {
	Uint8 r, g, b;
	SDL_GetSurfaceColorMod(s, &r, &g, &b);
	SDL_SetSurfaceColorMod(s, c.r, c.g, c.b);
	InfoBand_blitShadowed(s, dst, x, y, shadow ? SHADOW_ALPHA : 0);
	SDL_SetSurfaceColorMod(s, r, g, b);
}

int CarDraw_glyph(SDL_Surface* dst, const char* glyph, int x, int y, int lh, SDL_Color c, bool shadow) {
	if (!View_hasText(glyph))
		return 0;
	int size = View_dpPx(GLYPH_DP) < lh ? View_dpPx(GLYPH_DP) : lh;
	SDL_Surface* icon = MenuArt_get(glyph, size, size);
	if (!icon)
		return 0;
	if (dst)
		blitTinted(icon, dst, x, y + (lh - icon->h) / 2, c, shadow);
	return icon->w + View_dpPx(GLYPH_GAP_DP);
}

// One line of text in c, ellipsized to the column, its top at y and aligned as the caption; the glyph before it
// when asked.
static void drawLine(SDL_Surface* dst, const CarCaptionSpec* c, TTF_Font* f, const char* text, const char* glyph,
					 SDL_Color col, int y) {
	if (!f || !View_hasText(text))
		return;
	int lh = TTF_FontHeight(f);
	int icon_room = CarDraw_glyph(NULL, glyph, 0, 0, lh, col, false);
	char cut[LINE_MAX];
	ellipsize(f, text, cut, sizeof(cut), c->w - icon_room);
	if (!cut[0])
		return;
	int tw = 0;
	GFX_measureText(f, cut, &tw, NULL);
	int total = icon_room + tw;
	int x = c->align == CAR_ALIGN_START ? 0 : c->align == CAR_ALIGN_END ? c->w - total
																		: (c->w - total) / 2;
	if (icon_room > 0)
		x += CarDraw_glyph(dst, glyph, x, y, lh, col, c->shadow);
	SDL_Surface* s = GFX_renderText(f, cut, col);
	if (!s)
		return;
	InfoBand_blitShadowed(s, dst, x, y + (lh - s->h) / 2, c->shadow ? SHADOW_ALPHA : 0);
	SDL_FreeSurface(s);
}

static void drawRow(SDL_Surface* dst, const CarCaptionSpec* c, TTF_Font* f, const CarRow* row, const char* glyph,
					SDL_Color col, int y, int max_lines) {
	if (!f || !row || row->n <= 0)
		return;
	char text[LINE_MAX];
	CarCap_rowText(row, text, sizeof(text));
	if (!View_hasText(text))
		return;
	if (max_lines <= 1) {
		drawLine(dst, c, f, text, glyph, col, y);
		return;
	}
	int lh = TTF_FontHeight(f);
	int icon_room = CarDraw_glyph(NULL, glyph, 0, 0, lh, col, false);
	int avail_w = (icon_room > 0 && c->align == CAR_ALIGN_START) ? c->w - icon_room : c->w;
	if (row->n >= 2) {
		char l1[LINE_MAX], l2[LINE_MAX];
		int n = splitRowLines(f, row, avail_w, l1, sizeof(l1), l2, sizeof(l2));
		if (n == 1) {
			drawLine(dst, c, f, l1, glyph, col, y);
		} else {
			drawLine(dst, c, f, l1, glyph, col, y);
			drawLine(dst, c, f, l2, NULL, col, y + lh);
		}
		return;
	}
	if (icon_room > 0 && c->align == CAR_ALIGN_START) {
		CarDraw_glyph(dst, glyph, 0, y, lh, col, c->shadow);
		Tiles_textBlockColor(dst, f, text, icon_room, -1, y, avail_w, max_lines, col, c->shadow);
	} else {
		Tiles_textBlockColor(dst, f, text, nameAnchor(c), nameAlign(c), y, c->w, max_lines, col, c->shadow);
	}
}

typedef struct {
	char key[CAPTION_KEY];
	Uint32 hash;	// of the key
	Uint32 look;	// of the key up to its rows: the same game in the same look
	SDL_Surface* s; // NULL: a remembered empty or failed one
	int content_h;
	unsigned stamp;
	bool used;
} CaptionSlot;
static CaptionSlot slots[CAPTION_SLOTS];
static unsigned slot_clock = 0;

// c's key, and its look's: every field but the rows (the play time or trophies that land later), and the accent. The
// path is in the look, so a kept caption stands in only for the same game, never another of the same display name
// (the same title in two folders, a rename alias) with its own play time or trophies.
static void keyOf(const CarCaptionSpec* c, char* key, size_t size, Uint32* look) {
	SDL_Color ac = UI_accent();
	int n = snprintf(key, size, "%d|%d|%d|%d|%d|%d|%d|%.3f|%.3f|%.4f|%02x%02x%02x|%08x|%s\x1f%s\x1f", c->w,
					 c->name_lines, c->info_lines, c->max_h, (int)c->align, c->shadow, c->over_room, c->name_dp,
					 c->info_dp, pxPerDp(), ac.r, ac.g, ac.b, (unsigned)View_fnvStr(2166136261u, c->path ? c->path : ""),
					 c->over ? c->over : "", c->name ? c->name : "");
	*look = View_fnvStr(2166136261u, key);
	for (int r = 0; r < rowCount(c) && n > 0 && (size_t)n < size; r++) {
		char text[LINE_MAX];
		CarCap_rowText(&c->rows->row[r], text, sizeof(text));
		const char* glyph = CarDraw_rowGlyph(&c->rows->row[r]);
		n += snprintf(key + n, size - n, "%s:%s\x1f", glyph ? glyph : "", text);
	}
}

static CaptionSlot* findSlot(const char* key, Uint32 hash) {
	for (int i = 0; i < CAPTION_SLOTS; i++) {
		CaptionSlot* sl = &slots[i];
		if (sl->used && sl->hash == hash && strcmp(sl->key, key) == 0) {
			sl->stamp = ++slot_clock;
			return sl;
		}
	}
	return NULL;
}

static SDL_Surface* compose(const CarCaptionSpec* c, int* content_h) {
	*content_h = 0;
	int gap = View_dpPx(CAR_ROW_GAP);
	bool over_text = View_hasText(c->over), over = over_text || c->over_room;
	int lines = 0, row_h = 0;
	int rl[CARCAP_MAX_ROWS];
	int h = fitCaptionPx(c, &lines, rl, &row_h);
	if (c->w <= 0 || h <= 0)
		return NULL;
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, c->w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_FillRect(s, NULL, 0);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	*content_h = h;
	int y = 0;
	if (over) { // its room is an info row's: the bold face keeps the regular one's height
		if (over_text)
			drawLine(s, c, UIFont_getPx(View_dpPx(c->info_dp), true), c->over, NULL, COLOR_GRAY, y);
		y += row_h + gap;
	}
	if (lines > 0) {
		TTF_Font* fn = UIFont_getPx(View_dpPx(c->name_dp), true);
		y += Tiles_textBlockColor(s, fn, c->name, nameAnchor(c), nameAlign(c), y, c->w, lines, UI_accent(), c->shadow) +
			 gap;
	}
	TTF_Font* fi = UIFont_getPx(View_dpPx(c->info_dp), false);
	for (int r = 0; r < rowCount(c); r++) {
		drawRow(s, c, fi, &c->rows->row[r], CarDraw_rowGlyph(&c->rows->row[r]), COLOR_GRAY, y, rl[r]);
		y += rl[r] * row_h + gap;
	}
	return s;
}

static SDL_Surface* CarDraw_caption(const CarCaptionSpec* c, int* content_h) {
	char key[CAPTION_KEY];
	Uint32 look;
	keyOf(c, key, sizeof(key), &look);
	Uint32 hash = View_fnvStr(2166136261u, key);
	CaptionSlot* hit = findSlot(key, hash);
	if (hit) {
		*content_h = hit->content_h;
		return hit->s;
	}
	CaptionSlot* victim = &slots[0];
	for (int i = 0; i < CAPTION_SLOTS; i++) {
		CaptionSlot* sl = &slots[i];
		if (!victim->used)
			continue; // an empty slot found first stays the pick
		if (!sl->used || sl->stamp < victim->stamp)
			victim = sl;
	}
	GFX_freeSurfaceAndTexture(victim->s);
	snprintf(victim->key, sizeof(victim->key), "%s", key);
	victim->hash = hash;
	victim->look = look;
	victim->used = true;
	victim->stamp = ++slot_clock;
	victim->s = compose(c, &victim->content_h);
	*content_h = victim->content_h;
	return victim->s;
}

static bool CarDraw_captionKept(const CarCaptionSpec* c, SDL_Surface** out, int* content_h, Uint32* look) {
	char key[CAPTION_KEY];
	keyOf(c, key, sizeof(key), look);
	*out = NULL;
	*content_h = 0;
	CaptionSlot* hit = findSlot(key, View_fnvStr(2166136261u, key));
	if (hit) {
		*out = hit->s;
		*content_h = hit->content_h;
		return true;
	}
	// else a kept one of c's look stands in, the newest: its rows nearest c's (a play time or trophies that landed
	// since an older one was made)
	CaptionSlot* kept = NULL;
	for (int i = 0; i < CAPTION_SLOTS; i++) {
		CaptionSlot* sl = &slots[i];
		if (sl->used && sl->s && sl->look == *look && (!kept || sl->stamp > kept->stamp))
			kept = sl;
	}
	if (kept) {
		kept->stamp = ++slot_clock;
		*out = kept->s;
		*content_h = kept->content_h;
	}
	return false;
}

SDL_Surface* CarDraw_captionOrStandIn(const CarCaptionSpec* c, int* content_h, bool sprites, CarCaptionWait* w) {
	SDL_Surface* s = NULL;
	Uint32 look;
	if (!sprites) {
		w->refresh = false;
		return CarDraw_caption(c, content_h);
	}
	if (CarDraw_captionKept(c, &s, content_h, &look)) {
		w->refresh = false;
		return s;
	}
	// another game (or look) since the older one first stood in starts its own wait
	bool waited = w->refresh && w->look == look && SDL_GetTicks() - w->at > CAR_CAPTION_STALE_MS;
	if (s && !waited) {
		if (!w->refresh || w->look != look) {
			w->at = SDL_GetTicks();
			w->look = look;
		}
		w->refresh = true;
		return s;
	}
	w->refresh = false; // made in this frame (none to stand in, or it waited past CAR_CAPTION_STALE_MS)
	return CarDraw_caption(c, content_h);
}

void CarDraw_captionRefreshed(CarCaptionWait* w) {
	w->refresh = false;
	w->redraw = true;
}

bool CarDraw_captionOwed(CarCaptionWait* w) {
	bool r = w->redraw;
	w->redraw = false;
	return w->refresh || r;
}

// c's own kept caption, a hit counting as a use (no stand-in looked for); false: none kept.
static bool captionHit(const CarCaptionSpec* c, SDL_Surface** out) {
	char key[CAPTION_KEY];
	Uint32 look;
	keyOf(c, key, sizeof(key), &look);
	CaptionSlot* hit = findSlot(key, View_fnvStr(2166136261u, key));
	*out = hit ? hit->s : NULL;
	return hit != NULL;
}

CarAhead CarDraw_prefetchCaption(const CarCaptionSpec* c, bool sprites, Uint32 deadline, CarWarm* warm) {
	SDL_Surface* s = NULL;
	int h;
	Uint32 look;
	if (!(warm ? CarDraw_captionKept(c, &s, &h, &look) : captionHit(c, &s))) {
		if (!CarJob_fits(deadline, CAR_JOB_CAPTION))
			return CAR_AHEAD_NO_ROOM;
		Uint32 t0 = SDL_GetTicks();
		s = CarDraw_caption(c, &h);
		CarJob_done(CAR_JOB_CAPTION, t0);
	}
	if (!sprites)
		return CAR_AHEAD_DONE;
	if (warm)
		return CarWarm_texture(warm, s, deadline) ? CAR_AHEAD_DONE : CAR_AHEAD_NO_UPLOAD;
	if (!s || s->userdata) // none, or one with its texture: no upload room asked
		return CAR_AHEAD_DONE;
	if (!CarJob_fits(deadline, CAR_JOB_ITEM))
		return CAR_AHEAD_NO_UPLOAD;
	CarWarm_texture(NULL, s, 0);
	return CAR_AHEAD_DONE;
}

// BAR_DP already leaves breathing room below the top bar's text, so a beside caption may run 4 dp past the bottom it
// ends on: that fits a 3-line title + 2-line wrapped details cleanly.
static int besideMaxH(float bottom) {
	return View_dpPx(fmaxf(0.0f, bottom + 4.0f));
}

void CarDraw_besideEndsAt(CarCaptionSpec* out, float bottom) {
	if (bottom > 0.0f)
		out->max_h = besideMaxH(bottom);
}

void CarDraw_gameCaptionTail(CarCaptionSpec* out, const CarRowGeo* c, int screen_w, float beside_left, bool vertical,
							 bool right, int stack_w) {
	if (vertical) {
		out->w = stack_w;
		out->name_lines = STACK_CAPTION_NAME_LINES;
		out->info_lines = 1;
		out->max_h = 0;
		out->align = right ? CAR_ALIGN_END : CAR_ALIGN_START;
		out->shadow = c->cut;
		return;
	}
	bool beside = c->left && !c->lp.under;
	out->w = beside ? screen_w - View_dpPx(NX_EDGE_DP) - View_dpPx(beside_left) : screen_w - 2 * View_dpPx(NX_EDGE_DP);
	if (beside) {
		out->name_lines = c->lp.name_lines > 0 ? (c->lp.name_lines < 3 ? 3 : c->lp.name_lines) : 0;
		out->info_lines = 2;
		out->max_h = besideMaxH(CarLeft_captionBottom(&c->lp));
	} else {
		out->name_lines = 1;
		out->info_lines = 1;
		out->max_h = 0;
	}
	out->align = c->left ? CAR_ALIGN_START : CAR_ALIGN_CENTRE;
}

void CarFrame_begin(CarFrame* f, bool sprites) {
	f->sprites = sprites;
	f->uploads = 0;
	f->waiting = false;
}

bool CarFrame_allow(CarFrame* f, SDL_Surface* s) {
	if (!s || s->userdata)
		return true;
	if (f->selected || f->uploads == 0) {
		f->uploads++;
		return true;
	}
	f->waiting = true;
	return false;
}

///////////////////////////////////////
// The ink edge

static SDL_Surface* ink_edge = NULL;

SDL_Surface* CarDraw_inkEdge(int w, int h) {
	if (ink_edge && (ink_edge->w != w || ink_edge->h != h)) {
		GFX_freeSurfaceAndTexture(ink_edge);
		ink_edge = NULL;
	}
	if (!ink_edge)
		ink_edge = Tiles_inkEdgeOverlay(w, h);
	return ink_edge;
}

///////////////////////////////////////
// The strips and the black pixel

SDL_Texture* CarStrip_texture(CarStrip* c, int len, bool vertical, const Uint8* alpha, Uint32 key) {
	if (len <= 0)
		return NULL;
	if (!c->s || c->len != len || c->key != key || c->vertical != vertical) {
		CarStrip_free(c);
		c->s = SDL_CreateRGBSurfaceWithFormat(0, vertical ? 1 : len, vertical ? len : 1, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!c->s)
			return NULL;
		SDL_SetSurfaceBlendMode(c->s, SDL_BLENDMODE_BLEND);
		for (int i = 0; i < len; i++) {
			Uint32* px = vertical ? (Uint32*)((Uint8*)c->s->pixels + i * c->s->pitch) : (Uint32*)c->s->pixels + i;
			*px = (Uint32)alpha[i] << 24;
		}
		c->len = len;
		c->key = key;
		c->vertical = vertical;
	}
	return PLAT_textureForSurface(c->s);
}

void CarStrip_free(CarStrip* c) {
	GFX_freeSurfaceAndTexture(c->s);
	*c = (CarStrip){0};
}

static SDL_Surface* black_px = NULL;

SDL_Texture* CarDraw_blackTexture(void) {
	if (!black_px) {
		black_px = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!black_px)
			return NULL;
		SDL_FillRect(black_px, NULL, SDL_MapRGBA(black_px->format, 0, 0, 0, 255));
	}
	return PLAT_textureForSurface(black_px);
}

///////////////////////////////////////
// The edge fades
//
// They fade the items into the ground under them: over plain black a black gradient, over the Backdrop picture that
// picture's own pixels at the gradient's alpha (CarPicture_edges), so no band shows over it.

static struct {
	int w;
	Uint8 alpha[256];  // column i from the screen's edge
	CarStrip strip[2]; // left, right: black at those alphas (right: mirrored), stretched down by the GPU
} fade;

// The picture's edges at the gradient's alpha, per side (left, right), for one band of rows: made again when the
// picture's pixels or the band change, and only for a side a fade is drawn on.
typedef struct {
	SDL_Surface* s; // w x h
	unsigned gen;
	int top, h;
	bool valid;
} GroundFade;
static GroundFade ground_fade[2];

static void fadeFree(void) {
	CarStrip_free(&fade.strip[0]);
	CarStrip_free(&fade.strip[1]);
	fade.w = 0;
	for (int i = 0; i < 2; i++)
		GFX_freeSurfaceAndTexture(ground_fade[i].s);
	memset(ground_fade, 0, sizeof(ground_fade));
}

int CarDraw_edgeFadeW(int screen_w) {
	int w = View_dpPx(CAR_EDGE_FADE_DP);
	if (w > screen_w / 2)
		w = screen_w / 2;
	if (w > (int)sizeof(fade.alpha))
		w = (int)sizeof(fade.alpha);
	return w > 0 ? w : 0;
}

static bool fadeFor(int w) {
	if (w <= 0)
		return false;
	if (fade.w == w)
		return true;
	fadeFree();
	fade.w = w;
	// black at the edge, clear inside, on one smoothstep: no line where it starts or ends
	for (int i = 0; i < w; i++)
		fade.alpha[i] = (Uint8)(UI_smoothFadeAlpha(1.0f, w > 1 ? 1.0f - (float)i / (w - 1) : 1.0f) * 255.0f + 0.5f);
	return true;
}

// One side's picture edge columns (edges: CarPicture_edges's, the screen's height) for rows [top, top + h) at the
// gradient's alpha; false when they can't be made. A surface with a texture gets it refreshed.
static bool groundFadeFor(SDL_Surface* edges, unsigned gen, int top, int h, int side) {
	int w = fade.w;
	if (edges->w != 2 * w || top < 0 || top + h > edges->h)
		return false;
	GroundFade* g = &ground_fade[side];
	if (g->valid && g->gen == gen && g->top == top && g->h == h)
		return true;
	g->valid = false;
	SDL_Surface* s = g->s;
	if (!s || s->w != w || s->h != h) {
		GFX_freeSurfaceAndTexture(s);
		s = g->s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!s)
			return false;
		SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	}
	for (int y = 0; y < h; y++) {
		const Uint32* src = (const Uint32*)((const Uint8*)edges->pixels + (top + y) * edges->pitch) + side * w;
		Uint32* dst = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		for (int i = 0; i < w; i++)
			dst[i] = (src[i] & 0x00FFFFFFu) | (Uint32)fade.alpha[side == 0 ? i : w - 1 - i] << 24;
	}
	PLAT_textureRefresh(s);
	g->gen = gen;
	g->top = top;
	g->h = h;
	g->valid = true;
	return true;
}

static void CarDraw_edgeFades(SDL_Surface* screen, int top, int h, bool left, bool right, bool sprites) {
	if (!screen)
		return;
	// the band on the screen (the picture's edges are the screen's height)
	if (top < 0)
		h += top, top = 0;
	if (top + h > screen->h)
		h = screen->h - top;
	if (h <= 0 || !(left || right))
		return;
	int w = CarDraw_edgeFadeW(screen->w);
	if (!fadeFor(w))
		return;
	unsigned gen = 0;
	SDL_Surface* edges = CarPicture_edges(top, h, &gen);
	for (int side = 0; side < 2; side++) {
		if (!(side == 0 ? left : right))
			continue;
		SDL_Rect r = {side == 0 ? 0 : screen->w - w, top, w, h};
		if (edges && groundFadeFor(edges, gen, top, h, side)) {
			SDL_Surface* s = ground_fade[side].s;
			SDL_Texture* t = sprites ? PLAT_textureForSurface(s) : NULL;
			if (t) {
				PLAT_spriteAdd(t, NULL, &r, 255, &screen->clip_rect);
				continue;
			}
			if (!sprites) {
				SDL_BlitSurface(s, NULL, screen, &r);
				continue;
			}
		}
		Uint8 cols[256]; // the strip's columns from its left
		for (int i = 0; i < w; i++)
			cols[i] = side == 0 ? fade.alpha[i] : fade.alpha[w - 1 - i];
		SDL_Texture* t = sprites ? CarStrip_texture(&fade.strip[side], w, false, cols, 0) : NULL;
		if (t) {
			PLAT_spriteAdd(t, NULL, &r, 255, &screen->clip_rect);
			continue;
		}
		UI_darkenColumns(screen, r.x, r.y, r.w, r.h, cols);
	}
}
void CarDraw_cardFades(SDL_Surface* screen, const CarRowGeo* c, float box_y, int n, float pos, float shift,
					   bool sprites) {
	if (c->left) {
		int top = View_dpPx(box_y + CarLeft_rowTop(&c->lp)), bottom = View_dpPx(box_y + CarLeft_selBottom(&c->lp));
		CarDraw_edgeFades(screen, top, bottom - top, CarLeft_moreBefore(&c->lp, pos, n), CarLeft_moreAfter(&c->lp, pos, n),
						  sprites);
		return;
	}
	const CarPlace* p = &c->place;
	float side = Car_cardTop(p, 1), far = Car_cardTop(p, CAR_TAPER_STEPS);
	int top = View_dpPx(box_y + fminf(p->sel_top, side) + shift);
	int bottom = View_dpPx(box_y + fmaxf(fmaxf(p->sel_top, side), far) + p->g.h + shift);
	CarDraw_edgeFades(screen, top, bottom - top, true, true, sprites);
}

void CarDraw_cutFades(SDL_Surface* screen, const CarRowGeo* c, float box_y, const float* extent, int n, float pos,
					  float sel_top, bool sprites) {
	if (c->left) {
		int t = View_dpPx(box_y + CarLeft_rowTop(&c->lp)), b = View_dpPx(box_y + CarLeft_selBottom(&c->lp));
		CarDraw_edgeFades(screen, t, b - t, CarLeft_cutOutMoreBefore(&c->lp, pos, extent, n),
						  CarLeft_cutOutMoreAfter(&c->lp, pos, extent, n), sprites);
		return;
	}
	const CutRow* r = &c->slot;
	float side = Car_sideTop(sel_top, r->row_h, Car_sideScale(&r->g, 1));
	float far = Car_sideTop(sel_top, r->row_h, Car_sideScale(&r->g, CAR_TAPER_STEPS));
	int t = View_dpPx(box_y + fminf(sel_top, side));
	int b = View_dpPx(box_y + fmaxf(fmaxf(sel_top, side), far) + r->row_h);
	CarDraw_edgeFades(screen, t, b - t, true, true, sprites);
}

///////////////////////////////////////
// The eases

static float litEase(float t) {
	return UI_cubicBezier(0.0f, 0.0f, 0.58f, 1.0f, t);
}

// The time t at which litEase reaches v (it only rises): by halving.
static float litEaseAt(float v) {
	float lo = 0.0f, hi = 1.0f;
	for (int i = 0; i < 20; i++) {
		float mid = (lo + hi) / 2;
		if (litEase(mid) < v)
			lo = mid;
		else
			hi = mid;
	}
	return (lo + hi) / 2;
}

void CarLit_select(CarLit* l, int sel, bool snap) {
	if (snap) {
		l->from = l->to = sel;
		l->tw.active = false;
		return;
	}
	if (sel == l->to)
		return;
	float arriving = l->tw.active ? litEase(tweenProgress(&l->tw, CAR_LIT_MS)) : 1.0f;
	l->from = l->to;
	l->to = sel;
	tweenStart(&l->tw);
	// the card leaving goes out from as lit as it had become (a step before its ease ended): the ease starts that far
	// along, so the one arriving starts as lit as the one before it had gone out to
	if (l->tw.active && arriving < 1.0f)
		l->tw.start -= (Uint32)(litEaseAt(1.0f - arriving) * CAR_LIT_MS + 0.5f);
}

float CarLit_of(const CarLit* l, int i) {
	float e = litEase(tweenProgress(&l->tw, CAR_LIT_MS));
	if (i == l->to)
		return e;
	if (i == l->from)
		return 1.0f - e;
	return 0.0f;
}

bool CarLit_animating(CarLit* l) {
	return tweenTick(&l->tw, CAR_LIT_MS);
}

void CarGlide_to(CarGlide* g, float target, bool snap) {
	if (snap) {
		g->from = g->to = target;
		g->tw.active = false;
		return;
	}
	if (fabsf(target - g->to) < 0.01f)
		return;
	g->from = CarGlide_value(g);
	g->to = target;
	tweenStart(&g->tw);
}

float CarGlide_value(const CarGlide* g) {
	if (!g->tw.active)
		return g->to;
	return g->from + (g->to - g->from) * UI_easeStandard(tweenProgress(&g->tw, CAR_GLIDE_MS));
}

void CarSlide_to(CarSlide* s, float sel, bool snap) {
	if (snap) {
		s->from = s->to = sel;
		s->tw.active = false;
		return;
	}
	s->retargeted = s->tw.active && tweenProgress(&s->tw, s->ms) < 1.0f;
	s->from = CarSlide_pos(s);
	s->to = sel;
	s->ms = CAR_SLIDE_MS;
	s->decel = false;
	tweenStart(&s->tw);
	if (!s->tw.active)
		s->from = s->to;
}

void CarSlide_settle(CarSlide* s, float from, float to, Uint32 ms) {
	s->from = from;
	s->to = to;
	s->ms = ms;
	s->decel = true;
	tweenStart(&s->tw);
	if (!s->tw.active || s->from == s->to)
		s->tw.active = false, s->from = s->to;
}

float CarSlide_pos(const CarSlide* s) {
	if (!s->tw.active)
		return s->to;
	float t = tweenProgress(&s->tw, s->ms);
	float e = s->decel ? UI_easeOutCubic(t) : UI_easeStandard(t);
	return s->from + (s->to - s->from) * e;
}

bool CarSlide_tick(CarSlide* s) {
	bool on = tweenTick(&s->tw, s->ms);
	if (on && !s->tw.active)
		s->from = s->to;
	return on;
}

bool CarSlide_gate(const CarSlide* s, float share) {
	return !(s->tw.active && !s->retargeted && tweenProgress(&s->tw, s->ms) < share);
}

void CarDraw_quit(void) {
	for (int i = 0; i < CAPTION_SLOTS; i++)
		GFX_freeSurfaceAndTexture(slots[i].s);
	memset(slots, 0, sizeof(slots));
	slot_clock = 0;
	fadeFree();
	GFX_freeSurfaceAndTexture(ink_edge);
	ink_edge = NULL;
	GFX_freeSurfaceAndTexture(black_px);
	black_px = NULL;
}
