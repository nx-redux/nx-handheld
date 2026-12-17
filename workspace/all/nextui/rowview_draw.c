// The Carousel's blit and sprite primitives, for every row rowview.c draws (the main-menu slots, the game lists' cards
// and cut-outs) and the stacks that share its items: item surfaces, the grey "over" fill, a centred blit (CPU, or a GPU
// sprite in sprite mode), the black texture, and this frame's sprite flags with the per-frame upload cap. Apart from
// the row's layout and input, so how a surface reaches the screen is in one place.

#include "rowview_internal.h"

#include "api.h"
#include "carousel_draw.h"
#include "ui_accent.h"
#include "ui_fade.h"
#include "ui_list.h"

#include <math.h>

///////////////////////////////////////
// Surfaces

SDL_Surface* newSurface(int w, int h, bool white_ground) {
	if (w <= 0 || h <= 0)
		return NULL;
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	// a white ground for white content: its anti-aliased edges keep their white when blended onto this surface
	Uint8 c = white_ground ? 255 : 0;
	SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, c, c, c, 0));
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	return s;
}

// Straight-alpha "over" of a grey level at an alpha onto an ARGB8888 surface's rect.
void overRect(SDL_Surface* s, int x, int y, int w, int h, Uint8 grey, Uint8 alpha) {
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int x1 = x + w > s->w ? s->w : x + w, y1 = y + h > s->h ? s->h : y + h;
	if (x0 >= x1 || y0 >= y1 || alpha == 0)
		return;
	if (SDL_MUSTLOCK(s))
		SDL_LockSurface(s);
	Uint32 sa = alpha;
	for (int yy = y0; yy < y1; yy++) {
		Uint32* row = (Uint32*)((Uint8*)s->pixels + yy * s->pitch);
		for (int xx = x0; xx < x1; xx++) {
			Uint32 d = row[xx];
			Uint32 da = d >> 24;
			Uint32 keep = da * (255 - sa) / 255; // the destination's share
			Uint32 oa = sa + keep;
			if (oa == 0) {
				row[xx] = 0;
				continue;
			}
			Uint32 ch[3] = {(d >> 16) & 0xff, (d >> 8) & 0xff, d & 0xff};
			Uint32 out = oa << 24;
			for (int c = 0; c < 3; c++)
				out |= ((grey * sa + ch[c] * keep) / oa) << (16 - 8 * c);
			row[xx] = out;
		}
	}
	if (SDL_MUSTLOCK(s))
		SDL_UnlockSurface(s);
}

// A stretch target for an item changing size (grown to the largest asked; blend NONE).
SDL_Surface* stretch_scratch = NULL;

static SDL_Surface* stretchScratch(int w, int h) {
	if (stretch_scratch && stretch_scratch->w >= w && stretch_scratch->h >= h)
		return stretch_scratch;
	if (stretch_scratch) {
		if (stretch_scratch->w > w)
			w = stretch_scratch->w;
		if (stretch_scratch->h > h)
			h = stretch_scratch->h;
		GFX_freeSurfaceAndTexture(stretch_scratch);
	}
	stretch_scratch = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (stretch_scratch)
		SDL_SetSurfaceBlendMode(stretch_scratch, SDL_BLENDMODE_NONE);
	return stretch_scratch;
}

// Blit s centred on (cx, cy), scaled by factor (1:1 when it is 1), at alpha a and grey level c, onto an opaque dst
// (every caller's is: the screen's body is the picture or plain black, and the from picture is opaque). At grey 255
// it is UI_blitBlendOpaque (scaled: SDL's fast nearest stretch into a scratch first, no blending); a grey level goes
// through SDL. The surface's mods and blend mode are restored (HomeArt's and the cache's surfaces are shared).
// GPU sprite mode (RowView_beginSprites): the Consoles row's and the game lists' Carousel and Backdrop rows' pictures
// go to the GPU as sprites (PLAT_spriteAdd) instead of being blended into the screen, so a slide neither blends them
// on the CPU nor re-uploads the screen.
bool sprite_mode = false;
bool sprites_used = false;
bool draw_selected = false; // the item RowView_render is drawing is the selection (its crisp logo)
// The main-menu item being drawn: its mark's colour mod (white: as composed), RowView_setMarkLit
SDL_Color mark_tint = {255, 255, 255, 255};
// a Consoles logo or controller was still on the art loader's thread in the last render: redraw until it lands
bool art_waiting = false;

