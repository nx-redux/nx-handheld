#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "config.h"
#include "rgba.h"
#include "ui_pill_cap.h"
#include "utils.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SDL_Rect GFX_blitStretch(SDL_Surface* src, SDL_Surface* dst) {
	if (!src || !dst) {
		SDL_Rect none = {0, 0};
		return none;
	}

	SDL_Rect image_rect = {0, 0, dst->w, dst->h};
	SDL_BlitScaled(src, NULL, dst, &image_rect);
	return image_rect;
}

static inline SDL_Rect GFX_scaledRectAspect(SDL_Rect src, SDL_Rect dst) {
	SDL_Rect scaled_rect;

	// Calculate the aspect ratios
	float image_aspect = (float)src.w / (float)src.h;
	float preview_aspect = (float)dst.w / (float)dst.h;

	// Determine scaling factor
	if (image_aspect > preview_aspect) {
		// Image is wider than the preview area
		scaled_rect.w = dst.w;
		scaled_rect.h = (int)(dst.w / image_aspect);
	} else {
		// Image is taller than or equal to the preview area
		scaled_rect.h = dst.h;
		scaled_rect.w = (int)(dst.h * image_aspect);
	}

	// Center the scaled rectangle within preview_rect
	scaled_rect.x = dst.x + (dst.w - scaled_rect.w) / 2;
	scaled_rect.y = dst.y + (dst.h - scaled_rect.h) / 2;

	return scaled_rect;
}

SDL_Rect GFX_blitScaleAspect(SDL_Surface* src, SDL_Surface* dst) {
	if (!src || !dst) {
		SDL_Rect none = {0, 0};
		return none;
	}

	SDL_Rect src_rect = {0, 0, src->w, src->h};
	SDL_Rect dst_rect = {0, 0, dst->w, dst->h};
	SDL_Rect scaled_rect = GFX_scaledRectAspect(src_rect, dst_rect);
	SDL_FillRect(dst, NULL, 0);
	SDL_BlitScaled(src, NULL, dst, &scaled_rect);
	return scaled_rect;
}

static inline SDL_Rect GFX_scaledRectAspectFill(SDL_Rect src, SDL_Rect dst) {
	SDL_Rect scaled_rect;

	// Calculate the aspect ratios
	float image_aspect = (float)src.w / (float)src.h;
	float preview_aspect = (float)dst.w / (float)dst.h;

	// Determine scaling factor
	if (preview_aspect > image_aspect) {
		scaled_rect.w = src.w;
		scaled_rect.h = (int)(src.w / preview_aspect + 0.5f);
	} else {
		scaled_rect.w = (int)(src.h * preview_aspect + 0.5f);
		scaled_rect.h = src.h;
	}

	// Calculate the coordinates of the visible part of the input image
	int offsetX = abs(scaled_rect.w - src.w) / 2;
	int offsetY = abs(scaled_rect.h - src.h) / 2;

	scaled_rect.x = offsetX;
	scaled_rect.y = offsetY;

	return scaled_rect;
}

static SDL_Rect GFX_blitScaleToFill(SDL_Surface* src, SDL_Surface* dst) {
	if (!src || !dst) {
		SDL_Rect none = {0, 0};
		return none;
	}

	SDL_Rect src_rect = {0, 0, src->w, src->h};
	SDL_Rect dst_rect = {0, 0, dst->w, dst->h};
	SDL_Rect scaled_rect = GFX_scaledRectAspectFill(src_rect, dst_rect);
	SDL_BlitScaled(src, &scaled_rect, dst, NULL);

	return dst_rect;
}

SDL_Rect GFX_blitScaled(int scale, SDL_Surface* src, SDL_Surface* dst) {
	switch (scale) {
	case GFX_SCALE_FIT:
		return GFX_blitScaleAspect(src, dst);
		break;
	case GFX_SCALE_FILL:
		return GFX_blitScaleToFill(src, dst);
		break;
	case GFX_SCALE_FULLSCREEN:
	default:
		return GFX_blitStretch(src, dst);
	}
}

///////////////////////////////

