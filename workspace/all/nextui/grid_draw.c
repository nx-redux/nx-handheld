// The Grid's card look, ring and blits (grid_draw.h), in software on ARGB8888 surfaces.

#include "grid_draw.h"

#include "defines.h"
#include "home_draw.h"
#include "home_grid.h"
#include "homeart_model.h"
#include "tiles.h"
#include "ui_accent.h"
#include "ui_fade.h"
#include "ui_font.h"
#include "view_common.h"

#include <math.h>

static const SDL_Color C_WHITE = {255, 255, 255, 255};
static const SDL_Color C_BLACK = {0, 0, 0, 255};

// The accent, opaque (the selected look's ground).
static SDL_Color accentOpaque(void) {
	SDL_Color c = UI_accent();
	c.a = 255;
	return c;
}

int GridDraw_radius(bool wide) {
	float dp = wide ? GRIDDRAW_WIDE_RADIUS_DP : GRIDDRAW_RADIUS_DP;
	return (int)(dp * pxPerDp() + 0.5f);
}

void GridDraw_grey(SDL_Surface* s, int x, int y, int w, int h, int level) {
	if (level == HOMEGRID_ART_COLOUR || w <= 0 || h <= 0)
		return;
	HomeArt_drain((unsigned*)((Uint8*)s->pixels + y * s->pitch) + x, w, h, s->pitch / 4, level);
}

void GridDraw_picture(SDL_Surface* s, int w, int h, SDL_Surface* pic, int level) {
	SDL_FillRect(s, &(SDL_Rect){0, 0, w, h}, SDL_MapRGBA(s->format, 0, 0, 0, 255));
	if (!pic)
		return;
	SDL_BlitSurface(pic, NULL, s, &(SDL_Rect){0, 0});
	GridDraw_grey(s, 0, 0, w, h, level);
}

void GridDraw_title(SDL_Surface* s, int w, int h, const char* name, const GridDrawTitle* t) {
	int side = t->side;
	float sp = Tiles_fitWordsSp(name, t->sp_max, t->sp_min, false, w - 2 * side);
	TTF_Font* f = UIFont_get(sp, false);
	if (!f)
		return;
	float lh = NX_SP(sp) * 1.15f;
	int max_lines = (int)floorf(h / lh);
	if (max_lines > 3)
		max_lines = 3;
	if (max_lines < 1)
		max_lines = 1;
	char lines[3][MIN_LINE_MAX];
	int nl = wrapLines(f, name, w - 2 * side, max_lines, lines);
	drawCentredLines(s, f, lines, nl, (int)(lh + 0.5f), C_WHITE, 255, w, 0, h);
}

void GridDraw_finish(SDL_Surface* s, int w, int h, int radius) {
	int t = (int)(GRIDDRAW_EDGE_DP * pxPerDp() + 0.5f);
	strokeRounded(s, 0, 0, w, h, radius, t > 0 ? t : 1, C_WHITE, GRIDDRAW_EDGE_ALPHA);
	maskCorners(s, w, h, radius);
}

void GridDraw_ring(SDL_Surface* dst, SDL_Rect r, int alpha, int radius) {
	float dp = pxPerDp();
	int g = (int)(3.0f * dp + 0.5f), w = (int)((HOMEGRID_RING_OUT_DP - 3.0f) * dp + 0.5f), o = g + w;
	strokeRounded(dst, r.x - o, r.y - o, r.w + 2 * o, r.h + 2 * o, radius + o, w, accentOpaque(), alpha);
	strokeRounded(dst, r.x - g, r.y - g, r.w + 2 * g, r.h + 2 * g, radius + g, g, C_BLACK, alpha);
}