// Pictures given their texture this frame (sprite mode): one a frame at most, past the selection's. An upload costs
// ~3-5 ms on the Brick, and a held D-pad lands several box arts or screenshots from the art thread at once: past the
// first, each shows a frame or two later (art_waiting keeps the redraws).
static int frame_uploads = 0;

void RowView_beginSprites(bool on) {
	sprite_mode = on;
	if (on) {
		sprites_used = true;
		art_waiting = false;
		frame_uploads = 0;
	}
}

bool uploadAllowed(SDL_Surface* s, bool selected) {
	if (CarDraw_uploadAllowed(s, selected, &frame_uploads))
		return true;
	art_waiting = true;
	return false;
}

// A surface built ahead, and in sprite mode its texture too (between frames, not in the frame that first shows it)
void prefetchTexture(SDL_Surface* s, bool sprites) {
	if (s && sprites)
		PLAT_textureForSurface(s);
}

// A 1x1 opaque black surface, its texture stretched by the GPU wherever black goes over (or under) the sprites: a
// card fading into the black ground, B's fade out.
SDL_Surface* black_px = NULL;

SDL_Texture* blackTexture(void) {
	if (!black_px) {
		black_px = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!black_px)
			return NULL;
		SDL_FillRect(black_px, NULL, SDL_MapRGBA(black_px->format, 0, 0, 0, 255));
	}
	return PLAT_textureForSurface(black_px);
}

// A sprite's alpha: a, clamped to 0..255
Uint8 spriteAlpha(int a) {
	return (Uint8)(a <= 0 ? 0 : a > 255 ? 255
										: a);
}

static bool markTinted(void) {
	return mark_tint.r != 255 || mark_tint.g != 255 || mark_tint.b != 255;
}

// s's texture into rect r at alpha a, clipped as the screen is (in mark_tint)
void surfaceSprite(SDL_Surface* screen, SDL_Surface* s, const SDL_Rect* src, SDL_Rect r, int a) {
	if (!s || r.w <= 0 || r.h <= 0)
		return;
	Uint8 sa = spriteAlpha(a);
	SDL_Texture* t = sa ? PLAT_textureForSurface(s) : NULL;
	if (t)
		PLAT_spriteAddTinted(t, src, &r, sa, mark_tint, &screen->clip_rect);
}

void blitCentred(SDL_Surface* dst, SDL_Surface* s, int cx, int cy, float factor, Uint8 a, Uint8 c) {
	if (!s || a == 0 || !(factor > 0.0f))
		return;
	bool exact = fabsf(factor - 1.0f) < SCALE_EPS;
	int w = exact ? s->w : (int)(s->w * factor + 0.5f);
	int h = exact ? s->h : (int)(s->h * factor + 0.5f);
	if (w <= 0 || h <= 0)
		return;
	SDL_Rect r = {cx - w / 2, cy - h / 2, w, h};
	// sprite mode: the GPU draws it, scaled (linear) and blended over the screen, clipped as the screen is (the body
	// under it is black, or a Backdrop game list's picture)
	if (sprite_mode) {
		if (uploadAllowed(s, draw_selected))
			surfaceSprite(dst, s, NULL, r, a);
		return;
	}
	Uint8 oa, orr, og, ob;
	SDL_BlendMode bm;
	SDL_GetSurfaceAlphaMod(s, &oa);
	SDL_GetSurfaceColorMod(s, &orr, &og, &ob);
	SDL_GetSurfaceBlendMode(s, &bm);
	if (c == 255 && !markTinted()) {
		if (exact) {
			UI_blitBlendOpaque(s, NULL, dst, r.x, r.y, a);
			return;
		}
		SDL_Surface* tmp = stretchScratch(w, h);
		if (tmp) {
			SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
			SDL_SetSurfaceAlphaMod(s, 255);
			SDL_SetSurfaceColorMod(s, 255, 255, 255);
			SDL_BlitScaled(s, NULL, tmp, &(SDL_Rect){0, 0, w, h});
			SDL_SetSurfaceAlphaMod(s, oa);
			SDL_SetSurfaceColorMod(s, orr, og, ob);
			SDL_SetSurfaceBlendMode(s, bm);
			UI_blitBlendOpaque(tmp, &(SDL_Rect){0, 0, w, h}, dst, r.x, r.y, a);
			return;
		}
	}
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceAlphaMod(s, a);
	SDL_SetSurfaceColorMod(s, c * mark_tint.r / 255, c * mark_tint.g / 255, c * mark_tint.b / 255);
	if (exact)
		SDL_BlitSurface(s, NULL, dst, &r);
	else
		SDL_BlitScaled(s, NULL, dst, &r);
	SDL_SetSurfaceAlphaMod(s, oa);
	SDL_SetSurfaceColorMod(s, orr, og, ob);
	SDL_SetSurfaceBlendMode(s, bm);
}