// Callers MUST pass a screen-mapped colour (THEME_COLORn, RGB_*) or a literal
// 0xRRGGBB tint here, NEVER a packed THEME_COLORn_255 (that swaps channels).
static uint32_t asset_color_to_rgba(uint32_t asset_color) {
	// Callers pass screen-mapped THEME_COLORn; recover the packed RGBA.
	if (asset_color == THEME_COLOR1)
		return THEME_COLOR1_255;
	if (asset_color == THEME_COLOR2)
		return THEME_COLOR2_255;
	if (asset_color == THEME_COLOR3)
		return THEME_COLOR3_255;
	if (asset_color == THEME_COLOR4)
		return THEME_COLOR4_255;
	if (asset_color == THEME_COLOR5)
		return THEME_COLOR5_255;
	if (asset_color == THEME_COLOR6)
		return THEME_COLOR6_255;
	if (asset_color == THEME_COLOR7)
		return THEME_COLOR7_255;
	// Anything else is either a screen-mapped constant (RGB_BLACK, RGB_DARK_GRAY,
	// ... = 0xAARRGGBB on the ARGB8888 screen) or a literal 0xRRGGBB tint such as
	// the 0xFF453A REC dot in GFX_blitHardwareGroup. Both decode with the
	// screen format; a literal has no alpha byte (reads as 0), so treat 0 as opaque.
	Uint8 r, g, b, a;
	SDL_GetRGBA(asset_color, GFX_getScreen()->format, &r, &g, &b, &a);
	if (a == 0)
		a = 255;
	return RGBA_pack(r, g, b, a);
}

typedef struct {
	Uint8 r, g, b, a;
	SDL_BlendMode blend;
} TintRestore;

static TintRestore tint_begin(SDL_Surface* src, uint32_t rgba) {
	TintRestore keep;
	SDL_GetSurfaceColorMod(src, &keep.r, &keep.g, &keep.b);
	SDL_GetSurfaceAlphaMod(src, &keep.a);
	SDL_GetSurfaceBlendMode(src, &keep.blend);
	SDL_SetSurfaceColorMod(src, RGBA_r(rgba), RGBA_g(rgba), RGBA_b(rgba));
	SDL_SetSurfaceAlphaMod(src, RGBA_a(rgba));
	SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_BLEND);
	return keep;
}

static void tint_end(SDL_Surface* src, TintRestore keep) {
	SDL_SetSurfaceColorMod(src, keep.r, keep.g, keep.b);
	SDL_SetSurfaceAlphaMod(src, keep.a);
	SDL_SetSurfaceBlendMode(src, keep.blend);
}

static void GFX_blitSurfaceColor(SDL_Surface* src, SDL_Rect* src_rect, SDL_Surface* dst, SDL_Rect* dst_rect, uint32_t asset_color) {
	if (asset_color == RGB_WHITE) {
		SDL_BlitSurface(src, src_rect, dst, dst_rect);
		return;
	}
	TintRestore keep = tint_begin(src, asset_color_to_rgba(asset_color));
	SDL_BlitSurface(src, src_rect, dst, dst_rect);
	tint_end(src, keep);
}

static void GFX_blitSurfaceColorScaled(SDL_Surface* src, SDL_Rect* src_rect, SDL_Surface* dst, SDL_Rect* dst_rect, uint32_t asset_color) {
	if (asset_color == RGB_WHITE) {
		SDL_BlitScaled(src, src_rect, dst, dst_rect);
		return;
	}
	TintRestore keep = tint_begin(src, asset_color_to_rgba(asset_color));
	SDL_BlitScaled(src, src_rect, dst, dst_rect);
	tint_end(src, keep);
}

void GFX_blitAssetColorFromSheet(const GFX_AssetSheet* sheet, int asset, SDL_Rect* src_rect, SDL_Surface* dst,
								 SDL_Rect* dst_rect, uint32_t asset_color) {
	if (!sheet || !sheet->surface)
		return;
	const SDL_Rect* rect = &sheet->rects[asset];
	SDL_Rect adj_rect = {
		.x = rect->x,
		.y = rect->y,
		.w = rect->w,
		.h = rect->h,
	};
	if (src_rect) {
		adj_rect.x += src_rect->x;
		adj_rect.y += src_rect->y;
		adj_rect.w = src_rect->w;
		adj_rect.h = src_rect->h;
	}

	GFX_blitSurfaceColor(sheet->surface, &adj_rect, dst, dst_rect, asset_color);
}
void GFX_blitAssetColor(int asset, SDL_Rect* src_rect, SDL_Surface* dst, SDL_Rect* dst_rect, uint32_t asset_color) {
	GFX_blitAssetColorFromSheet(GFX_getAssetSheet(), asset, src_rect, dst, dst_rect, asset_color);
}
void GFX_blitAsset(int asset, SDL_Rect* src_rect, SDL_Surface* dst, SDL_Rect* dst_rect) {
	GFX_blitAssetColor(asset, src_rect, dst, dst_rect, RGB_WHITE);
}
void GFX_fillRectColor(SDL_Surface* dst, const SDL_Rect* rect, uint32_t mapped_color) {
	if (!dst || !rect || rect->w <= 0 || rect->h <= 0)
		return;
	Uint8 r, g, b, a;
	SDL_GetRGBA(mapped_color, dst->format, &r, &g, &b, &a);
	SDL_Rect area = *rect;
	if (a == 255) {
		SDL_FillRect(dst, &area, mapped_color);
		return;
	}
	SDL_Surface* tmp = SDL_CreateRGBSurfaceWithFormat(0, area.w, area.h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!tmp)
		return;
	SDL_FillRect(tmp, NULL, SDL_MapRGBA(tmp->format, r, g, b, a));
	SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_BLEND);
	SDL_BlitSurface(tmp, NULL, dst, &area);
	SDL_FreeSurface(tmp);
}

