// A game's picture built for a cache slot (homeart.c): found on the card, cropped, cased or shadowed, or its abstract
// placeholder, whose PNG is written when the worker is idle.

#include "homeart_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "defines.h"
#include "config.h"
#include "utils.h"
#include "png_write.h"
#include "homeart_model.h"
#include "carousel_picture.h" // CARPIC_OPACITY
#include "row_model.h"
#include "tiles.h" // Tiles_roundCorners
#include "placeholder_art.h"
#include "area_scale.h"
#include "image_probe.h"
#include "cart_label.h"

#define CONTINUE_ZOOM 1.15f
#define CONTINUE_FRAME_Y 0.4f // the crop window sits 40% of the way down the overflow

#define SHADOW_ALPHA 0.5f // the shadow is the art's alpha at 50%
#define SHADOW_OFFSET_DP 4
#define SHADOW_BLUR_DP 8 // ~ Gaussian extent, as 3 box passes of radius blur/3
#define SHADOW_PASSES 3
#define CASE_PLATE_ALPHA 217 // a 2D box's case: its ground black at 85%, under the cover

///////////////////////////////////////
// Picture shaping (worker thread)

SDL_Surface* loadArgb(const char* path) {
	if (!path || !path[0])
		return NULL;
	char cart[MAX_PATH];
	const char* file = ROM_cartLabelCart(path, cart, sizeof(cart)) ? cart : path; // a cart's label: read from the cart
	if (access(file, F_OK) != 0)
		return NULL;
	// not decoded: hundreds of MB for a picture shown small
	if (ImageProbe_isOversized(file, IMAGE_PROBE_MAX_SIDE))
		return NULL;
	SDL_Surface* img = CartLabel_load(path); // the resume preview is PNG data despite its .bmp name
	if (!img)
		return NULL;
	SDL_Surface* argb = SDL_ConvertSurfaceFormat(img, SDL_PIXELFORMAT_ARGB8888, 0);
	SDL_FreeSurface(img);
	return argb;
}

// 2x2 box-filter halving of `keep` into a new surface (HomeArt_halve), so the bilinear pass never skips source pixels.
static SDL_Surface* halve(SDL_Surface* src, HomeArtRect* keep) {
	int w = keep->w / 2, h = keep->h / 2;
	SDL_Surface* dst = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!dst)
		return NULL;
	HomeArt_halve(src->pixels, src->pitch / 4, *keep, dst->pixels, dst->pitch / 4);
	*keep = (HomeArtRect){0, 0, w, h};
	return dst;
}

// Scale `keep` of `src` (ARGB8888) to cover w×h, times `zoom`, and cut the w×h window: centred across, `frame_y` of
// the way down the vertical overflow. With frame_y = 0.4 the source's 40% line lands on the window's 40% line at any
// scale, so the zoom happens about that line. Takes ownership of `src`.
static SDL_Surface* cropFill(SDL_Surface* src, HomeArtRect keep, int w, int h, float zoom, float frame_y) {
	if (!src || keep.w <= 0 || keep.h <= 0) {
		if (src)
			SDL_FreeSurface(src);
		return NULL;
	}
	float s = HomeArt_coverScale(keep.w, keep.h, w, h, zoom);
	while (s <= 0.5f && keep.w >= 2 && keep.h >= 2) {
		SDL_Surface* half = halve(src, &keep);
		if (!half)
			break;
		SDL_FreeSurface(src);
		src = half;
		s *= 2;
	}
	SDL_Surface* dst = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!dst) {
		SDL_FreeSurface(src);
		return NULL;
	}
	float ox, oy;
	HomeArt_coverOrigin(keep.w, keep.h, w, h, s, frame_y, &ox, &oy);
	int spitch = src->pitch / 4;
	const Uint32* sp = (const Uint32*)src->pixels + keep.y * spitch + keep.x;
	int ok = AreaScale_bilinearCover(sp, keep.w, keep.h, spitch, dst->pixels, w, h, dst->pitch / 4, s, ox, oy);
	SDL_FreeSurface(src);
	if (ok != 0) {
		SDL_FreeSurface(dst);
		return NULL;
	}
	return dst;
}

