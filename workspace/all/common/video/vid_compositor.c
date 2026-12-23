/////////////////////////////////////////////////////////////////////////////////////////
// File: common/video/vid_compositor.c
// Multi-layer compositor, GPU sprite batching, texture cache, row-hash uploads,
// scrolling marquee, and layer transitions.
/////////////////////////////////////////////////////////////////////////////////////////

#include "vid_internal.h"
#include "ui/ui_scroll_fade.h"
#include "ui/ui_accent.h"

#include <stdlib.h>
#include <string.h>

// Per-layer content tracking: layer_has_content[n] is false while
// target_layer<n> is known to be fully transparent (cleared and not drawn on
// since), letting the flip paths skip compositing it. During list browsing 3
// of the 5 layers are typically empty — real GPU fill-rate savings at 60fps.
// Every site that renders INTO a layer texture must mark it below; start true
// (textures begin with undefined content until the first clear).
static bool layer_has_content[6] = {true, true, true, true, true, true};

void VID_markLayersUndefined(void) {
	for (int i = 0; i < 6; i++)
		layer_has_content[i] = true;
}
// Per-layer write count: bumped by every clear of a layer with content and every draw onto it, so a caller that
// uploads a layer can tell whether anything else has touched it since (PLAT_layerSerial).
static unsigned layer_serial[6];

unsigned PLAT_layerSerial(int layer) {
	return layer >= 1 && layer <= 5 ? layer_serial[layer] : 0;
}

// The background layer's art (PLAT_setLayerArt): a caller-owned texture blended over layer 1 as part of it, so anything
// that clears or draws on layer 1 drops it too (the caller sets it again with the layer it rebuilds).
static SDL_Texture* layer1_art = NULL;
static SDL_Rect layer1_art_dst;

static void layerTouched(int layer) {
	if (layer < 1 || layer > 5)
		return;
	layer_serial[layer]++;
	if (layer == 1)
		layer1_art = NULL;
}

void PLAT_setLayerArt(SDL_Texture* tex, const SDL_Rect* dst) {
	layer1_art = tex && dst ? tex : NULL;
	if (layer1_art)
		layer1_art_dst = *dst;
}

// ---- GPU sprites (api.h) ----
// Two lists: the sprites over the screen layer, and the few under it (a Backdrop game list's full-screen picture,
// which then shows through the screen's transparent body). Both are cleared together by PLAT_spritesClear.
#define MAX_SPRITES 128
#define MAX_UNDER_SPRITES 8
typedef struct {
	SDL_Texture* tex;
	SDL_Rect src, dst, clip;
	bool has_src, has_clip;
	bool opaque; // PLAT_spriteAddUnderOpaque: drawn without blending, covering what is under it
	Uint8 alpha;
	SDL_Color tint; // a colour mod (PLAT_spriteAddShaded, PLAT_spriteAddTinted): white = the texture's own colours
} Sprite;
static Sprite sprites[MAX_SPRITES];
static int sprite_count = 0;
static Sprite under_sprites[MAX_UNDER_SPRITES];
static int under_count = 0;
// The scroll fade (PLAT_spriteFadeBegin/End): the over-screen sprites [from, to) fade out toward the outer edge of
// either band (rows top_y .. top_y + top_h, faded toward top_y; bottom_y - bottom_h .. bottom_y, toward bottom_y; a
// band 0 tall is none) at UI_scrollFadeKeep's alpha. to < 0: begun, not ended (nothing fades yet).
static struct {
	int from, to;
	int top_y, top_h, bottom_y, bottom_h;
	int curve; // UIFadeCurve
} sprite_fade = {0, -1};

void PLAT_spritesClear(void) {
	sprite_count = 0;
	under_count = 0;
	sprite_fade.from = 0, sprite_fade.to = -1;
}

void PLAT_spriteFadeBegin(void) {
	sprite_fade.from = sprite_count;
	sprite_fade.to = -1;
}

void PLAT_spriteFadeEnd(int top_y, int top_h, int bottom_y, int bottom_h, int curve) {
	sprite_fade.to = sprite_count;
	sprite_fade.top_y = top_y, sprite_fade.top_h = top_h > 0 ? top_h : 0;
	sprite_fade.bottom_y = bottom_y, sprite_fade.bottom_h = bottom_h > 0 ? bottom_h : 0;
	sprite_fade.curve = curve;
}

static void spriteAddTo(Sprite* list, int* count, int max, SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* dst,
						Uint8 alpha, const SDL_Rect* clip) {
	if (!tex || !dst || alpha == 0 || *count >= max)
		return;
	Sprite* s = &list[(*count)++];
	s->tex = tex;
	s->has_src = src != NULL;
	if (src)
		s->src = *src;
	s->dst = *dst;
	s->has_clip = clip != NULL;
	if (clip)
		s->clip = *clip;
	s->opaque = false;
	s->alpha = alpha;
	s->tint = (SDL_Color){255, 255, 255, 255};
}

void PLAT_spriteAdd(SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* dst, Uint8 alpha, const SDL_Rect* clip) {
	spriteAddTo(sprites, &sprite_count, MAX_SPRITES, tex, src, dst, alpha, clip);
}

void PLAT_spriteAddTinted(SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* dst, Uint8 alpha, SDL_Color tint,
						  const SDL_Rect* clip) {
	int n = sprite_count;
	spriteAddTo(sprites, &sprite_count, MAX_SPRITES, tex, src, dst, alpha, clip);
	if (sprite_count > n)
		sprites[n].tint = (SDL_Color){tint.r, tint.g, tint.b, 255};
}

void PLAT_spriteAddShaded(SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* dst, Uint8 alpha, Uint8 shade,
						  const SDL_Rect* clip) {
	PLAT_spriteAddTinted(tex, src, dst, alpha, (SDL_Color){shade, shade, shade, 255}, clip);
}

void PLAT_spriteAddUnder(SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* dst, Uint8 alpha,
						 const SDL_Rect* clip) {
	spriteAddTo(under_sprites, &under_count, MAX_UNDER_SPRITES, tex, src, dst, alpha, clip);
}