static int pill_rect_asset(int asset) {
	switch (asset) {
	case ASSET_WHITE_PILL:
		return ASSET_WHITE_RECT;
	case ASSET_BLACK_PILL:
		return ASSET_BLACK_RECT;
	case ASSET_DARK_GRAY_PILL:
		return ASSET_DARK_GRAY_RECT;
	case ASSET_OPTION:
		return ASSET_OPTION_RECT;
	case ASSET_BUTTON:
		return ASSET_BUTTON_RECT;
	default:
		return -1;
	}
}

// A pill's middle, the asset's middle slice (a column profile, the same across x) stretched to a strip PILL_STRIP_W
// wide at the pill's height and tinted: built once per asset, height and colour, then tiled across the middle with
// plain blits. The direct way, a tinted SDL_BlitScaled, takes SDL's slow per-pixel path (scaled + modulated + blended):
// ~2 ms a frame for a list's selection pill on the Brick.
#define PILL_STRIP_W 64
#define PILL_STRIPS 4
static struct {
	SDL_Surface* src; // the assets surface it was cut from (a reload makes a new one)
	int slice, h;
	uint32_t color;
	SDL_Surface* strip;
	uint32_t lru;
} pill_strips[PILL_STRIPS];
static uint32_t pill_strip_lru = 0;

static SDL_Surface* pillStrip(const GFX_AssetSheet* sheet, int slice, int h, uint32_t color) {
	SDL_Surface* src = sheet ? sheet->surface : NULL;
	if (!src)
		return NULL;
	int victim = 0;
	for (int i = 0; i < PILL_STRIPS; i++) {
		if (pill_strips[i].strip && pill_strips[i].src == src && pill_strips[i].slice == slice &&
			pill_strips[i].h == h && pill_strips[i].color == color) {
			pill_strips[i].lru = ++pill_strip_lru;
			return pill_strips[i].strip;
		}
		if (pill_strips[i].lru < pill_strips[victim].lru)
			victim = i;
	}
	SDL_Surface* strip = SDL_CreateRGBSurfaceWithFormat(0, PILL_STRIP_W, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!strip)
		return NULL;
	SDL_FillRect(strip, NULL, 0);
	// the slice copied in (no blend), tinted as the direct blit would tint it
	TintRestore keep = tint_begin(src, color == RGB_WHITE ? 0xFFFFFFFF : asset_color_to_rgba(color));
	SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
	SDL_BlitScaled(src, &sheet->rects[slice], strip, NULL);
	tint_end(src, keep);
	SDL_SetSurfaceBlendMode(strip, SDL_BLENDMODE_BLEND);
	if (pill_strips[victim].strip)
		SDL_FreeSurface(pill_strips[victim].strip);
	pill_strips[victim].src = src;
	pill_strips[victim].slice = slice;
	pill_strips[victim].h = h;
	pill_strips[victim].color = color;
	pill_strips[victim].strip = strip;
	pill_strips[victim].lru = ++pill_strip_lru;
	return strip;
}

// A pill as GPU sprites (a List drawn on the GPU): its left cap, middle strip and right cap tinted once into one small
// atlas per asset, height and colour, then three sprites, the strip stretched across the middle by the GPU (its
// columns are all alike, so that is exact). Same pixels as GFX_blitPillColor's blits.
#define PILL_ATLASES 6 // drawn-cap heights (ui_pill_cap.h) share them with the GPU path
static struct {
	SDL_Surface* src;
	int asset, h, r;
	uint32_t color;
	SDL_Surface* atlas; // [left cap r | strip PILL_STRIP_W | right cap r] x h
	uint32_t lru;
} pill_atlases[PILL_ATLASES];
static uint32_t pill_atlas_lru = 0;