static SDL_Surface* variantFor(const char* rom, const char* variant, HomeArtRect* keep) {
	char path[MAX_PATH];
	if (!ROM_findArtVariant(rom, variant, path, sizeof(path)))
		return NULL;
	SDL_Surface* s = loadArgb(path);
	if (s)
		*keep = (HomeArtRect){0, 0, s->w, s->h};
	return s;
}

static SDL_Surface* screenshotFor(const char* rom, HomeArtRect* keep) {
	char path[MAX_PATH];
	// the scraped screenshot, else the root .media picture (Ports), else a .p8.png cart's label
	ROM_findScreenshot(rom, path, sizeof(path));
	SDL_Surface* s = loadArgb(path);
	if (s)
		*keep = (HomeArtRect){0, 0, s->w, s->h};
	return s;
}

static SDL_Surface* landscapeArtFor(const char* rom, HomeArtRect* keep) {
	SDL_Surface* s = variantFor(rom, "landscape", keep);
	if (!s)
		s = variantFor(rom, "hero", keep);
	if (!s)
		s = screenshotFor(rom, keep);
	return s;
}

static SDL_Surface* backdropArtFor(const char* rom, HomeArtRect* keep) {
	SDL_Surface* s = variantFor(rom, "hero", keep);
	if (!s)
		s = variantFor(rom, "landscape", keep);
	if (!s)
		s = screenshotFor(rom, keep);
	return s;
}

// A game without a screenshot (the Carousel's and Grid's tiles) or box art (the Backdrop's placeholder case): its
// abstract picture (placeholder_art.c, seeded by the ROM's file name), generated once at PLACEHOLDER_W×H on this
// worker (~50 ms on the Smart Pro S) and kept as a PNG under PLACEHOLDER_DIR, so a later view only loads it. Not in
// the game's .media: the Artwork Manager still sees the game as missing art, and a real screenshot, once fetched, is
// found first.
#define PLACEHOLDER_DIR SHARED_USERDATA_PATH "/.minui/placeholders"

#define PLACEHOLDER_BOX_W 360 // a box art's (the placeholder case's 0.72 portrait), saved as <hash>_box.png
#define PLACEHOLDER_BOX_H 500

// The PNG write (~100+ ms on the card) waits in a small queue so it never delays a decode: the worker writes one only
// when no request is queued; those still queued when it stops are dropped (made again on demand). Worker thread only.
#define PENDING_PNG_MAX 8
typedef struct {
	char path[MAX_PATH];
	SDL_Surface* surface;
} PendingPng;
static PendingPng pendingPngs[PENDING_PNG_MAX];
int pendingPngCount = 0;

// written whole, then renamed in: a half-written file is never loaded
static void writePlaceholderPng(SDL_Surface* s, const char* path) {
	mkdir_p(PLACEHOLDER_DIR);
	(void)PngWrite_saveARGB_toRGB(path, (const uint32_t*)s->pixels, s->w, s->h, s->pitch, Z_DEFAULT_COMPRESSION);
}

// Write the oldest queued placeholder PNG; false when none is queued.
bool writeOnePendingPng(void) {
	if (pendingPngCount == 0)
		return false;
	PendingPng p = pendingPngs[0];
	memmove(pendingPngs, pendingPngs + 1, sizeof(PendingPng) * (size_t)(pendingPngCount - 1));
	pendingPngCount--;
	writePlaceholderPng(p.surface, p.path);
	SDL_FreeSurface(p.surface);
	return true;
}