void PLAT_spriteAddUnderOpaque(SDL_Texture* tex, const SDL_Rect* dst) {
	int n = under_count;
	spriteAddTo(under_sprites, &under_count, MAX_UNDER_SPRITES, tex, NULL, dst, 255, NULL);
	if (under_count > n)
		under_sprites[n].opaque = true;
}

// A texture about to be destroyed leaves both lists: they are drawn again by every composite until the next clear
// (an idle flip between frames included), and a cache may evict a surface after its sprite was added.
static void spritesForget(SDL_Texture* t) {
	int n = 0, from = sprite_fade.from, to = sprite_fade.to;
	for (int i = 0; i < sprite_count; i++) {
		if (sprites[i].tex != t) {
			sprites[n++] = sprites[i];
			continue;
		}
		// the fade's range closes over the gap
		if (i < sprite_fade.from)
			from--;
		if (i < sprite_fade.to)
			to--;
	}
	sprite_count = n;
	sprite_fade.from = from, sprite_fade.to = to;
	n = 0;
	for (int i = 0; i < under_count; i++)
		if (under_sprites[i].tex != t)
			under_sprites[n++] = under_sprites[i];
	under_count = n;
}

void PLAT_spriteRemove(SDL_Texture* tex) {
	if (tex)
		spritesForget(tex);
}

SDL_Texture* PLAT_textureForSurface(SDL_Surface* s) {
	if (!s || !vid.renderer)
		return NULL;
	if (s->userdata)
		return (SDL_Texture*)s->userdata;
	SDL_Texture* t = SDL_CreateTextureFromSurface(vid.renderer, s);
	if (!t)
		return NULL;
	SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
	s->userdata = t;
	return t;
}

void PLAT_freeSurfaceTexture(SDL_Surface* s) {
	if (s && s->userdata) {
		spritesForget((SDL_Texture*)s->userdata);
		SDL_DestroyTexture((SDL_Texture*)s->userdata);
		s->userdata = NULL;
	}
}

SDL_Texture* PLAT_textureFromSurface(SDL_Surface* s) {
	if (!s || !vid.renderer)
		return NULL;
	SDL_Texture* t = SDL_CreateTextureFromSurface(vid.renderer, s);
	if (t)
		SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
	return t;
}

SDL_Texture* PLAT_textureCreate(int w, int h) {
	if (w <= 0 || h <= 0 || !vid.renderer)
		return NULL;
	SDL_Texture* t = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
	if (t)
		SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
	return t;
}

void PLAT_textureUpdateRows(SDL_Texture* t, SDL_Surface* s, int y, int h) {
	if (!t || !s || s->format->format != SDL_PIXELFORMAT_ARGB8888)
		return;
	if (y < 0)
		h += y, y = 0;
	if (y + h > s->h)
		h = s->h - y;
	if (h <= 0)
		return;
	SDL_UpdateTexture(t, &(SDL_Rect){0, y, s->w, h}, (const Uint8*)s->pixels + y * s->pitch, s->pitch);
}

SDL_Texture* PLAT_targetCreate(int w, int h) {
	if (w <= 0 || h <= 0 || !vid.renderer)
		return NULL;
	SDL_Texture* t = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
	if (t)
		SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE); // opaque: begun as black, drawn into with blending
	return t;
}

void PLAT_targetBegin(SDL_Texture* t) {
	if (!t || !vid.renderer)
		return;
	SDL_SetRenderTarget(vid.renderer, t);
	SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 255);
	SDL_RenderClear(vid.renderer);
}

void PLAT_targetDraw(SDL_Texture* tex, const SDL_Rect* dst, Uint8 alpha) {
	if (!tex || !vid.renderer || alpha == 0)
		return;
	SDL_BlendMode bm;
	SDL_GetTextureBlendMode(tex, &bm);
	SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
	SDL_SetTextureAlphaMod(tex, alpha);
	SDL_RenderCopy(vid.renderer, tex, NULL, dst);
	SDL_SetTextureBlendMode(tex, bm);
}

void PLAT_targetEnd(void) {
	if (vid.renderer)
		SDL_SetRenderTarget(vid.renderer, NULL);
}

void PLAT_freeTexture(SDL_Texture* t) {
	if (!t)
		return;
	spritesForget(t);
	if (t == layer1_art)
		layer1_art = NULL;
	SDL_DestroyTexture(t);
}

void PLAT_textureRefresh(SDL_Surface* s) {
	if (s && s->userdata)
		SDL_UpdateTexture((SDL_Texture*)s->userdata, NULL, s->pixels, s->pitch);
}

// One axis of cutting a copy to its visible span [v, v + vl): the source's offset *so and length *sl from the
// destination's dd and dl (exact on an axis the copy doesn't scale).
static void cutAxis(int* so, int* sl, int dd, int dl, int v, int vl) {
	int a = (v - dd) * *sl / dl, b = ((v + vl - dd) * *sl + dl - 1) / dl;
	*so += a, *sl = b - a;
}

// A sprite's copy to d, clipped to clip (output px). The software renderer loses a texture for good once it scales a
// copy its clip cuts (SDL3's SDL_BlitSurfaceClippedScaled offsets the pixels of the texture's surface, which its first
// blit RLE-encoded: none, and none after), so there a scaled copy is cut to the clip here instead.
static void spriteCopy(SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* d, const SDL_Rect* clip) {
	SDL_Rect s = {0, 0, 0, 0}, v;
	if (src)
		s = *src;
	else
		SDL_QueryTexture(tex, NULL, NULL, &s.w, &s.h);
	if (vid.software && (s.w != d->w || s.h != d->h) && SDL_IntersectRect(d, clip, &v) && !SDL_RectEquals(&v, d)) {
		cutAxis(&s.x, &s.w, d->x, d->w, v.x, v.w);
		cutAxis(&s.y, &s.h, d->y, d->h, v.y, v.h);
		SDL_RenderCopy(vid.renderer, tex, &s, &v);
		return;
	}
	SDL_RenderCopy(vid.renderer, tex, src, d);
}