// A pill's two end caps drawn at height h (ui_pill_cap.h) into an ARGB8888 surface: the left one at x 0, the right one
// at right_x, both r wide, in the tint `rgba` with the coverage as alpha. For a pill shorter (or taller) than the asset
// sheet's, whose caps can't be cut from it.
static void pillCapsDraw(SDL_Surface* dst, int r, int h, uint32_t rgba, int right_x) {
	if (SDL_MUSTLOCK(dst))
		SDL_LockSurface(dst);
	for (int y = 0; y < h; y++) {
		uint32_t* row = (uint32_t*)((uint8_t*)dst->pixels + y * dst->pitch);
		for (int x = 0; x < r; x++) {
			uint32_t al = PillCap_coverage(r, h, x, y, true) * RGBA_a(rgba) / 255;
			uint32_t ar = PillCap_coverage(r, h, x, y, false) * RGBA_a(rgba) / 255;
			uint32_t rgb = (uint32_t)RGBA_r(rgba) << 16 | (uint32_t)RGBA_g(rgba) << 8 | RGBA_b(rgba);
			row[x] = al << 24 | rgb;
			row[right_x + x] = ar << 24 | rgb;
		}
	}
	if (SDL_MUSTLOCK(dst))
		SDL_UnlockSurface(dst);
}