// Queue a copy of s for writing to path (the caller keeps s); a full queue writes its oldest first.
static void queuePlaceholderPng(SDL_Surface* s, const char* path) {
	SDL_Surface* copy = SDL_DuplicateSurface(s);
	if (!copy) {
		writePlaceholderPng(s, path);
		return;
	}
	if (pendingPngCount == PENDING_PNG_MAX)
		writeOnePendingPng();
	PendingPng* p = &pendingPngs[pendingPngCount++];
	snprintf(p->path, sizeof(p->path), "%s", path);
	p->surface = copy;
}

// The abstract picture's seed (the ROM's file name without its extension) and its PNG's path. Pure: any thread.
void placeholderSeed(const char* rom, bool box, char* seed /* MAX_PATH */, char* path /* MAX_PATH */) {
	const char* base = strrchr(rom, '/');
	base = base ? base + 1 : rom;
	snprintf(seed, MAX_PATH, "%s", base);
	char* dot = strrchr(seed, '.');
	if (dot && dot != seed)
		*dot = '\0';
	snprintf(path, MAX_PATH, "%s/%08x%s.png", PLACEHOLDER_DIR, PlaceholderArt_seedHash(seed), box ? "_box" : "");
}

static SDL_Surface* placeholderFor(const char* rom, bool box, HomeArtRect* keep) {
	char seed[MAX_PATH], path[MAX_PATH];
	placeholderSeed(rom, box, seed, path);
	SDL_Surface* s = NULL;
	for (int i = 0; i < pendingPngCount && !s; i++) // generated a moment ago, not on the card yet
		if (!strcmp(pendingPngs[i].path, path))
			s = SDL_DuplicateSurface(pendingPngs[i].surface);
	if (!s)
		s = loadArgb(path);
	if (!s) {
		s = SDL_CreateRGBSurfaceWithFormat(0, box ? PLACEHOLDER_BOX_W : PLACEHOLDER_W, box ? PLACEHOLDER_BOX_H : PLACEHOLDER_H,
										   32, SDL_PIXELFORMAT_ARGB8888);
		if (!s)
			return NULL;
		PlaceholderArt_render(s->pixels, s->w, s->h, s->pitch / 4, seed);
		queuePlaceholderPng(s, path);
	}
	*keep = (HomeArtRect){0, 0, s->w, s->h};
	return s;
}

// Black-with-alpha shadow of `art` under the art itself, in a surface padded by `pad` px on every side (the art's
// top-left sits at (pad, pad)). The shadow is the art's alpha at 50%, `off` px down, box-blurred SHADOW_PASSES times
// with radius r. `pad` >= off + r*passes keeps the blur's support inside the buffer (it treats outside as zero).
static SDL_Surface* addShadow(SDL_Surface* art, int pad, int off, int r) {
	int W = art->w + 2 * pad, H = art->h + 2 * pad;
	SDL_Surface* dst = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
	unsigned char* a = calloc((size_t)W * H, 1);
	unsigned char* tmp = malloc((size_t)W * H);
	if (!dst || !a || !tmp) {
		if (dst)
			SDL_FreeSurface(dst);
		free(a);
		free(tmp);
		return NULL;
	}
	const Uint32* sp = art->pixels;
	int spitch = art->pitch / 4;
	for (int y = 0; y < art->h; y++) {
		unsigned char* row = a + (size_t)(y + pad + off) * W + pad;
		for (int x = 0; x < art->w; x++)
			row[x] = (unsigned char)(((sp[y * spitch + x] >> 24) * (int)(SHADOW_ALPHA * 256) + 128) >> 8);
	}
	Row_boxBlurAlpha(a, tmp, W, H, r, SHADOW_PASSES);
	free(tmp);

	// art over black-with-alpha (non-premultiplied): out_a = aa + sa(1-aa), out_rgb = rgb*aa/out_a
	Uint32* dp = dst->pixels;
	int dpitch = dst->pitch / 4;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			unsigned sa = a[(size_t)y * W + x];
			int ax = x - pad, ay = y - pad;
			Uint32 px = (ax >= 0 && ay >= 0 && ax < art->w && ay < art->h) ? sp[ay * spitch + ax] : 0;
			unsigned aa = px >> 24;
			if (aa == 255) {
				dp[y * dpitch + x] = px;
				continue;
			}
			unsigned oa = aa + (sa * (255 - aa) + 127) / 255;
			if (oa == 0) {
				dp[y * dpitch + x] = 0;
				continue;
			}
			Uint32 out = (Uint32)oa << 24;
			for (int sh = 0; sh < 24; sh += 8)
				out |= (((px >> sh) & 0xFF) * aa + oa / 2) / oa << sh;
			dp[y * dpitch + x] = out;
		}
	}
	free(a);
	return dst;
}