// One sprite's copy under the scroll fade: its rows (inside clip c, output px) in runs of one alpha, each run's rows
// clipped out and drawn at the sprite's alpha times what the fade keeps of them (UI_scrollFadeKeep, its band's rows in
// screen px scaled by sy); a run kept at 0 is skipped. Only the few sprites reaching into a band (an edge row's text,
// a name) come here, and only their band rows are split (one copy a px row there): no offscreen pass for a DstIn mask.
static void drawSpriteFaded(const Sprite* s, const SDL_Rect* d, const SDL_Rect* c, float sy) {
	int y0 = d->y > c->y ? d->y : c->y;
	int y1 = d->y + d->h < c->y + c->h ? d->y + d->h : c->y + c->h;
	int ty = (int)(sprite_fade.top_y * sy), th = (int)(sprite_fade.top_h * sy + 0.5f);
	int by = (int)(sprite_fade.bottom_y * sy), bh = (int)(sprite_fade.bottom_h * sy + 0.5f);
	for (int y = y0; y < y1;) {
		// this row's keep, and how far it runs: to the next band edge outside a band, a px row inside one
		int keep = 255, run_end = y1;
		if (th > 0 && y >= ty && y < ty + th)
			keep = UI_scrollFadeKeep(y - ty, th, (UIFadeCurve)sprite_fade.curve), run_end = y + 1;
		else if (bh > 0 && y >= by - bh && y < by)
			keep = UI_scrollFadeKeep(by - 1 - y, bh, (UIFadeCurve)sprite_fade.curve), run_end = y + 1;
		else {
			if (th > 0 && y < ty && ty < run_end)
				run_end = ty;
			if (bh > 0 && y < by - bh && by - bh < run_end)
				run_end = by - bh;
		}
		Uint8 a = (Uint8)((s->alpha * keep + 127) / 255);
		if (a > 0) {
			SDL_Rect r = {c->x, y, c->w, run_end - y};
			SDL_RenderSetClipRect(vid.renderer, &r);
			SDL_SetTextureAlphaMod(s->tex, a);
			spriteCopy(s->tex, s->has_src ? &s->src : NULL, d, &r);
		}
		y = run_end;
	}
}

// Whether sprite s (output rect d, clipped to c) reaches into a band of the scroll fade.
static bool spriteInFade(const SDL_Rect* d, const SDL_Rect* c, float sy) {
	int y0 = d->y > c->y ? d->y : c->y;
	int y1 = d->y + d->h < c->y + c->h ? d->y + d->h : c->y + c->h;
	int ty = (int)(sprite_fade.top_y * sy), th = (int)(sprite_fade.top_h * sy + 0.5f);
	int by = (int)(sprite_fade.bottom_y * sy), bh = (int)(sprite_fade.bottom_h * sy + 0.5f);
	return (th > 0 && y0 < ty + th && y1 > ty) || (bh > 0 && y0 < by && y1 > by - bh);
}

// screen px to output px (the window is the screen's size on our devices: 1, but kept exact if it is not). faded: the
// over-screen list, whose scroll fade's range applies.
static void drawSpriteList(const Sprite* list, int count, bool faded) {
	if (count == 0 || !vid.screen)
		return;
	int ow = 0, oh = 0;
	SDL_GetRendererOutputSize(vid.renderer, &ow, &oh);
	float sx = vid.screen->w > 0 ? (float)ow / vid.screen->w : 1.0f;
	float sy = vid.screen->h > 0 ? (float)oh / vid.screen->h : 1.0f;
	bool unit = ow == vid.screen->w && oh == vid.screen->h;
	for (int i = 0; i < count; i++) {
		const Sprite* s = &list[i];
		SDL_Rect d = s->dst, c = s->clip;
		if (!unit) {
			d = (SDL_Rect){(int)(d.x * sx), (int)(d.y * sy), (int)(d.w * sx + 0.5f), (int)(d.h * sy + 0.5f)};
			c = (SDL_Rect){(int)(c.x * sx), (int)(c.y * sy), (int)(c.w * sx + 0.5f), (int)(c.h * sy + 0.5f)};
		}
		SDL_RenderSetClipRect(vid.renderer, s->has_clip ? &c : NULL);
		SDL_SetTextureAlphaMod(s->tex, s->alpha);
		SDL_BlendMode bm = SDL_BLENDMODE_BLEND;
		if (s->opaque) {
			SDL_GetTextureBlendMode(s->tex, &bm);
			SDL_SetTextureBlendMode(s->tex, SDL_BLENDMODE_NONE);
		}
		bool tinted = s->tint.r != 255 || s->tint.g != 255 || s->tint.b != 255;
		if (tinted)
			SDL_SetTextureColorMod(s->tex, s->tint.r, s->tint.g, s->tint.b);
		SDL_Rect whole = {0, 0, ow, oh};
		if (faded && i >= sprite_fade.from && i < sprite_fade.to &&
			spriteInFade(&d, s->has_clip ? &c : &whole, sy))
			drawSpriteFaded(s, &d, s->has_clip ? &c : &whole, sy);
		else
			spriteCopy(s->tex, s->has_src ? &s->src : NULL, &d, s->has_clip ? &c : &whole);
		if (tinted)
			SDL_SetTextureColorMod(s->tex, 255, 255, 255);
		if (s->opaque)
			SDL_SetTextureBlendMode(s->tex, bm);
	}
	SDL_RenderSetClipRect(vid.renderer, NULL);
}

#define UPLOAD_BANDS 4
static int upload_band_y[UPLOAD_BANDS], upload_band_h[UPLOAD_BANDS];
static int upload_band_n = 0;

void PLAT_setUploadBands(const int* y, const int* h, int n) {
	if (n > UPLOAD_BANDS)
		n = UPLOAD_BANDS;
	upload_band_n = n > 0 && y && h ? n : 0;
	for (int i = 0; i < upload_band_n; i++)
		upload_band_y[i] = y[i], upload_band_h[i] = h[i];
}

void VID_resetUploadBands(void) {
	upload_band_n = 0;
}

// The band rows as last uploaded (a copy per band), so a band whose pixels didn't change since (the bars, through a
// slide) isn't uploaded again. Invalid after a whole-screen upload, which doesn't keep a copy.
static Uint8* band_shadow[UPLOAD_BANDS];
static size_t band_shadow_size[UPLOAD_BANDS];
static int band_shadow_y[UPLOAD_BANDS] = {-1, -1, -1, -1}, band_shadow_h[UPLOAD_BANDS];

