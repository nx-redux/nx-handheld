// The Grid's name line (grid_nameline.h): composed in software on a clear ARGB8888 surface, the text in the accent and
// the hint grey, and kept until its key changes (rendering it is several ms on the Brick; a frame only blits it).

#include "grid_nameline.h"

#include "carousel_draw.h" // CarDraw_glyph
#include "defines.h"	   // COLOR_GRAY
#include "home_draw.h"
#include "home_name.h"
#include "ui_font.h"
#include "view_common.h"

static Uint32 keyStr(Uint32 h, const char* s) {
	return View_fnvStr(h, s ? s : "");
}

static Uint32 keyOf(const GridNameSpec* p) {
	Uint32 key = 2166136261u;
	const char* text[] = {p->head, p->tail, p->lead, p->glyph, p->body, p->facts, p->facts_short};
	for (size_t i = 0; i < sizeof(text) / sizeof(text[0]); i++)
		key = keyStr(key, text[i]);
	int v[14] = {p->two_rows, p->head_px, p->body_px, p->row1_h, p->row2_h, p->x, p->room,
				 p->room2, p->w, p->h, p->accent.r, p->accent.g, p->accent.b, p->accent.a};
	return View_fnv(key, v, sizeof(v));
}

// Row 1, the head in the accent cut to what the tail leaves, the tail after it whole; row 2, the lead, then the glyph
// and the body cut to what is left (the glyph only before a body that shows).
static void composeTwoRows(SDL_Surface* s, const GridNameSpec* p) {
	char line[MIN_LINE_MAX];
	bool has_row1 = View_hasText(p->head) || View_hasText(p->tail);
	if (has_row1) {
		TTF_Font* f = UIFont_getPx(p->head_px, false);
		int tail_w = View_hasText(p->tail) ? textW(f, p->tail) : 0;
		ellipsize(f, View_hasText(p->head) ? p->head : "", line, p->room - tail_w);
		drawInLine(s, f, line, p->accent, p->x, 0, p->row1_h);
		if (tail_w > 0)
			drawInLine(s, f, p->tail, COLOR_GRAY, p->x + textW(f, line), 0, p->row1_h);
	}
	TTF_Font* f = UIFont_getPx(p->body_px, false);
	int row2_y = has_row1 ? p->row1_h : 0;
	int r2_room = has_row1 && p->room2 > 0 ? p->room2 : p->room;
	int bx = p->x;
	if (View_hasText(p->lead)) {
		ellipsize(f, p->lead, line, r2_room);
		drawInLine(s, f, line, COLOR_GRAY, bx, row2_y, p->row2_h);
		bx += textW(f, line);
	}
	if (!f)
		return;
	int fh = TTF_FontHeight(f), gy = row2_y + (p->row2_h - fh) / 2;
	int glyph_room = View_hasText(p->glyph) ? CarDraw_glyph(NULL, p->glyph, 0, 0, fh, COLOR_GRAY, false) : 0;
	ellipsize(f, View_hasText(p->body) ? p->body : "", line, p->x + r2_room - bx - glyph_room);
	if (!line[0])
		return;
	if (glyph_room > 0)
		bx += CarDraw_glyph(s, p->glyph, bx, gy, fh, COLOR_GRAY, false);
	drawInLine(s, f, line, COLOR_GRAY, bx, row2_y, p->row2_h);
}

// The head in the accent, then " · " and the facts in grey at the head's size, the head keeping at least half the
// room when both don't fit (HomeName_fit), the facts then whole or the short ones.
static void composeOneRow(SDL_Surface* s, const GridNameSpec* p) {
	TTF_Font* f = UIFont_getPx(p->head_px, false);
	if (!f)
		return;
	char line[MIN_LINE_MAX];
	const char* head = View_hasText(p->head) ? p->head : "";
	const char* facts = View_hasText(p->facts) ? p->facts : "";
	const char* short_facts = View_hasText(p->facts_short) ? p->facts_short : facts;
	int sep_w = textW(f, HOMENAME_SEP);
	HomeNameFit fit = HomeName_fit(textW(f, head), sep_w, facts[0] ? textW(f, facts) : 0,
								   short_facts[0] ? textW(f, short_facts) : 0, p->room);
	ellipsize(f, head, line, fit.name_w);
	drawInLine(s, f, line, p->accent, p->x, 0, p->row1_h);
	int nx = p->x + textW(f, line);
	if (fit.facts_w > 0 && facts[0]) {
		ellipsize(f, fit.whole ? facts : short_facts, line, fit.facts_w);
		if (line[0]) {
			if (nx > p->x) {
				drawInLine(s, f, HOMENAME_SEP, COLOR_GRAY, nx, 0, p->row1_h);
				nx += sep_w;
			}
			drawInLine(s, f, line, COLOR_GRAY, nx, 0, p->row1_h);
		}
	}
}

SDL_Surface* GridName_surface(GridNameCache* c, const GridNameSpec* spec) {
	if (spec->w <= 0 || spec->h <= 0 || spec->room <= 0)
		return NULL;
	Uint32 key = keyOf(spec);
	if (c->s && c->key == key && c->s->w == spec->w && c->s->h == spec->h)
		return c->s;
	if (c->s && (c->s->w != spec->w || c->s->h != spec->h)) {
		SDL_FreeSurface(c->s);
		c->s = NULL;
	}
	if (!c->s)
		c->s = SDL_CreateRGBSurfaceWithFormat(0, spec->w, spec->h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!c->s)
		return NULL;
	SDL_FillRect(c->s, NULL, 0);
	if (spec->two_rows)
		composeTwoRows(c->s, spec);
	else
		composeOneRow(c->s, spec);
	c->key = key;
	return c->s;
}

void GridName_free(GridNameCache* c) {
	if (c->s)
		SDL_FreeSurface(c->s);
	c->s = NULL;
	c->key = 0;
}