// One link of a cut-out chain: the game's picture of a CAROUSEL_ART_* cut-out kind, loaded; NULL when it has none
// (or it can't be read). The 3D box art's ends in a .p8.png cart's whole picture (ROM_displayArtPath).
static SDL_Surface* loadCutOut(const char* rom, int art) {
	char path[MAX_PATH];
	if (art == CAROUSEL_ART_PORTRAIT)
		return ROM_findArtVariant(rom, "portrait", path, sizeof(path)) ? loadArgb(path) : NULL;
	int list = art == CAROUSEL_ART_BOX2D   ? GAME_LIST_ART_BOXART2D
			   : art == CAROUSEL_ART_WHEEL ? GAME_LIST_ART_WHEEL
			   : art == CAROUSEL_ART_MIX   ? GAME_LIST_ART_MIX
										   : -1;
	if (list < 0) {
		ROM_displayArtPath(rom, ART_TYPE_BOXART, false, path, sizeof(path));
		return loadArgb(path);
	}
	return ROM_findListArt(rom, list, path, sizeof(path)) ? loadArgb(path) : NULL;
}

// px over (r, g, b, a), both unpremultiplied.
static Uint32 blendUnder(Uint32 px, unsigned r, unsigned g, unsigned b, unsigned a) {
	unsigned pa = px >> 24;
	unsigned oa = pa + (a * (255 - pa) + 127) / 255;
	if (oa == 0)
		return 0;
	unsigned under[3] = {b, g, r};
	Uint32 out = (Uint32)oa << 24;
	for (int i = 0; i < 3; i++) {
		unsigned c = (px >> (8 * i)) & 0xFF;
		unsigned v = (c * pa * 255 + under[i] * a * (255 - pa) + oa * 255 / 2) / (oa * 255);
		out |= (Uint32)(v > 255 ? 255 : v) << (8 * i);
	}
	return out;
}

// A 2D box's case of its own shape, in place: the cover on the case's dark ground, a faint 1 dp border over it.
static void drawCase(SDL_Surface* art) {
	Uint32* p = art->pixels;
	int pitch = art->pitch / 4;
	int b = NX_DP(1) < 1 ? 1 : NX_DP(1);
	for (int y = 0; y < art->h; y++) {
		for (int x = 0; x < art->w; x++) {
			Uint32 px = blendUnder(p[y * pitch + x], 0, 0, 0, CASE_PLATE_ALPHA);
			if (x < b || y < b || x >= art->w - b || y >= art->h - b) { // white border composited over the edge pixels
				Uint32 white = 0x00FFFFFFu | ((Uint32)HOMEART_CASE_BORDER_ALPHA << 24);
				px = blendUnder(white, (px >> 16) & 0xFF, (px >> 8) & 0xFF, px & 0xFF, px >> 24);
			}
			p[y * pitch + x] = px;
		}
	}
}