// A hash per screen row as the texture last got it, so a whole-screen flip uploads only the rows that changed since (a
// List step: the pill's rows and the text it moves over, not the 3 MB screen, ~10 ms on the Brick). A hash, not a
// copy: the screen is read once (no second 3 MB read, no copy back), which is what keeps the check cheaper than the
// upload it saves. Invalid after anything else writes the texture (the bands, a core's frame, a resize).
static Uint64* row_hash = NULL;
static int row_hash_n = 0;
static bool screen_shadow_valid = false;

void VID_bandShadowInvalidate(void) {
	for (int b = 0; b < UPLOAD_BANDS; b++)
		band_shadow_y[b] = -1;
	screen_shadow_valid = false;
}

// 64-bit FNV-1a over a row's 8-byte words in four interleaved lanes (independent multiply chains the core overlaps, so
// the hash keeps up with the memory reads), folded at the end: a changed pixel changes it, except with odds of about
// 2^-64.
static inline Uint64 rowHash(const Uint8* row, int bytes) {
	const Uint64 P = 0x100000001b3ULL;
	Uint64 a = 0xcbf29ce484222325ULL, b = a ^ 1, c = a ^ 2, d = a ^ 3;
	int n = bytes / 32;
	for (int i = 0; i < n; i++) {
		Uint64 w[4];
		memcpy(w, row + i * 32, 32); // aligned loads, no aliasing through the pixel type
		a = (a ^ w[0]) * P;
		b = (b ^ w[1]) * P;
		c = (c ^ w[2]) * P;
		d = (d ^ w[3]) * P;
	}
	for (int i = n * 32; i + 8 <= bytes; i += 8) { // a width not a multiple of 8 px
		Uint64 w;
		memcpy(&w, row + i, 8);
		a = (a ^ w) * P;
	}
	return (((a * P) ^ b) * P ^ c) * P ^ d;
}

// A whole-screen upload of only the rows whose hash changed (runs of them, a few rows of gap merged in so a pill's two
// edges go as one update). Falls back to one whole upload when the hashes aren't valid.
// Every DIFF_SAMPLE_STEP-th row is hashed first: when most of those changed (a Home or Grid scroll, a transition, the
// Game Switcher, minarch's menus), so did most of the screen, and the rest isn't read: one whole upload, with only the
// sampled rows' hashes kept current (row_hash_partial). Such frames then cost an eighth of the hashing, and the first
// frame after them that changes little uploads the whole screen once more and hashes the rows left stale.
#define DIFF_MERGE_ROWS 8
#define DIFF_SAMPLE_STEP 8
static bool row_hash_partial = false; // only the sampled rows' hashes are current
static void uploadChangedRows(void) {
	SDL_Surface* s = vid.screen;
	int row_bytes = s->w * 4;
	if (row_hash_n != s->h) {
		free(row_hash);
		row_hash = malloc(sizeof(Uint64) * s->h);
		row_hash_n = row_hash ? s->h : 0;
		screen_shadow_valid = false;
	}
	if (!screen_shadow_valid || !row_hash) {
		SDL_UpdateTexture(vid.stream_layer1, NULL, s->pixels, s->pitch);
		for (int b = 0; b < UPLOAD_BANDS; b++)
			band_shadow_y[b] = -1;
		if (row_hash) {
			for (int y = 0; y < s->h; y++)
				row_hash[y] = rowHash((const Uint8*)s->pixels + y * s->pitch, row_bytes);
			screen_shadow_valid = true;
			row_hash_partial = false;
		}
		return;
	}
	// the sampled rows' hashes (stored below, reused by the diff so no row is hashed twice)
	int samples = (s->h + DIFF_SAMPLE_STEP - 1) / DIFF_SAMPLE_STEP, sampled_changed = 0;
	Uint64 sample[samples];
	for (int i = 0; i < samples; i++) {
		int y = i * DIFF_SAMPLE_STEP;
		sample[i] = rowHash((const Uint8*)s->pixels + y * s->pitch, row_bytes);
		sampled_changed += sample[i] != row_hash[y];
	}
	if (sampled_changed * 2 > samples || row_hash_partial) {
		// most of the screen changed (or the rows between the samples are stale): all of it goes up
		SDL_UpdateTexture(vid.stream_layer1, NULL, s->pixels, s->pitch);
		for (int b = 0; b < UPLOAD_BANDS; b++)
			band_shadow_y[b] = -1;
		for (int i = 0; i < samples; i++)
			row_hash[i * DIFF_SAMPLE_STEP] = sample[i];
		row_hash_partial = sampled_changed * 2 > samples;
		if (!row_hash_partial) // little changed: the stale rows hashed now, so the next frame diffs again
			for (int y = 0; y < s->h; y++)
				if (y % DIFF_SAMPLE_STEP)
					row_hash[y] = rowHash((const Uint8*)s->pixels + y * s->pitch, row_bytes);
		return;
	}
	int run_start = -1, last_changed = -1;
	for (int y = 0; y <= s->h; y++) {
		bool changed = false;
		if (y < s->h) {
			Uint64 h = y % DIFF_SAMPLE_STEP ? rowHash((const Uint8*)s->pixels + y * s->pitch, row_bytes)
											: sample[y / DIFF_SAMPLE_STEP];
			changed = h != row_hash[y];
			row_hash[y] = h;
		}
		if (changed) {
			if (run_start < 0)
				run_start = y;
			last_changed = y;
			continue;
		}
		// a run ends once the gap since its last changed row is too wide to merge (or at the bottom)
		if (run_start >= 0 && (y == s->h || y - last_changed > DIFF_MERGE_ROWS)) {
			int h = last_changed + 1 - run_start;
			const Uint8* rows = (const Uint8*)s->pixels + run_start * s->pitch;
			SDL_UpdateTexture(vid.stream_layer1, &(SDL_Rect){0, run_start, s->w, h}, rows, s->pitch);
			run_start = -1;
		}
	}
	for (int b = 0; b < UPLOAD_BANDS; b++)
		band_shadow_y[b] = -1; // the bands' copies may be stale now
}

