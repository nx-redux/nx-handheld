#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "defines.h"
#include "api.h"
#include "config.h"
#include "utils.h"
#include "recents.h"
#include "homeart.h"
#include "homeart_model.h"
#include "carousel_picture.h" // CARPIC_OPACITY
#include "row_model.h"
#include "tiles.h" // Tiles_roundCorners
#include "placeholder_art.h"
#include "area_scale.h"
#include "image_probe.h"
#include "cart_label.h"

// One worker thread decodes and shapes pictures into a small cache. The UI thread only looks slots up, queues misses
// and evicts; the worker fills a queued slot under the mutex, and a generation number drops a result whose slot was
// evicted (and reused) while it was being decoded. READY surfaces are never touched by the worker again, so a
// pointer handed out stays valid until the UI thread itself evicts that slot.
//
// The slots are split into pools that evict independently, so a burst of one kind never pushes out another: 24 for
// Continue, pin and card pictures, 24 for box arts, 3 for the full-screen Backdrop pictures (~3.6 MB each at 1280x720).

#define POOL_PICTURE_SIZE HOMEART_PICTURE_POOL
#define POOL_BOXART_SIZE 24
#define POOL_BACKDROP_SIZE 3
#define HOMEART_CACHE_SIZE (POOL_PICTURE_SIZE + POOL_BOXART_SIZE + POOL_BACKDROP_SIZE)
#define CONTINUE_ZOOM 1.15f
#define CONTINUE_FRAME_Y 0.4f // the crop window sits 40% of the way down the overflow

enum { KIND_CONTINUE,
	   KIND_PIN_SQUARE,
	   KIND_PIN_LANDSCAPE,
	   KIND_BOXART,	   // a cut-out Carousel's items, one kind per Art type (each its own chain): 3D box art
	   KIND_BOXART_2D, // ... 2D box art
	   KIND_WHEEL,	   // ... the wheel
	   KIND_BACKDROP,
	   KIND_BOXPH,			// the placeholder case's abstract plate (box-art pool)
	   KIND_CARD_SQUARE,	// a Carousel card's picture: .media/square -> .media/boxart2d -> screenshot -> abstract
	   KIND_CARD_LANDSCAPE, // ... .media/landscape -> .media/hero -> screenshot -> abstract
	   KIND_CARD_PORTRAIT,	// ... .media/portrait -> .media/boxart2d -> screenshot -> abstract
	   KIND_MIX };			// a cut-out Carousel's Mix (box-art pool)

#define SHADOW_ALPHA 0.5f // the shadow is the art's alpha at 50%
#define SHADOW_OFFSET_DP 4
#define SHADOW_BLUR_DP 8 // ~ Gaussian extent, as 3 box passes of radius blur/3
#define SHADOW_PASSES 3
#define CASE_PLATE_ALPHA 217 // a 2D box's case: its ground black at 85%, under the cover

typedef struct {
	bool used;
	int kind;
	char rom[MAX_PATH];
	char preview[MAX_PATH]; // Continue only
	int w, h, radius;
	HomeArtState state;
	bool queued; // waiting for the worker
	SDL_Surface* surface;
	int ox, oy; // box art: the art's top-left inside the padded surface
	int drawn;	// box art: the CAROUSEL_ART_* cut-out its chain found
	unsigned lru;
	unsigned gen;
} Slot;

static Slot slots[HOMEART_CACHE_SIZE];
static unsigned lruCounter = 0;
static unsigned genCounter = 0;
static unsigned lastGen = 0;			   // gen of the slot the latest lookup returned (UI thread only)
static int lastDrawn = CAROUSEL_ART_BOX3D; // the box art the latest READY HomeArt_boxart drew (UI thread only)
static SDL_mutex* mutex = NULL;
static SDL_cond* cond = NULL;
static SDL_Thread* worker = NULL;
static SDL_atomic_t shutdownFlag;
static SDL_atomic_t loadedFlag;
static SDL_atomic_t changes; // finished loads and forgets (HomeArt_changes)

///////////////////////////////////////
// Picture shaping (worker thread)