// A cut-out Carousel item's picture fitted (contain) into w×h, down its Art type's chain (`chains`), *drawn the
// CAROUSEL_ART_* found. A 3D box with its soft shadow; a 2D box in a case of its own shape over the same shadow; a
// wheel or a Mix whole, no shadow. *ox/*oy = the picture's top-left in the result (the shadow's padding, the same on
// every side; 0 without one).
static SDL_Surface* buildBoxart(int kind, const char* rom, int w, int h, int* ox, int* oy, int* drawn) {
	static const int chains[][4] = {
		{CAROUSEL_ART_BOX3D, CAROUSEL_ART_BOX2D, CAROUSEL_ART_PORTRAIT, CAROUSEL_ART_WHEEL},
		{CAROUSEL_ART_BOX2D, CAROUSEL_ART_BOX3D, CAROUSEL_ART_PORTRAIT, CAROUSEL_ART_WHEEL},
		{CAROUSEL_ART_WHEEL, CAROUSEL_ART_BOX3D, CAROUSEL_ART_BOX2D, CAROUSEL_ART_PORTRAIT},
		{CAROUSEL_ART_MIX, CAROUSEL_ART_BOX3D, CAROUSEL_ART_BOX2D, CAROUSEL_ART_PORTRAIT},
	};
	const int* chain = chains[kind == KIND_BOXART_2D ? 1 : kind == KIND_WHEEL ? 2
													   : kind == KIND_MIX	  ? 3
																			  : 0];
	SDL_Surface* src = NULL;
	for (int i = 0; i < 4 && !src; i++) {
		src = loadCutOut(rom, chain[i]);
		*drawn = chain[i];
		if (cancelled()) {
			if (src)
				SDL_FreeSurface(src);
			return NULL;
		}
	}
	if (!src)
		return NULL;
	float s = fminf((float)w / src->w, (float)h / src->h);
	int dw = (int)(src->w * s + 0.5f), dh = (int)(src->h * s + 0.5f);
	if (dw < 1)
		dw = 1;
	if (dh < 1)
		dh = 1;
	if (dw > w)
		dw = w;
	if (dh > h)
		dh = h;
	// same aspect as the source, so the cover crop of cropFill cuts at most a rounding pixel
	SDL_Surface* art = cropFill(src, (HomeArtRect){0, 0, src->w, src->h}, dw, dh, 1.0f, 0.5f);
	if (!art || dropIfCancelled(art))
		return NULL;
	if (*drawn == CAROUSEL_ART_WHEEL || *drawn == CAROUSEL_ART_MIX)
		return art; // fitted whole, never cased
	if (*drawn == CAROUSEL_ART_BOX2D)
		drawCase(art);

	int off = NX_DP(SHADOW_OFFSET_DP);
	int r = NX_DP(SHADOW_BLUR_DP) / 3;
	if (r < 1)
		r = 1;
	int pad = off + r * SHADOW_PASSES + 1;
	SDL_Surface* out = addShadow(art, pad, off, r);
	SDL_FreeSurface(art);
	if (!out)
		return NULL;
	*ox = *oy = pad;
	return out;
}

// The Backdrop picture: hero -> landscape -> screenshot cropped to fill w×h (centred) at CARPIC_OPACITY over black.
static SDL_Surface* buildBackdrop(const char* rom, int w, int h) {
	HomeArtRect keep = {0};
	SDL_Surface* src = backdropArtFor(rom, &keep);
	if (!src) // no background art: the game's abstract picture (a pin's and a tile's)
		src = placeholderFor(rom, false, &keep);
	if (!src || dropIfCancelled(src))
		return NULL;
	SDL_Surface* out = cropFill(src, keep, w, h, 1.0f, HomeArt_frameY(keep.w, keep.h, 0.5f));
	if (!out || dropIfCancelled(out))
		return NULL;
	Uint32* dp = out->pixels;
	int dpitch = out->pitch / 4;
	const Uint32 k = (Uint32)(CARPIC_OPACITY * 256.0f + 0.5f);
	for (int y = 0; y < h; y++) {
		Uint32* row = dp + y * dpitch;
		// (c * k + 128) >> 8 two channels a word (0x00RR00BB, then G): k <= 256 keeps a lane under 65536
		for (int x = 0; x < w; x++) {
			Uint32 px = row[x];
			Uint32 rb = ((px & 0x00FF00FFu) * k + 0x00800080u) >> 8;
			Uint32 g = ((px & 0x0000FF00u) * k + 0x00008000u) >> 8;
			row[x] = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
		}
	}
	SDL_SetSurfaceBlendMode(out, SDL_BLENDMODE_NONE);
	return out;
}