// The screen into its texture: all of it, or just the bands set for this flip that changed (the screen's size kept).
void VID_uploadScreen(bool size_kept) {
	int n = upload_band_n;
	upload_band_n = 0;
	if (!size_kept) {
		SDL_UpdateTexture(vid.stream_layer1, NULL, vid.screen->pixels, vid.screen->pitch);
		VID_bandShadowInvalidate();
		return;
	}
	if (n <= 0) {
		uploadChangedRows();
		return;
	}
	screen_shadow_valid = false; // the bands go up from their own copies below
	for (int i = 0; i < n; i++) {
		int y = upload_band_y[i], h = upload_band_h[i];
		if (y < 0)
			h += y, y = 0;
		if (y + h > vid.screen->h)
			h = vid.screen->h - y;
		if (h <= 0)
			continue;
		const Uint8* rows = (const Uint8*)vid.screen->pixels + y * vid.screen->pitch;
		size_t bytes = (size_t)h * vid.screen->pitch;
		if (band_shadow_y[i] == y && band_shadow_h[i] == h && band_shadow[i] && memcmp(band_shadow[i], rows, bytes) == 0)
			continue; // what the texture already holds
		SDL_Rect r = {0, y, vid.screen->w, h};
		SDL_UpdateTexture(vid.stream_layer1, &r, rows, vid.screen->pitch);
		if (band_shadow_size[i] < bytes) {
			free(band_shadow[i]);
			band_shadow[i] = malloc(bytes);
			band_shadow_size[i] = band_shadow[i] ? bytes : 0;
		}
		if (band_shadow[i]) {
			memcpy(band_shadow[i], rows, bytes);
			band_shadow_y[i] = y, band_shadow_h[i] = h;
		} else {
			band_shadow_y[i] = -1;
		}
	}
}

// Rows [y, y + h) of the screen texture
static void drawScreenRows(int y, int h, int ow, float sy) {
	if (y < 0)
		h += y, y = 0;
	if (vid.screen && y + h > vid.screen->h)
		h = vid.screen->h - y;
	if (h <= 0 || !vid.screen)
		return;
	SDL_Rect src = {0, y, vid.screen->w, h};
	SDL_Rect dst = {0, (int)(y * sy), ow, (int)(h * sy + 0.5f)};
	SDL_RenderCopy(vid.renderer, vid.stream_layer1, &src, &dst);
}

// The rows of the screen texture the next composite draws (PLAT_setScreenDrawBands): consumed by it, 0 = all of it.
static int draw_band_y[2], draw_band_h[2];
static int draw_band_n = 0;

void PLAT_setScreenDrawBands(const int* y, const int* h, int n) {
	if (n > 2)
		n = 2;
	draw_band_n = n > 0 && y && h ? n : 0;
	for (int i = 0; i < draw_band_n; i++)
		draw_band_y[i] = y[i], draw_band_h[i] = h[i];
}

// The last opaque under-sprite covering the whole screen (PLAT_spriteAddUnderOpaque), or -1: it and what is over it
// are all that shows of the bottom of the stack.
static int coveringUnder(void) {
	if (!vid.screen)
		return -1;
	for (int i = under_count - 1; i >= 0; i--) {
		const Sprite* s = &under_sprites[i];
		if (s->opaque && !s->has_clip && s->dst.x <= 0 && s->dst.y <= 0 && s->dst.x + s->dst.w >= vid.screen->w &&
			s->dst.y + s->dst.h >= vid.screen->h)
			return i;
	}
	return -1;
}

void VID_compositeLayers(void) {
	int bands = draw_band_n;
	draw_band_n = 0;
	int cover = coveringUnder();
	if (cover < 0) {
		if (layer_has_content[1])
			SDL_RenderCopy(vid.renderer, vid.target_layer1, NULL, NULL);
		if (layer1_art) // part of layer 1 (PLAT_setLayerArt)
			SDL_RenderCopy(vid.renderer, layer1_art, NULL, &layer1_art_dst);
		if (layer_has_content[2])
			SDL_RenderCopy(vid.renderer, vid.target_layer2, NULL, NULL);
	}
	// under the screen: seen through its transparent body (from the covering one up, when there is one)
	drawSpriteList(under_sprites + (cover > 0 ? cover : 0), under_count - (cover > 0 ? cover : 0), false);
	if (bands > 0 && vid.screen) {
		int ow = 0, oh = 0;
		SDL_GetRendererOutputSize(vid.renderer, &ow, &oh);
		float sy = vid.screen->h > 0 ? (float)oh / vid.screen->h : 1.0f;
		for (int i = 0; i < bands; i++)
			drawScreenRows(draw_band_y[i], draw_band_h[i], ow, sy);
	} else {
		SDL_RenderCopy(vid.renderer, vid.stream_layer1, NULL, NULL);
	}
	drawSpriteList(sprites, sprite_count, true);
	if (layer_has_content[3])
		SDL_RenderCopy(vid.renderer, vid.target_layer3, NULL, NULL);
	if (layer_has_content[4])
		SDL_RenderCopy(vid.renderer, vid.target_layer4, NULL, NULL);
	if (layer_has_content[5])
		SDL_RenderCopy(vid.renderer, vid.target_layer5, NULL, NULL);
}

static SDL_Texture* layerTexture(int layer) {
	SDL_Texture* textures[] = {vid.target_layer1, vid.target_layer2, vid.target_layer3, vid.target_layer4,
							   vid.target_layer5};
	return textures[layer - 1];
}

// Layers 1 to 5; anything else draws on layer 1.
static int drawnLayer(int layer) {
	return layer >= 1 && layer <= 5 ? layer : 1;
}

// Points the renderer at `layer` (1 to 5) and marks it drawn on.
static void layerBegin(int layer) {
	SDL_SetRenderTarget(vid.renderer, layerTexture(layer));
	layer_has_content[layer] = true;
	layerTouched(layer);
}