// The slot being built and its gen at pick time (worker thread only). Between the stages the build checks whether the
// UI thread evicted or forgot the slot meanwhile (art scrolled past) and stops early; the hand-back's gen check
// still drops a result that loses the race after the last check.
static const Slot* buildSlot = NULL;
static unsigned buildGen = 0;

static bool cancelled(void) {
	if (!buildSlot)
		return false;
	SDL_LockMutex(mutex);
	bool gone = !buildSlot->used || buildSlot->gen != buildGen;
	SDL_UnlockMutex(mutex);
	return gone;
}

// Frees s and returns true when the build was cancelled.
static bool dropIfCancelled(SDL_Surface* s) {
	if (!cancelled())
		return false;
	if (s)
		SDL_FreeSurface(s);
	return true;
}

static SDL_Surface* loadArgb(const char* path) {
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
// abstract picture (placeholder_art.c, seeded by
// the ROM's file name), generated once at PLACEHOLDER_W×H on this worker (~50 ms on the Smart Pro S) and kept as a
// PNG under PLACEHOLDER_DIR, so a later view only loads it. Not in the game's .media: the Artwork Manager still sees
// the game as missing art, and a real screenshot, once fetched, is found first.
#define PLACEHOLDER_DIR SHARED_USERDATA_PATH "/.minui/placeholders"
#define PLACEHOLDER_W 640 // a tile's (landscape)
#define PLACEHOLDER_H 360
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
static int pendingPngCount = 0;

// written whole, then renamed in: a half-written file is never loaded
static void writePlaceholderPng(SDL_Surface* s, const char* path) {
	char tmp[MAX_PATH + 8];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	mkdir_p(PLACEHOLDER_DIR);
	if (IMG_SavePNG(s, tmp) == 0)
		rename(tmp, path);
	else
		unlink(tmp);
}

// Write the oldest queued placeholder PNG; false when none is queued.
static bool writeOnePendingPng(void) {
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
static void placeholderSeed(const char* rom, bool box, char* seed /* MAX_PATH */, char* path /* MAX_PATH */) {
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

// A cut-out Carousel item's picture fitted (contain) into w×h, down its Art type's chain (3D box: 2D box, wheel; 2D
// box: 3D box, wheel; Wheel: 3D box, 2D box; Mix: 3D box, 2D box), *drawn the CAROUSEL_ART_* found. A 3D box with its
// soft shadow; a 2D box in a case of its own shape over the same shadow; a wheel or a Mix whole, no shadow. *ox/*oy =
// the picture's top-left in the result (the shadow's padding, the same on every side; 0 without one).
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
	Uint32 t0 = SDL_GetTicks();
	SDL_Surface* out = addShadow(art, pad, off, r);
	Uint32 ms = SDL_GetTicks() - t0;
	static bool logged = false; // the worker is the only caller
	if (out && !logged) {
		logged = true;
		LOG_debug("boxart shadow: %d ms (%dx%d)\n", (int)ms, out->w, out->h);
	}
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

static bool boxartKind(int kind) {
	return kind == KIND_BOXART || kind == KIND_BOXART_2D || kind == KIND_WHEEL || kind == KIND_MIX;
}

static SDL_Surface* buildPicture(int kind, const char* rom, const char* preview, int w, int h, int radius, int* ox,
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
	else if (out && radius > 0)
		GFX_ApplyRoundedCorners_8888(out, NULL, radius);
	return out;
}

///////////////////////////////////////
// Worker

static int workerMain(void* arg) {
	(void)arg;
	PWR_pinHelperThread(); // the app's helper core set, when one is recorded (no-op otherwise)
	SDL_LockMutex(mutex);
	while (!SDL_AtomicGet(&shutdownFlag)) {
		// newest request first: it is what the screen shows now
		Slot* pick = NULL;
		for (int i = 0; i < HOMEART_CACHE_SIZE; i++)
			if (slots[i].used && slots[i].queued && (!pick || slots[i].lru > pick->lru))
				pick = &slots[i];
		if (!pick) {
			if (pendingPngCount > 0) { // idle: one queued placeholder PNG, then look for requests again
				SDL_UnlockMutex(mutex);
				writeOnePendingPng();
				SDL_LockMutex(mutex);
				continue;
			}
			SDL_CondWait(cond, mutex);
			continue;
		}
		pick->queued = false;
		int kind = pick->kind, w = pick->w, h = pick->h, radius = pick->radius;
		unsigned gen = pick->gen;
		char rom[MAX_PATH], preview[MAX_PATH];
		memcpy(rom, pick->rom, sizeof(rom));
		memcpy(preview, pick->preview, sizeof(preview));
		SDL_UnlockMutex(mutex);

		int ox = 0, oy = 0, drawn = CAROUSEL_ART_BOX3D;
		buildSlot = pick;
		buildGen = gen;
		SDL_Surface* result = buildPicture(kind, rom, preview, w, h, radius, &ox, &oy, &drawn);
		buildSlot = NULL;

		SDL_LockMutex(mutex);
		if (pick->used && pick->gen == gen) {
			pick->surface = result;
			pick->ox = ox;
			pick->oy = oy;
			pick->drawn = drawn;
			pick->state = result ? HOMEART_READY : HOMEART_NONE;
			SDL_AtomicSet(&loadedFlag, 1);
			SDL_AtomicIncRef(&changes);
		} else if (result) {
			SDL_FreeSurface(result); // evicted while decoding
		}
	}
	SDL_UnlockMutex(mutex);
	// stopping (nextui quits on every launch): the placeholders not on the card yet are dropped, not written (~100+ ms
	// each); placeholderFor makes a missing one again on its next view. A write under way finished before the
	// shutdown check above (and goes through a .tmp rename), so no half-written file is left.
	for (int i = 0; i < pendingPngCount; i++)
		SDL_FreeSurface(pendingPngs[i].surface);
	pendingPngCount = 0;
	return 0;
}

static bool ensureStarted(void) {
	if (worker)
		return true;
	if (!mutex)
		mutex = SDL_CreateMutex();
	if (!cond)
		cond = SDL_CreateCond();
	if (!mutex || !cond)
		return false;
	SDL_AtomicSet(&shutdownFlag, 0);
	worker = SDL_CreateThread(workerMain, "HomeArtWorker", NULL);
	if (!worker)
		fprintf(stderr, "homeart: failed to create worker thread\n");
	return worker != NULL;
}

///////////////////////////////////////
// Cache (UI thread)

// Each kind evicts within its own pool: [first, first + count).
static void poolFor(int kind, int* first, int* count) {
	if (boxartKind(kind) || kind == KIND_BOXPH) {
		*first = POOL_PICTURE_SIZE;
		*count = POOL_BOXART_SIZE;
	} else if (kind == KIND_BACKDROP) {
		*first = POOL_PICTURE_SIZE + POOL_BOXART_SIZE;
		*count = POOL_BACKDROP_SIZE;
	} else {
		*first = 0;
		*count = POOL_PICTURE_SIZE;
	}
}

static HomeArtState lookup(int kind, const char* rom, const char* preview, int w, int h, int radius,
						   SDL_Surface** out, int* ox, int* oy) {
	lastGen = 0;
	if (out)
		*out = NULL;
	if (ox)
		*ox = 0;
	if (oy)
		*oy = 0;
	if (!rom || !rom[0] || w <= 0 || h <= 0 || !ensureStarted())
		return HOMEART_NONE;
	if (!preview)
		preview = "";

	SDL_LockMutex(mutex);
	Slot* hit = NULL;
	Slot* victim = NULL;
	int first, count;
	poolFor(kind, &first, &count);
	for (int i = first; i < first + count; i++) {
		Slot* s = &slots[i];
		if (!s->used) {
			if (!victim || victim->used)
				victim = s;
			continue;
		}
		if (s->kind == kind && s->w == w && s->h == h && s->radius == radius && !strcmp(s->rom, rom) &&
			!strcmp(s->preview, preview)) {
			hit = s;
			break;
		}
		if (!victim || (victim->used && s->lru < victim->lru))
			victim = s;
	}
	if (!hit) {
		hit = victim;
		if (hit->surface) {
			PLAT_freeSurfaceTexture(hit->surface); // a Grid draws pictures as GPU sprites (UI thread: here)
			SDL_FreeSurface(hit->surface);
		}
		*hit = (Slot){.used = true, .kind = kind, .w = w, .h = h, .radius = radius, .state = HOMEART_LOADING, .queued = true, .gen = ++genCounter};
		snprintf(hit->rom, sizeof(hit->rom), "%s", rom);
		snprintf(hit->preview, sizeof(hit->preview), "%s", preview);
		SDL_CondSignal(cond);
	}
	hit->lru = ++lruCounter;
	lastGen = hit->gen;
	HomeArtState state = hit->state;
	if (state == HOMEART_READY) {
		if (out)
			*out = hit->surface;
		if (ox)
			*ox = hit->ox;
		if (oy)
			*oy = hit->oy;
		if (boxartKind(kind))
			lastDrawn = hit->drawn;
	}
	SDL_UnlockMutex(mutex);
	return state;
}

HomeArtState HomeArt_continue(const char* rom_path, const char* preview_path, int w, int h, int radius_px,
							  SDL_Surface** out) {
	return lookup(KIND_CONTINUE, rom_path, preview_path, w, h, radius_px, out, NULL, NULL);
}

HomeArtState HomeArt_tile(const char* rom_path, HomeArtTile tile, int w, int h, SDL_Surface** out) {
	int kind = (tile == HOMEART_TILE_LANDSCAPE) ? KIND_PIN_LANDSCAPE : KIND_PIN_SQUARE;
	return lookup(kind, rom_path, NULL, w, h, 0, out, NULL, NULL);
}

HomeArtState HomeArt_card(const char* rom_path, int car_art, int w, int h, int radius_px, SDL_Surface** out) {
	int kind = car_art == CAROUSEL_ART_PORTRAIT	   ? KIND_CARD_PORTRAIT
			   : car_art == CAROUSEL_ART_LANDSCAPE ? KIND_CARD_LANDSCAPE
												   : KIND_CARD_SQUARE;
	return lookup(kind, rom_path, NULL, w, h, radius_px, out, NULL, NULL);
}

HomeArtState HomeArt_boxart(const char* rom_path, int art, int w, int h, SDL_Surface** out, int* ox, int* oy) {
	int kind = art == CAROUSEL_ART_BOX2D   ? KIND_BOXART_2D
			   : art == CAROUSEL_ART_WHEEL ? KIND_WHEEL
			   : art == CAROUSEL_ART_MIX   ? KIND_MIX
										   : KIND_BOXART;
	return lookup(kind, rom_path, NULL, w, h, 0, out, ox, oy);
}

int HomeArt_boxartKind(void) {
	return lastDrawn;
}

HomeArtState HomeArt_boxPlaceholder(const char* rom_path, int w, int h, SDL_Surface** out) {
	return lookup(KIND_BOXPH, rom_path, NULL, w, h, 0, out, NULL, NULL);
}

HomeArtState HomeArt_backdrop(const char* rom_path, int screen_w, int screen_h, SDL_Surface** out) {
	return lookup(KIND_BACKDROP, rom_path, NULL, screen_w, screen_h, 0, out, NULL, NULL);
}

unsigned HomeArt_lastGen(void) {
	return lastGen;
}

unsigned HomeArt_changes(void) {
	return (unsigned)SDL_AtomicGet(&changes);
}

bool HomeArt_checkAsyncLoaded(void) {
	return SDL_AtomicCAS(&loadedFlag, 1, 0);
}

void HomeArt_forget(const char* rom_path) {
	if (!rom_path || !mutex)
		return;
	SDL_LockMutex(mutex);
	for (int i = 0; i < HOMEART_CACHE_SIZE; i++) {
		Slot* s = &slots[i];
		if (!s->used || strcmp(s->rom, rom_path) != 0)
			continue;
		if (s->surface) {
			PLAT_freeSurfaceTexture(s->surface);
			SDL_FreeSurface(s->surface);
		}
		s->surface = NULL;
		s->used = false; // a result the worker is still building is dropped (its slot no longer matches)
		s->gen = ++genCounter;
	}
	SDL_UnlockMutex(mutex);
	SDL_AtomicIncRef(&changes);
}

void HomeArt_dropPlaceholders(const char* rom_path) {
	if (!rom_path)
		return;
	char seed[MAX_PATH], path[MAX_PATH];
	placeholderSeed(rom_path, false, seed, path);
	unlink(path);
	placeholderSeed(rom_path, true, seed, path);
	unlink(path);
}

// Refresh games: art may have been copied onto the card since, and a game without any was cached as its abstract
// picture (or a miss), so every picture is built again on its next view.
void HomeArt_forgetAll(void) {
	if (!mutex)
		return;
	SDL_LockMutex(mutex);
	for (int i = 0; i < HOMEART_CACHE_SIZE; i++) {
		Slot* s = &slots[i];
		if (!s->used)
			continue;
		if (s->surface) {
			PLAT_freeSurfaceTexture(s->surface);
			SDL_FreeSurface(s->surface);
		}
		s->surface = NULL;
		s->used = false;
		s->gen = ++genCounter;
	}
	SDL_UnlockMutex(mutex);
	SDL_AtomicIncRef(&changes);
}

///////////////////////////////////////
// Drained copies (UI thread only)

// Unselected pictures drawn as GPU sprites (a Grid tile's, a Carousel tile's, a Backdrop box): a Grid screen and the
// rows on each side of a Carousel or Backdrop. Each copy is made once (a pass over its pixels) and kept until evicted.
#define DRAINED_MAX 32

typedef struct {
	const SDL_Surface* src;
	unsigned gen, lru;
	int w, h, level;
	SDL_Surface* surf;
} DrainedSlot;

static DrainedSlot drained[DRAINED_MAX];
static unsigned drained_clock = 0;

static void drainedFree(void) {
	for (int i = 0; i < DRAINED_MAX; i++) {
		GFX_freeSurfaceAndTexture(drained[i].surf);
		drained[i] = (DrainedSlot){0};
	}
}

SDL_Surface* HomeArt_drained(SDL_Surface* pic, unsigned gen, int level) {
	if (!pic || pic->w <= 0 || pic->h <= 0)
		return NULL;
	DrainedSlot* victim = &drained[0];
	for (int i = 0; i < DRAINED_MAX; i++) {
		DrainedSlot* d = &drained[i];
		if (d->surf && d->src == pic && d->gen == gen && d->w == pic->w && d->h == pic->h && d->level == level) {
			d->lru = ++drained_clock;
			return d->surf;
		}
		if (!d->surf ? victim->surf != NULL : (victim->surf && d->lru < victim->lru))
			victim = d;
	}
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, pic->w, pic->h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_BlendMode bm;
	SDL_GetSurfaceBlendMode(pic, &bm);
	SDL_SetSurfaceBlendMode(pic, SDL_BLENDMODE_NONE); // a plain copy, its alpha with it
	SDL_BlitSurface(pic, NULL, s, NULL);
	SDL_SetSurfaceBlendMode(pic, bm);
	SDL_SetSurfaceBlendMode(s, bm);
	HomeArt_drain(s->pixels, s->w, s->h, s->pitch / 4, level);
	GFX_freeSurfaceAndTexture(victim->surf);
	*victim = (DrainedSlot){.src = pic, .gen = gen, .lru = ++drained_clock, .w = pic->w, .h = pic->h, .level = level, .surf = s};
	return s;
}

void HomeArt_quit(void) {
	drainedFree();
	if (worker) {
		SDL_LockMutex(mutex);
		SDL_AtomicSet(&shutdownFlag, 1);
		SDL_CondSignal(cond);
		SDL_UnlockMutex(mutex);
		SDL_WaitThread(worker, NULL);
		worker = NULL;
	}
	for (int i = 0; i < HOMEART_CACHE_SIZE; i++) {
		if (slots[i].surface) {
			PLAT_freeSurfaceTexture(slots[i].surface);
			SDL_FreeSurface(slots[i].surface);
		}
		slots[i] = (Slot){0};
	}
	lruCounter = 0;
	if (cond) {
		SDL_DestroyCond(cond);
		cond = NULL;
	}
	if (mutex) {
		SDL_DestroyMutex(mutex);
		mutex = NULL;
	}
	SDL_AtomicSet(&loadedFlag, 0);
}

///////////////////////////////////////
// Continue entry

Entry* Home_continueEntry(void) {
	return Recents_firstRom();
}

///////////////////////////////////////
// The Home List's background (the thumbnail loader's pictures)

// HOMEART_LIST_PREFIX paths (homeart_model.h): never a file's path (a control character leads)
void HomeArt_listPath(const char* rom_path, const char* preview_path, char* out, size_t size) {
	out[0] = '\0';
	if (!rom_path || !rom_path[0])
		return;
	if (preview_path && preview_path[0] && HomeArt_listPathCont(preview_path, rom_path, out, size))
		return;
	// hero -> landscape -> scraped screenshot -> root .media picture (Ports) -> .p8.png cart's label
	if (ROM_findBackgroundArt(rom_path, out, size))
		return;
	HomeArt_listPathAbs(rom_path, out, size);
}

bool HomeArt_isListPath(const char* path) {
	return path && strncmp(path, HOMEART_LIST_PREFIX, sizeof(HOMEART_LIST_PREFIX) - 1) == 0;
}

// The abstract picture: its PNG when Grid or the Carousel made it already, else rendered here (not saved: the Home
// art worker owns the writes).
static SDL_Surface* listAbstract(const char* rom) {
	char seed[MAX_PATH], path[MAX_PATH];
	placeholderSeed(rom, false, seed, path);
	SDL_Surface* s = loadArgb(path);
	if (s)
		return s;
	s = SDL_CreateRGBSurfaceWithFormat(0, PLACEHOLDER_W, PLACEHOLDER_H, 32, SDL_PIXELFORMAT_ARGB8888);
	if (s)
		PlaceholderArt_render(s->pixels, s->w, s->h, s->pitch / 4, seed);
	return s;
}

SDL_Surface* HomeArt_loadListPath(const char* path) {
	char preview[MAX_PATH];
	const char* rom = NULL;
	HomeArtListKind kind = HomeArt_parseListPath(path, preview, sizeof(preview), &rom);
	if (kind == HOMEART_LIST_ABS)
		return listAbstract(rom);
	if (kind != HOMEART_LIST_CONT)
		return NULL;
	// Continue's resume frame without its letterbox (as HomeArt_continue's); a black one gives way to the screenshot,
	// then the abstract picture
	SDL_Surface* src = loadArgb(preview);
	if (src) {
		SDL_LockSurface(src);
		HomeArtRect keep = HomeArt_trimLetterbox(src->pixels, src->w, src->h, src->pitch / 4);
		bool blank = HomeArt_isBlankFrame(src->pixels, keep, src->pitch / 4);
		SDL_UnlockSurface(src);
		if (!blank && keep.w > 0 && keep.h > 0) {
			if (keep.x == 0 && keep.y == 0 && keep.w == src->w && keep.h == src->h)
				return src;
			SDL_Surface* cut = SDL_CreateRGBSurfaceWithFormat(0, keep.w, keep.h, 32, SDL_PIXELFORMAT_ARGB8888);
			if (cut) {
				SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
				SDL_BlitSurface(src, &(SDL_Rect){keep.x, keep.y, keep.w, keep.h}, cut, NULL);
			}
			SDL_FreeSurface(src);
			return cut;
		}
		SDL_FreeSurface(src);
	}
	char shot[MAX_PATH];
	ROM_findBackgroundArt(rom, shot, sizeof(shot));
	src = loadArgb(shot);
	return src ? src : listAbstract(rom);
}