static SDL_Surface* pillAtlas(const GFX_AssetSheet* sheet, int asset, int h, uint32_t color, int* r_out) {
	int slice = pill_rect_asset(asset);
	int r = h / 2;
	if (!sheet || !sheet->surface || slice < 0 || r <= 0)
		return NULL;
	SDL_Surface* src = sheet->surface;
	int victim = 0;
	for (int i = 0; i < PILL_ATLASES; i++) {
		if (pill_atlases[i].atlas && pill_atlases[i].src == src && pill_atlases[i].asset == asset &&
			pill_atlases[i].h == h && pill_atlases[i].color == color) {
			pill_atlases[i].lru = ++pill_atlas_lru;
			*r_out = pill_atlases[i].r;
			return pill_atlases[i].atlas;
		}
		if (pill_atlases[i].lru < pill_atlases[victim].lru)
			victim = i;
	}
	SDL_Surface* strip = pillStrip(sheet, slice, h, color);
	SDL_Surface* atlas = strip ? SDL_CreateRGBSurfaceWithFormat(0, 2 * r + PILL_STRIP_W, h, 32, SDL_PIXELFORMAT_ARGB8888)
							   : NULL;
	if (!atlas)
		return NULL;
	SDL_FillRect(atlas, NULL, 0);
	// the caps copied in (no blend) as GFX_blitAssetColor tints them
	const SDL_Rect* ar = &sheet->rects[asset];
	uint32_t rgba = color == RGB_WHITE ? 0xFFFFFFFF : asset_color_to_rgba(color);
	if (h != ar->h) { // a pill the sheet's caps don't fit: drawn
		pillCapsDraw(atlas, r, h, rgba, r + PILL_STRIP_W);
	} else {
		TintRestore keep = tint_begin(src, rgba);
		SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(src, &(SDL_Rect){ar->x, ar->y, r, h}, atlas, &(SDL_Rect){0, 0});
		SDL_BlitSurface(src, &(SDL_Rect){ar->x + r, ar->y, r, h}, atlas, &(SDL_Rect){r + PILL_STRIP_W, 0});
		tint_end(src, keep);
	}
	SDL_SetSurfaceBlendMode(strip, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(strip, NULL, atlas, &(SDL_Rect){r, 0});
	SDL_SetSurfaceBlendMode(strip, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceBlendMode(atlas, SDL_BLENDMODE_BLEND);
	if (pill_atlases[victim].atlas)
		GFX_freeSurfaceAndTexture(pill_atlases[victim].atlas);
	pill_atlases[victim].src = src;
	pill_atlases[victim].asset = asset;
	pill_atlases[victim].h = h;
	pill_atlases[victim].r = r;
	pill_atlases[victim].color = color;
	pill_atlases[victim].atlas = atlas;
	pill_atlases[victim].lru = ++pill_atlas_lru;
	*r_out = r;
	return atlas;
}

bool GFX_pillSprites(int asset, const SDL_Rect* rect, uint32_t asset_color, const SDL_Rect* clip) {
	const GFX_AssetSheet* sheet = GFX_getAssetSheet();
	int h = rect->h ? rect->h : sheet->rects[asset].h;
	int r = 0;
	SDL_Surface* atlas = pillAtlas(sheet, asset, h, asset_color, &r);
	SDL_Texture* tex = atlas ? PLAT_textureForSurface(atlas) : NULL;
	if (!tex)
		return false;
	int w = rect->w < h ? h : rect->w; // as GFX_blitPillColor: never narrower than its two caps
	int x = rect->x, y = rect->y, mid = w - h;
	PLAT_spriteAdd(tex, &(SDL_Rect){0, 0, r, h}, &(SDL_Rect){x, y, r, h}, 255, clip);
	if (mid > 0)
		PLAT_spriteAdd(tex, &(SDL_Rect){r, 0, PILL_STRIP_W, h}, &(SDL_Rect){x + r, y, mid, h}, 255, clip);
	PLAT_spriteAdd(tex, &(SDL_Rect){r + PILL_STRIP_W, 0, r, h}, &(SDL_Rect){x + r + (mid > 0 ? mid : 0), y, r, h}, 255,
				   clip);
	return true;
}

void GFX_quitAssets(void) {
	for (int i = 0; i < PILL_ATLASES; i++)
		if (pill_atlases[i].atlas)
			GFX_freeSurfaceAndTexture(pill_atlases[i].atlas);
	memset(pill_atlases, 0, sizeof(pill_atlases));
	for (int i = 0; i < PILL_STRIPS; i++)
		if (pill_strips[i].strip)
			SDL_FreeSurface(pill_strips[i].strip);
	memset(pill_strips, 0, sizeof(pill_strips));
}

void GFX_blitPillColorFromSheet(const GFX_AssetSheet* sheet, int asset, SDL_Surface* dst, SDL_Rect* dst_rect,
								uint32_t asset_color, uint32_t fill_color) {
	(void)fill_color; // kept for API compatibility; middles use asset_color
	if (!sheet || !sheet->surface)
		return;
	int x = dst_rect->x;
	int y = dst_rect->y;
	int w = dst_rect->w;
	int h = dst_rect->h;

	if (h == 0)
		h = sheet->rects[asset].h;

	if (h != sheet->rects[asset].h) { // shorter (or taller) than the sheet's pill: from the drawn-cap atlas
		int ar = 0;
		SDL_Surface* atlas = pillAtlas(sheet, asset, h, asset_color, &ar);
		if (atlas) {
			int aw = w < 2 * ar ? 2 * ar : w, mid = aw - 2 * ar;
			SDL_BlitSurface(atlas, &(SDL_Rect){0, 0, ar, h}, dst, &(SDL_Rect){x, y});
			for (int sx = 0; sx < mid; sx += PILL_STRIP_W) {
				int sw = mid - sx < PILL_STRIP_W ? mid - sx : PILL_STRIP_W;
				SDL_BlitSurface(atlas, &(SDL_Rect){ar, 0, sw, h}, dst, &(SDL_Rect){x + ar + sx, y});
			}
			SDL_BlitSurface(atlas, &(SDL_Rect){ar + PILL_STRIP_W, 0, ar, h}, dst, &(SDL_Rect){x + ar + mid, y});
			return;
		}
	}

	int r = h / 2;
	if (w < h)
		w = h;
	w -= h;

	GFX_blitAssetColorFromSheet(sheet, asset, &(SDL_Rect){0, 0, r, h}, dst, &(SDL_Rect){x, y}, asset_color);
	x += r;
	if (w > 0) {
		int slice = pill_rect_asset(asset);
		SDL_Surface* strip = slice >= 0 ? pillStrip(sheet, slice, h, asset_color) : NULL;
		if (strip) {
			for (int sx = 0; sx < w; sx += PILL_STRIP_W) {
				int sw = w - sx < PILL_STRIP_W ? w - sx : PILL_STRIP_W;
				SDL_BlitSurface(strip, &(SDL_Rect){0, 0, sw, h}, dst, &(SDL_Rect){x + sx, y});
			}
		} else if (slice >= 0)
			GFX_blitSurfaceColorScaled(sheet->surface, (SDL_Rect*)&sheet->rects[slice], dst, &(SDL_Rect){x, y, w, h}, asset_color);
		else
			GFX_fillRectColor(dst, &(SDL_Rect){x, y, w, h}, asset_color);
		x += w;
	}
	GFX_blitAssetColorFromSheet(sheet, asset, &(SDL_Rect){r, 0, r, h}, dst, &(SDL_Rect){x, y}, asset_color);
}

void GFX_blitPillColor(int asset, SDL_Surface* dst, SDL_Rect* dst_rect, uint32_t asset_color, uint32_t fill_color) {
	GFX_blitPillColorFromSheet(GFX_getAssetSheet(), asset, dst, dst_rect, asset_color, fill_color);
}
void GFX_blitPill(int asset, SDL_Surface* dst, SDL_Rect* dst_rect) {
	GFX_blitPillColor(asset, dst, dst_rect, gfx_asset_rgbs[asset], RGB_WHITE);
}
void GFX_blitPillLight(int asset, SDL_Surface* dst, SDL_Rect* dst_rect) {
	GFX_blitPillColor(asset, dst, dst_rect, THEME_COLOR2, RGB_WHITE);
}
void GFX_blitPillDark(int asset, SDL_Surface* dst, SDL_Rect* dst_rect) {
	GFX_blitPillColor(asset, dst, dst_rect, THEME_COLOR1, RGB_WHITE);
}
void GFX_blitRect(int asset, SDL_Surface* dst, SDL_Rect* dst_rect) {
	uint32_t asset_color = gfx_asset_rgbs[asset];
	int x = dst_rect->x;
	int y = dst_rect->y;
	int w = dst_rect->w;
	int h = dst_rect->h;

	const SDL_Rect* rect = &GFX_getAssetSheet()->rects[asset];
	// the corners are r square; the fills span what they leave (2r, not the art's width: at a fractional scale the
	// art can be odd-sized, e.g. 49 px at 2.4375, and w - d left a 1 px gap through the middle)
	int r = rect->w / 2;
	int d = 2 * r;

	GFX_blitAssetColor(asset, &(SDL_Rect){0, 0, r, r}, dst, &(SDL_Rect){x, y}, asset_color);
	GFX_fillRectColor(dst, &(SDL_Rect){x + r, y, w - d, r}, asset_color);
	GFX_blitAssetColor(asset, &(SDL_Rect){r, 0, r, r}, dst, &(SDL_Rect){x + w - r, y}, asset_color);
	GFX_fillRectColor(dst, &(SDL_Rect){x, y + r, w, h - d}, asset_color);
	GFX_blitAssetColor(asset, &(SDL_Rect){0, r, r, r}, dst, &(SDL_Rect){x, y + h - r}, asset_color);
	GFX_fillRectColor(dst, &(SDL_Rect){x + r, y + h - r, w - d, r}, asset_color);
	GFX_blitAssetColor(asset, &(SDL_Rect){r, r, r, r}, dst, &(SDL_Rect){x + w - r, y + h - r}, asset_color);
}

void GFX_assetRect(int asset, SDL_Rect* dst_rect) {
	*dst_rect = GFX_getAssetSheet()->rects[asset];
}


// Nav-button glyphs: the hint's button as pre-scaled, anti-aliased art in RES_PATH (nav_*@<scale>x.png, cropped to
// their ink, baked HINT_DISC_DP tall per device scale by scripts/gen-nav-icons.py), drawn at HINT_GLYPH_ALPHA. START
// and SELECT are discs too, a triangle and a rounded bar knocked out: their names are too small to read at hint size.
// Any button without art (or a missing asset on device) returns NULL and falls back to the drawn disc or pill.
static struct NavGlyph {
	const char* key;
	const char* file;
	SDL_Surface* surf;
	uint8_t tried;
} nav_glyphs[] = {
	{"A", "nav_button_a", NULL, 0},
	{"B", "nav_button_b", NULL, 0},
	{"X", "nav_button_x", NULL, 0},
	{"Y", "nav_button_y", NULL, 0},
	{"L1", "nav_trigger_l1", NULL, 0},
	{"L2", "nav_trigger_l2", NULL, 0},
	{"R1", "nav_trigger_r1", NULL, 0},
	{"R2", "nav_trigger_r2", NULL, 0},
	{"L3", "nav_button_l3", NULL, 0},
	{"R3", "nav_button_r3", NULL, 0},
	{"MENU", "nav_button_menu", NULL, 0},
	{"HOME", "nav_button_home", NULL, 0},
	{"START", "nav_button_start", NULL, 0},
	{"SELECT", "nav_button_select", NULL, 0},
	{"LEFT/RIGHT", "nav_dpad_horizontal", NULL, 0},
};
// The glyph surface for `button` at FIXED_SCALE, or NULL when the button has no art (the drawn fallback). Baked per
// device scale (scripts/gen-nav-icons.py): @3x, @2.5x and @2.25x.
static SDL_Surface* GFX_getNavGlyph(const char* button) {
	if (!button || !button[0])
		return NULL;
	for (int i = 0; i < (int)(sizeof(nav_glyphs) / sizeof(nav_glyphs[0])); i++) {
		struct NavGlyph* g = &nav_glyphs[i];
		if (strcmp(button, g->key) != 0)
			continue;
		if (g->surf)
			return g->surf;
		if (g->tried)
			return NULL; // asset absent on device — use the drawn fallback
		g->tried = 1;
		g->surf = GFX_loadScaledSheet(g->file, FIXED_SCALE);
		if (g->surf) { // drawn only as a hint, so its dimming lives on the surface
			SDL_SetSurfaceBlendMode(g->surf, SDL_BLENDMODE_BLEND);
			SDL_SetSurfaceAlphaMod(g->surf, HINT_GLYPH_ALPHA);
		}
		return g->surf;
	}
	return NULL;
}
// The drawn stand-in for a button with no glyph art: one character on a disc, more on a pill of the disc's height that
// widens to fit them. Its letters in font.badge, black (the bar's dark); NULL text when they can't be rendered.
static int hintBadgeWidth(const char* button, SDL_Surface** text) {
	int disc = NX_DP(HINT_DISC_DP);
	*text = GFX_getCachedText(font.badge, button, COLOR_BLACK);
	if (strlen(button) == 1)
		return disc;
	int w = disc / 2 + (*text ? (*text)->w : 0);
	return w > disc ? w : disc; // never narrower than its two end caps, which would overlap and blend twice
}

int GFX_getButtonWidth(char* hint, char* button) {
	button = (char*)PAD_buttonLabel(button);
	SDL_Surface* glyph = GFX_getNavGlyph(button);
	SDL_Surface* badge = NULL;
	int w = glyph ? glyph->w : hintBadgeWidth(button, &badge);
	int label = 0;
	GFX_measureText(font.hint, hint, &label, NULL);
	return w + NX_DP(HINT_LABEL_GAP_DP) + label;
}
static uint32_t gfx_px_get(SDL_Surface* s, int x, int y) {
	uint8_t* p = (uint8_t*)s->pixels + y * s->pitch + x * s->format->BytesPerPixel;
	switch (s->format->BytesPerPixel) {
	case 2:
		return *(uint16_t*)p;
	case 4:
		return *(uint32_t*)p;
	default:
		return *p;
	}
}
static void gfx_px_put(SDL_Surface* s, int x, int y, uint32_t pixel) {
	uint8_t* p = (uint8_t*)s->pixels + y * s->pitch + x * s->format->BytesPerPixel;
	switch (s->format->BytesPerPixel) {
	case 2:
		*(uint16_t*)p = (uint16_t)pixel;
		break;
	case 4:
		*(uint32_t*)p = pixel;
		break;
	default:
		*p = (uint8_t)pixel;
		break;
	}
}
// Blend colour (cr,cg,cb) into pixel (x,y) at opacity cov in [0,1] (coverage times the shape's alpha), as SDL's own
// blend does: the colour over the pixel's, and the alpha too, so a clear surface takes it as an SDL blit would leave it.
static void gfx_px_blend(SDL_Surface* s, int x, int y, uint8_t cr, uint8_t cg, uint8_t cb, float cov) {
	if (x < 0 || y < 0 || x >= s->w || y >= s->h || cov <= 0.0f)
		return;
	if (cov > 1.0f)
		cov = 1.0f;
	uint8_t dr, dg, db, da;
	SDL_GetRGBA(gfx_px_get(s, x, y), s->format, &dr, &dg, &db, &da);
	float k = 1.0f - cov;
	gfx_px_put(s, x, y,
			   SDL_MapRGBA(s->format, (uint8_t)(cr * cov + dr * k + 0.5f), (uint8_t)(cg * cov + dg * k + 0.5f),
						   (uint8_t)(cb * cov + db * k + 0.5f), (uint8_t)(255.0f * cov + da * k + 0.5f)));
}
// Anti-aliased filled circle at opacity a: per-pixel coverage from distance to the centre.
static void GFX_drawFilledCircle(SDL_Surface* sur, int cx, int cy, int radius, Uint32 color, float a) {
	uint8_t cr, cg, cb;
	SDL_GetRGB(color, sur->format, &cr, &cg, &cb);
	if (SDL_MUSTLOCK(sur))
		SDL_LockSurface(sur);
	for (int y = cy - radius; y <= cy + radius; y++) {
		for (int x = cx - radius; x <= cx + radius; x++) {
			float dx = (float)(x - cx), dy = (float)(y - cy);
			float cov = (float)radius - (float)SDL_sqrt((double)(dx * dx + dy * dy)) + 0.5f;
			gfx_px_blend(sur, x, y, cr, cg, cb, (cov < 1.0f ? cov : 1.0f) * a);
		}
	}
	if (SDL_MUSTLOCK(sur))
		SDL_UnlockSurface(sur);
}
// Anti-aliased horizontal capsule (radius = h/2) at opacity a: solid centre + AA'd end caps.
static void GFX_drawFilledRoundedRect(SDL_Surface* sur, int x, int y, int w, int h, Uint32 color, float a) {
	int r = (h + 1) / 2;
	float rf = h * 0.5f;
	float cy = y + rf;
	float lx0 = x + rf, rx0 = x + w - rf;
	uint8_t cr, cg, cb;
	SDL_GetRGB(color, sur->format, &cr, &cg, &cb);
	if (SDL_MUSTLOCK(sur))
		SDL_LockSurface(sur);
	for (int py = y; py < y + h; py++) {
		float dy = (py + 0.5f) - cy;
		for (int px = x + r; px < x + w - r; px++)
			gfx_px_blend(sur, px, py, cr, cg, cb, a);
		for (int i = 0; i < r; i++) {
			int lx = x + i;
			float ldx = (lx + 0.5f) - lx0;
			float lcov = rf - (float)SDL_sqrt((double)(ldx * ldx + dy * dy)) + 0.5f;
			gfx_px_blend(sur, lx, py, cr, cg, cb, (lcov < 1.0f ? lcov : 1.0f) * a);
			int rx = x + w - r + i;
			float rdx = (rx + 0.5f) - rx0;
			float rcov = rf - (float)SDL_sqrt((double)(rdx * rdx + dy * dy)) + 0.5f;
			gfx_px_blend(sur, rx, py, cr, cg, cb, (rcov < 1.0f ? rcov : 1.0f) * a);
		}
	}
	if (SDL_MUSTLOCK(sur))
		SDL_UnlockSurface(sur);
}
// A hint at dst_rect's x, centred in the BUTTON_SIZE slot whose top is dst_rect's y: its glyph (HINT_DISC_DP), then its
// label (font.hint). Hint bars redraw every frame during list animation, so the text comes from the text cache.
void GFX_blitButton(char* hint, char* button, SDL_Surface* dst, SDL_Rect* dst_rect) {
	int slot = SCALE1(BUTTON_SIZE);
	int x = dst_rect->x, y = dst_rect->y;
	button = (char*)PAD_buttonLabel(button);

	SDL_Surface* glyph = GFX_getNavGlyph(button);
	int ox;
	if (glyph) {
		SDL_BlitSurface(glyph, NULL, dst, &(SDL_Rect){x, y + (slot - glyph->h) / 2});
		ox = glyph->w;
	} else {
		// white at the glyphs' alpha with black letters, as the glyph art's knocked-out symbols read
		SDL_Surface* text;
		int disc = NX_DP(HINT_DISC_DP);
		int dy = y + (slot - disc) / 2;
		float a = HINT_GLYPH_ALPHA / 255.0f;
		Uint32 white = SDL_MapRGB(dst->format, TRIAD_WHITE);
		ox = hintBadgeWidth(button, &text);
		if (strlen(button) == 1)
			GFX_drawFilledCircle(dst, x + disc / 2, dy + disc / 2, disc / 2, white, a);
		else
			GFX_drawFilledRoundedRect(dst, x, dy, ox, disc, white, a);
		if (text)
			SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){x + (ox - text->w) / 2, dy + (disc - text->h) / 2});
	}
	ox += NX_DP(HINT_LABEL_GAP_DP);

	// the label: the colour (and its alpha) is part of the cache key, so theme changes are safe
	SDL_Color color = uintToColour(THEME_COLOR6_255);
	color.a = HINT_LABEL_ALPHA;
	SDL_Surface* text = GFX_getCachedText(font.hint, hint, color);
	if (text)
		SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){x + ox, y + (slot - text->h) / 2});
}