void PLAT_clearLayers(int layer) {
	// Layers composite with per-pixel alpha ABOVE the UI stream (layers 3-5),
	// so they must be cleared to TRANSPARENT black. RenderClear uses the
	// renderer's current draw color, which may have been left opaque by an
	// earlier draw — inheriting that here would turn a cleared
	// thumbnail/transition layer into an opaque black sheet.
	SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 0);
	// LAYER_ALL is a clean slate for what comes next (the keyboard, a modal, a game launch): the GPU sprites are the
	// outgoing frame's too, and would keep compositing over it (Search's keyboard showed the Home rows on top of it)
	if (layer == 0)
		PLAT_spritesClear();
	for (int l = 1; l <= 5; l++) {
		if ((layer != 0 && layer != l) || !layer_has_content[l]) // an empty layer has nothing to clear
			continue;
		SDL_SetRenderTarget(vid.renderer, layerTexture(l));
		SDL_RenderClear(vid.renderer);
		layer_has_content[l] = false;
		layerTouched(l);
	}

	SDL_SetRenderTarget(vid.renderer, NULL);
}

void PLAT_drawTextureRegionOnLayer(SDL_Texture* tex, const SDL_Rect* src, const SDL_Rect* dst, int layer) {
	if (!tex || !dst || !vid.renderer)
		return;
	int l = drawnLayer(layer);
	if (!layerTexture(l))
		return;
	layerBegin(l);
	SDL_RenderCopy(vid.renderer, tex, src, dst);
	SDL_SetRenderTarget(vid.renderer, NULL);
}

void PLAT_drawTextureOnLayer(SDL_Texture* tex, const SDL_Rect* dst, int layer) {
	PLAT_drawTextureRegionOnLayer(tex, NULL, dst, layer);
}

void PLAT_drawOnLayer(SDL_Surface* inputSurface, int x, int y, int w, int h, float brightness, bool maintainAspectRatio, int layer) {
	if (!inputSurface || !vid.target_layer1 || !vid.renderer)
		return;

	SDL_Texture* tempTexture = SDL_CreateTexture(vid.renderer,
												 SDL_PIXELFORMAT_ARGB8888,
												 SDL_TEXTUREACCESS_TARGET,
												 inputSurface->w, inputSurface->h);

	if (!tempTexture) {
		LOG_error("Failed to create temporary texture: %s\n", SDL_GetError());
		return;
	}

	SDL_UpdateTexture(tempTexture, NULL, inputSurface->pixels, inputSurface->pitch);
	layerBegin(drawnLayer(layer));

	// Adjust brightness
	Uint8 r = 255, g = 255, b = 255;
	if (brightness < 1.0f) {
		r = g = b = (Uint8)(255 * brightness);
	} else if (brightness > 1.0f) {
		r = g = b = 255;
	}

	SDL_SetTextureColorMod(tempTexture, r, g, b);

	// Aspect ratio handling
	SDL_Rect srcRect = {0, 0, inputSurface->w, inputSurface->h};
	SDL_Rect dstRect = {x, y, w, h};

	if (maintainAspectRatio) {
		float aspectRatio = (float)inputSurface->w / (float)inputSurface->h;

		if (w / (float)h > aspectRatio) {
			dstRect.w = (int)(h * aspectRatio);
		} else {
			dstRect.h = (int)(w / aspectRatio);
		}
	}

	SDL_RenderCopy(vid.renderer, tempTexture, &srcRect, &dstRect);
	SDL_SetRenderTarget(vid.renderer, NULL);
	SDL_DestroyTexture(tempTexture);
}


void PLAT_animateSurface(
	SDL_Surface* inputSurface,
	int x, int y,
	int target_x, int target_y,
	int w, int h,
	int duration_ms,
	int start_opacity,
	int target_opacity,
	int layer) {
	if (!inputSurface || !vid.target_layer2 || !vid.renderer)
		return;

	SDL_Texture* tempTexture = SDL_CreateTexture(vid.renderer,
												 SDL_PIXELFORMAT_ARGB8888,
												 SDL_TEXTUREACCESS_TARGET,
												 inputSurface->w, inputSurface->h);

	if (!tempTexture) {
		LOG_error("Failed to create temporary texture: %s\n", SDL_GetError());
		return;
	}

	SDL_UpdateTexture(tempTexture, NULL, inputSurface->pixels, inputSurface->pitch);
	SDL_SetTextureBlendMode(tempTexture, SDL_BLENDMODE_BLEND); // Enable blending for opacity

	const int fps = 60;
	const int frame_delay = 1000 / fps;
	const int total_frames = duration_ms / frame_delay;

	for (int frame = 0; frame <= total_frames; ++frame) {
		float t = (float)frame / total_frames;

		int current_x = x + (int)((target_x - x) * t);
		int current_y = y + (int)((target_y - y) * t);

		// Interpolate opacity
		int current_opacity = start_opacity + (int)((target_opacity - start_opacity) * t);
		if (current_opacity < 0)
			current_opacity = 0;
		if (current_opacity > 255)
			current_opacity = 255;

		SDL_SetTextureAlphaMod(tempTexture, current_opacity);

		layerBegin(layer == 0 ? 2 : 4);

		SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 0);
		SDL_RenderClear(vid.renderer);

		SDL_Rect srcRect = {0, 0, inputSurface->w, inputSurface->h};
		SDL_Rect dstRect = {current_x, current_y, w, h};
		SDL_RenderCopy(vid.renderer, tempTexture, &srcRect, &dstRect);

		SDL_SetRenderTarget(vid.renderer, NULL);
		PLAT_GPU_Flip();
	}

	SDL_DestroyTexture(tempTexture);
}

// The marquee's strip (the text twice, side by side): built when the marquee starts and moved under its window each
// frame. One is enough: the scroll position below is shared, so only one marquee runs at a time.
#define SCROLL_PADDING 30
static struct {
	SDL_Texture* tex; // NULL: none
	int text_w, text_h;
	TTF_Font* font;
	char* text;
	SDL_Color color;
	bool clear_ground;
	uint32_t ground;
} scroll_strip;