bool boxartKind(int kind) {
	return kind == KIND_BOXART || kind == KIND_BOXART_2D || kind == KIND_WHEEL || kind == KIND_MIX;
}

SDL_Surface* buildPicture(int kind, const char* rom, const char* preview, int w, int h, int radius, int* ox,
						  int* oy, int* drawn) {
	if (boxartKind(kind))
		return buildBoxart(kind, rom, w, h, ox, oy, drawn);
	if (kind == KIND_BACKDROP)
		return buildBackdrop(rom, w, h);
	if (kind == KIND_BOXPH) {
		HomeArtRect keep = {0};
		SDL_Surface* src = placeholderFor(rom, true, &keep);
		return src && !dropIfCancelled(src) ? cropFill(src, keep, w, h, 1.0f, 0.5f) : NULL;
	}
	HomeArtRect keep = {0};
	SDL_Surface* src = NULL;
	if (kind == KIND_CARD_PORTRAIT) {
		src = variantFor(rom, "portrait", &keep);
		if (!src)
			src = variantFor(rom, "boxart2d", &keep);
		if (!src)
			src = screenshotFor(rom, &keep);
		SDL_Surface* out = NULL;
		if (src) // cropped about its centre: a cover's title and its art sit mid-box
			out = dropIfCancelled(src) ? NULL : cropFill(src, keep, w, h, 1.0f, 0.5f);
		else if ((src = placeholderFor(rom, false, &keep)) && !dropIfCancelled(src))
			out = cropFill(src, keep, w, h, 1.0f, 0.5f);
		if (out && radius > 0)
			Tiles_roundCorners(out, radius);
		return out;
	}
	if (kind == KIND_CONTINUE) {
		src = loadArgb(preview);
		if (src) {
			SDL_LockSurface(src);
			keep = HomeArt_trimLetterbox(src->pixels, src->w, src->h, src->pitch / 4);
			bool blank = HomeArt_isBlankFrame(src->pixels, keep, src->pitch / 4);
			SDL_UnlockSurface(src);
			if (blank) { // a black resume frame shows nothing: fall back to landscape/hero/screenshot
				SDL_FreeSurface(src);
				src = NULL;
			}
		}
	}
	if (!src) {
		if (kind == KIND_CARD_SQUARE || kind == KIND_PIN_SQUARE) {
			src = variantFor(rom, "square", &keep);
			if (!src)
				src = variantFor(rom, "boxart2d", &keep);
			if (!src)
				src = screenshotFor(rom, &keep);
		} else if (kind == KIND_CARD_LANDSCAPE || kind == KIND_PIN_LANDSCAPE || kind == KIND_CONTINUE) {
			src = landscapeArtFor(rom, &keep);
		} else {
			src = screenshotFor(rom, &keep);
		}
	}
	bool abstract = !src; // no screenshot either: the game's abstract picture, for a pin and for Continue alike
	if (abstract)
		src = placeholderFor(rom, false, &keep);
	if (!src || dropIfCancelled(src))
		return NULL;
	bool cont = kind == KIND_CONTINUE && !abstract; // the resume frame's zoom and framing are for a game's own picture
	SDL_Surface* out = cropFill(src, keep, w, h, cont ? CONTINUE_ZOOM : 1.0f,
								HomeArt_frameY(keep.w, keep.h, cont ? CONTINUE_FRAME_Y : 0.5f));
	if (out && radius > 0 && (kind == KIND_CARD_SQUARE || kind == KIND_CARD_LANDSCAPE))
		Tiles_roundCorners(out, radius); // a card's own corners, as its edge and the tiles' round them
	return out;
}