// An item drawn from its two rest-size surfaces: 1:1 at a rest size, else the centre one scaled. In sprite mode the
// full surface scaled by the GPU, at rest too (no side copy to make and upload: a Backdrop row's neighbours are at
// half size, where the GPU's linear filter averages as an area scale would).
void drawRested(SDL_Surface* screen, SDL_Surface* (*get)(const RowGeo*, Entry*, TileKind, bool),
				const RowGeo* g, Entry* e, TileKind kind, float s, int cx, int cy, Uint8 a) {
	if (sprite_mode)
		blitCentred(screen, get(g, e, kind, false), cx, cy, s, a, 255);
	else if (fabsf(s - g->sz.scale) < SCALE_EPS)
		blitCentred(screen, get(g, e, kind, true), cx, cy, 1.0f, a, 255);
	else
		blitCentred(screen, get(g, e, kind, false), cx, cy, s, a, 255);
}

// An opaque card surface into dst's rect r at alpha a: 1:1 (UI_blitOpaque: a copy, or the lerp toward
// what's under it), or stretched (nearest, no blending: SDL's fast stretch) straight into dst at full alpha, or via
// the scratch for a partial alpha.
void drawTileSurface(SDL_Surface* dst, SDL_Surface* s, SDL_Rect r, int a) {
	if (!s || a <= 0 || r.w <= 0 || r.h <= 0)
		return;
	if (r.w == s->w && r.h == s->h) {
		UI_blitOpaque(s, NULL, 0, 0, s->w, s->h, dst, r.x, r.y, a);
		return;
	}
	if (a >= 255) {
		SDL_BlitScaled(s, NULL, dst, &r);
		return;
	}
	SDL_Surface* tmp = stretchScratch(r.w, r.h);
	if (!tmp)
		return;
	SDL_BlitScaled(s, NULL, tmp, &(SDL_Rect){0, 0, r.w, r.h});
	UI_blitOpaque(tmp, NULL, 0, 0, r.w, r.h, dst, r.x, r.y, a);
}

// The main-menu Carousel's marks (a console's logo or name, a collection's name, a tool's icon and name) in the ink
// (the list text colour), easing to the Main color as they slide into the selection: d items from the row's position,
// the colour mod for the items drawn next over the marks' base (a logo's baked off-white, TILE_MENU_GREY, else white);
// d < 0 sets it back to as composed (counts are rendered in the ink).
void RowView_setMarkLit(TileKind kind, float d) {
	if (d < 0.0f) {
		mark_tint = (SDL_Color){255, 255, 255, 255};
		return;
	}
	// a game's or a folder's name in the Tools listing stays in the ink, as a plain name does
	bool lights = kind == TILE_LOGO || kind == TILE_TOOL || kind == TILE_COLLECTION;
	float lit = lights && d < 1.0f ? 1.0f - d : 0.0f;
	SDL_Color ink = UI_getListTextColor(false), ac = UI_accent();
	int base = kind == TILE_LOGO ? TILE_MENU_GREY : 255;
	const Uint8 from[3] = {ink.r, ink.g, ink.b}, to[3] = {ac.r, ac.g, ac.b};
	Uint8 ch[3];
	for (int i = 0; i < 3; i++) {
		int c = (int)((from[i] + (to[i] - from[i]) * lit) * 255.0f / base + 0.5f);
		ch[i] = (Uint8)(c > 255 ? 255 : c);
	}
	mark_tint = (SDL_Color){ch[0], ch[1], ch[2], 255};
}

void RowView_blitItem(SDL_Surface* dst, SDL_Surface* s, int cx, int cy, float factor, Uint8 a, bool selected) {
	draw_selected = selected;
	blitCentred(dst, s, cx, cy, factor, a, 255);
	draw_selected = false;
}