void PLAT_forgetScrollText(TTF_Font* font) {
	if (font && font != scroll_strip.font)
		return;
	if (scroll_strip.tex)
		SDL_DestroyTexture(scroll_strip.tex);
	free(scroll_strip.text);
	memset(&scroll_strip, 0, sizeof(scroll_strip));
}

// Weak fallback for non-UI targets (e.g. gametimectl, libgametimedb, musicd)
// that compile generic_video.c without common/ui/ui_accent.c.
FALLBACK_IMPLEMENTATION Uint32 UI_accentMapped(const SDL_PixelFormat* fmt) {
	(void)fmt;
	return THEME_COLOR1;
}

// Leaves the strip for this text in scroll_strip; false when it can't be built.
static bool scrollStrip(TTF_Font* font, const char* text, SDL_Color color, bool clear_ground, SDL_mutex* fontMutex) {
	if (!vid.screen || !vid.renderer)
		return false;
	const uint32_t ground = clear_ground ? 0 : UI_accentMapped(vid.screen->format);
	if (scroll_strip.tex && scroll_strip.text && scroll_strip.font == font && scroll_strip.clear_ground == clear_ground &&
		scroll_strip.ground == ground && scroll_strip.color.r == color.r && scroll_strip.color.g == color.g &&
		scroll_strip.color.b == color.b && scroll_strip.color.a == color.a && strcmp(scroll_strip.text, text) == 0)
		return true;
	PLAT_forgetScrollText(NULL);

	// Render the original text with mutex protection for thread safety
	if (fontMutex)
		SDL_LockMutex(fontMutex);
	SDL_Surface* single = GFX_renderText(font, text, color);
	if (fontMutex)
		SDL_UnlockMutex(fontMutex);
	if (!single)
		return false;

	SDL_Surface* strip = SDL_CreateRGBSurfaceWithFormat(0, single->w * 2 + SCROLL_PADDING, single->h, 32,
														SDL_PIXELFORMAT_ARGB8888);
	if (strip) {
		SDL_FillRect(strip, NULL, ground);
		// on a clear ground the glyphs are copied as they are: blended onto it, their edges would darken twice once
		// the strip is blended in turn
		if (clear_ground)
			SDL_SetSurfaceBlendMode(single, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(single, NULL, strip, NULL);
		SDL_Rect second = {single->w + SCROLL_PADDING, 0, single->w, single->h};
		SDL_BlitSurface(single, NULL, strip, &second);
		scroll_strip.tex = SDL_CreateTextureFromSurface(vid.renderer, strip);
		SDL_FreeSurface(strip);
	}
	scroll_strip.text_w = single->w;
	scroll_strip.text_h = single->h;
	SDL_FreeSurface(single);
	if (!scroll_strip.tex)
		return false;

	SDL_SetTextureBlendMode(scroll_strip.tex, SDL_BLENDMODE_BLEND);
	SDL_SetTextureAlphaMod(scroll_strip.tex, color.a);
	scroll_strip.font = font;
	scroll_strip.text = strdup(text); // failed: built again next frame
	scroll_strip.color = color;
	scroll_strip.clear_ground = clear_ground;
	scroll_strip.ground = ground;
	return true;
}

static int text_offset = 0;
static int scroll_frame_counter = 0;
static bool scroll_initial_pause = true;
void PLAT_resetScrollText() {
	text_offset = 0;
	scroll_frame_counter = 0;
	scroll_initial_pause = true;
}
void PLAT_scrollTextTexture(
	TTF_Font* font,
	const char* in_name,
	int x, int y, // Position on target layer
	int w, int h, // Clipping width and height
	SDL_Color color,
	float transparency,
	bool rtl,			  // true: scroll right-to-left (Arabic), right-aligned start
	SDL_mutex* fontMutex, // Mutex for thread-safe font access (can be NULL)
	const SDL_Rect* clip, // NULL: none
	bool clear_ground) {
	if (transparency < 0.0f)
		transparency = 0.0f;
	if (transparency > 1.0f)
		transparency = 1.0f;
	color.a = (Uint8)(transparency * 255);

	if (!scrollStrip(font, in_name, color, clear_ground, fontMutex))
		return;
	const int single_width = scroll_strip.text_w;
	const int single_height = scroll_strip.text_h;

	layerBegin(4);

	// RTL: start right-aligned (show the right edge = the beginning of the
	// Arabic) instead of the left edge, so the first frame reads correctly.
	if (rtl && scroll_initial_pause && text_offset == 0 && single_width > w)
		text_offset = single_width - w;

	SDL_Rect src_rect = {text_offset, 0, w, single_height};
	SDL_Rect dst_rect = {x, y, w, single_height};
	if (clip) { // the strip's ground may be opaque: cut it to the clip, the source cut alike
		SDL_Rect cut = {0};
		if (SDL_IntersectRect(&dst_rect, clip, &cut)) {
			src_rect.x += cut.x - dst_rect.x;
			src_rect.y += cut.y - dst_rect.y;
			src_rect.w = cut.w;
			src_rect.h = cut.h;
			dst_rect = cut;
		} else {
			dst_rect.w = 0;
		}
	}

	if (dst_rect.w > 0 && dst_rect.h > 0)
		SDL_RenderCopy(vid.renderer, scroll_strip.tex, &src_rect, &dst_rect);

	SDL_SetRenderTarget(vid.renderer, NULL);

	// Scroll only if text is wider than clip width
	if (single_width > w) {
		scroll_frame_counter++;
		// Initial pause: wait 0.5s before first scroll
		if (scroll_initial_pause && scroll_frame_counter < 30) {
			// Hold at start
		} else {
			scroll_initial_pause = false;
			if (rtl) {
				// Move the window left -> the text scrolls right (RTL reading).
				text_offset -= 1;
				if (text_offset < 0)
					text_offset += single_width + SCROLL_PADDING;
			} else {
				text_offset += 1;
				if (text_offset >= single_width + SCROLL_PADDING)
					text_offset = 0;
			}
			scroll_frame_counter = 0;
		}
	} else {
		text_offset = 0;
		scroll_frame_counter = 0;
	}

	PLAT_GPU_Flip();
}


// super fast without update_texture to draw screen
void PLAT_GPU_Flip() {
	VID_captureCheck();
	SDL_RenderClear(vid.renderer);
	VID_compositeLayers();
	VID_captureWrite();
	SDL_RenderPresent(vid.renderer);
}

void PLAT_animateSurfaceOpacity(
	SDL_Surface* inputSurface,
	int x, int y, int w, int h,
	int start_opacity, int target_opacity,
	int duration_ms,
	int layer) {
	if (!inputSurface)
		return;

	SDL_Texture* tempTexture = SDL_CreateTexture(vid.renderer,
												 SDL_PIXELFORMAT_ARGB8888,
												 SDL_TEXTUREACCESS_TARGET,
												 inputSurface->w, inputSurface->h);

	if (!tempTexture) {
		LOG_error("Failed to create temporary texture: %s\n", SDL_GetError());
		return;
	}

	SDL_UpdateTexture(tempTexture, NULL, inputSurface->pixels, inputSurface->pitch);
	SDL_SetTextureBlendMode(tempTexture, SDL_BLENDMODE_BLEND);

	const int fps = 60;
	const int frame_delay = 1000 / fps;
	const int total_frames = duration_ms / frame_delay;

	SDL_Texture* target_layer = (layer == 0) ? vid.target_layer2 : vid.target_layer4;
	if (!target_layer) {
		SDL_DestroyTexture(tempTexture);
		return;
	}
	layer_has_content[layer == 0 ? 2 : 4] = true;
	layerTouched(layer == 0 ? 2 : 4);

	for (int frame = 0; frame <= total_frames; ++frame) {
		float t = (float)frame / total_frames;
		int current_opacity = start_opacity + (int)((target_opacity - start_opacity) * t);
		if (current_opacity < 0)
			current_opacity = 0;
		if (current_opacity > 255)
			current_opacity = 255;

		SDL_SetTextureAlphaMod(tempTexture, current_opacity);
		SDL_SetRenderTarget(vid.renderer, target_layer);
		SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 0);
		SDL_RenderClear(vid.renderer);

		SDL_Rect dstRect = {x, y, w, h};
		SDL_RenderCopy(vid.renderer, tempTexture, NULL, &dstRect);

		SDL_SetRenderTarget(vid.renderer, NULL);
		// blit to 0 for normal draw
		vid.blit = 0;
		PLAT_flip(vid.screen, 0);
	}

	SDL_DestroyTexture(tempTexture);
}