// The screen holds premultiplied colour (what SDL's blend leaves on clear pixels), so src's edges go over it
// premultiplied. Clear source pixels cost a test.
void GridDraw_overPremul(SDL_Surface* src, SDL_Surface* dst, int dx, int dy) {
	if (!src || !dst || src->format->BytesPerPixel != 4 || dst->format->BytesPerPixel != 4)
		return;
	for (int y = 0; y < src->h; y++) {
		int ty = dy + y;
		if (ty < 0 || ty >= dst->h)
			continue;
		const Uint32* s = (const Uint32*)((const Uint8*)src->pixels + y * src->pitch);
		Uint32* d = (Uint32*)((Uint8*)dst->pixels + ty * dst->pitch) + dx;
		int n = src->w < dst->w - dx ? src->w : dst->w - dx;
		for (int x = 0; x < n; x++) {
			Uint32 c = s[x], a = c >> 24;
			if (!a)
				continue;
			if (a == 255) {
				d[x] = c;
				continue;
			}
			Uint32 o = d[x], ia = 255 - a, out = 0;
			for (int sh = 0; sh < 32; sh += 8) {
				Uint32 v = ((c >> sh) & 0xFF) + (((o >> sh) & 0xFF) * ia + 127) / 255;
				out |= (v > 255 ? 255 : v) << sh;
			}
			d[x] = out;
		}
	}
}

// The four corner squares (the only pixels with alpha, see maskCorners) through SDL's blend, the opaque rest through
// UI_blitOpaque (under, if any, in the same pass). The dim reaches the corners through a colour mod, so the clear
// around them stays clear.
void GridDraw_blitOver(SDL_Surface* dst, SDL_Surface* surf, SDL_Surface* under, SDL_Rect r, int alpha, Uint8 dim,
					   int radius) {
	if (!surf || alpha <= 0)
		return;
	if (under && (under->w != surf->w || under->h != surf->h))
		under = NULL;
	if (alpha > 255)
		alpha = 255;
	int w = surf->w, h = surf->h;
	int rad = clampRadius(radius, w, h);
	Uint8 cm = (Uint8)(255 - dim);
	if (rad > 0) {
		if (under) {
			SDL_SetSurfaceColorMod(under, cm, cm, cm);
			for (int j = 0; j < 2; j++)
				for (int i = 0; i < 2; i++) {
					int x = i ? w - rad : 0, y = j ? h - rad : 0;
					SDL_BlitSurface(under, &(SDL_Rect){x, y, rad, rad}, dst, &(SDL_Rect){r.x + x, r.y + y});
				}
			SDL_SetSurfaceColorMod(under, 255, 255, 255);
		}
		SDL_SetSurfaceAlphaMod(surf, (Uint8)alpha);
		SDL_SetSurfaceColorMod(surf, cm, cm, cm);
		int xs[2] = {0, w - rad}, ys[2] = {0, h - rad};
		for (int j = 0; j < 2; j++)
			for (int i = 0; i < 2; i++)
				SDL_BlitSurface(surf, &(SDL_Rect){xs[i], ys[j], rad, rad}, dst, &(SDL_Rect){r.x + xs[i], r.y + ys[j]});
		SDL_SetSurfaceAlphaMod(surf, 255);
		SDL_SetSurfaceColorMod(surf, 255, 255, 255);
	}
	SDL_Rect parts[3] = {{rad, 0, w - 2 * rad, rad},		// top, between the corners
						 {0, rad, w, h - 2 * rad},			// the full-width middle
						 {rad, h - rad, w - 2 * rad, rad}}; // bottom
	for (int i = 0; i < 3; i++) {
		SDL_Rect p = parts[i];
		UI_blitOpaque(surf, under, p.x, p.y, p.w, p.h, dst, r.x + p.x, r.y + p.y, alpha);
		if (dim)
			UI_dimRect(dst, &(SDL_Rect){r.x + p.x, r.y + p.y, p.w, p.h}, dim);
	}
}

void GridDraw_blit(SDL_Surface* dst, SDL_Surface* surf, SDL_Rect r, int alpha, int radius) {
	GridDraw_blitOver(dst, surf, NULL, r, alpha, 0, radius);
}