SDL_Surface* PLAT_captureRendererToSurface() {
	if (!vid.renderer)
		return NULL;

	int width, height;
	SDL_GetRendererOutputSize(vid.renderer, &width, &height);

	SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!surface) {
		LOG_error("Failed to create surface: %s\n", SDL_GetError());
		return NULL;
	}

	Uint32 black = SDL_MapRGBA(surface->format, 0, 0, 0, 255);
	SDL_FillRect(surface, NULL, black);

	if (SDL_RenderReadPixels(vid.renderer, NULL, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch) != 0) {
		LOG_error("Failed to read pixels from renderer: %s\n", SDL_GetError());
		SDL_FreeSurface(surface);
		return NULL;
	}

	// opaque
	Uint32* pixels = (Uint32*)surface->pixels;
	int total_pixels = (surface->pitch / 4) * surface->h;
	for (int i = 0; i < total_pixels; i++)
		pixels[i] |= 0xFF000000;

	SDL_SetSurfaceBlendMode(surface, SDL_BLENDMODE_NONE);
	return surface;
}

void PLAT_animateSlidePages(
	SDL_Surface* outSurface,
	int out_x, int out_y, int out_target_x, int out_target_y,
	SDL_Surface* inSurface,
	int in_x, int in_y, int in_target_x, int in_target_y,
	int w, int h, int duration_ms, int layer) {
	if (!outSurface || !inSurface || !vid.renderer)
		return;

	SDL_Texture* outTexture = SDL_CreateTexture(vid.renderer,
												SDL_PIXELFORMAT_ARGB8888,
												SDL_TEXTUREACCESS_TARGET,
												outSurface->w, outSurface->h);
	if (!outTexture) {
		LOG_error("Failed to create out texture: %s\n", SDL_GetError());
		return;
	}
	SDL_UpdateTexture(outTexture, NULL, outSurface->pixels, outSurface->pitch);

	SDL_Texture* inTexture = SDL_CreateTexture(vid.renderer,
											   SDL_PIXELFORMAT_ARGB8888,
											   SDL_TEXTUREACCESS_TARGET,
											   inSurface->w, inSurface->h);
	if (!inTexture) {
		LOG_error("Failed to create in texture: %s\n", SDL_GetError());
		SDL_DestroyTexture(outTexture);
		return;
	}
	SDL_UpdateTexture(inTexture, NULL, inSurface->pixels, inSurface->pitch);

	const int fps = 60;
	const int frame_delay = 1000 / fps;
	const int total_frames = duration_ms / frame_delay;

	for (int frame = 0; frame <= total_frames; ++frame) {
		float t = (float)frame / total_frames;
		// ease-out cubic: fast start, smooth deceleration
		float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);

		int out_cx = out_x + (int)((out_target_x - out_x) * eased);
		int out_cy = out_y + (int)((out_target_y - out_y) * eased);
		int in_cx = in_x + (int)((in_target_x - in_x) * eased);
		int in_cy = in_y + (int)((in_target_y - in_y) * eased);

		layerBegin(drawnLayer(layer));
		SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 0);
		SDL_RenderClear(vid.renderer);

		SDL_Rect outSrc = {0, 0, outSurface->w, outSurface->h};
		SDL_Rect outDst = {out_cx, out_cy, w, h};
		SDL_RenderCopy(vid.renderer, outTexture, &outSrc, &outDst);

		SDL_Rect inSrc = {0, 0, inSurface->w, inSurface->h};
		SDL_Rect inDst = {in_cx, in_cy, w, h};
		SDL_RenderCopy(vid.renderer, inTexture, &inSrc, &inDst);

		SDL_SetRenderTarget(vid.renderer, NULL);
		PLAT_GPU_Flip();
	}

	SDL_DestroyTexture(outTexture);
	SDL_DestroyTexture(inTexture);
}
