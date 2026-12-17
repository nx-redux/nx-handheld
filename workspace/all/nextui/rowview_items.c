// The Carousel's item cache: every item surface at its rest sizes, kept by key (least recently used out), a
// neighbour's scaled copy, and the placeholder case of a game without a picture. Apart from the row's layout and
// drawing, so what is kept and for how long is in one place.

#include "rowview_internal.h"

#include "api.h"
#include "area_scale.h"
#include "defines.h"
#include "homeart.h"
#include "row_model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// the placeholder box
#define PH_ASPECT 0.72f
#define PH_PLATE_ALPHA 217	// black at 85%
#define PH_ART_DIM_ALPHA 77 // black at 30% over the abstract plate
#define PH_SPINE_ALPHA 26	// white at 10%
#define PH_SPINE_SHARE 0.06f
#define SHADOW_OFF_DP 4.0f // the box-art shadow (homeart.c bakes the same for real box art)
#define SHADOW_BLUR_DP 8.0f
#define SHADOW_ALPHA 128 // black at 50%

// Item surfaces at the two rest sizes, keyed by kind, size, state, path and the drawn name (a rename changes it).
typedef struct {
	char key[ITEM_KEY];
	Uint32 hash;	// keyHash(key): compared before the ~300-byte strcmp
	SDL_Surface* s; // may be NULL (a remembered failed build)
	unsigned stamp;
	bool used;
} ItemSlot;
static ItemSlot items[ITEM_SLOTS];
static unsigned item_clock = 0;

///////////////////////////////////////
// The item cache

// 32-bit FNV-1a of a cache key.
static Uint32 keyHash(const char* key) {
	return View_fnv(2166136261u, key, strlen(key));
}

bool itemFind(const char* key, SDL_Surface** out) {
	Uint32 h = keyHash(key);
	for (int i = 0; i < ITEM_SLOTS; i++) {
		if (items[i].used && items[i].hash == h && strcmp(items[i].key, key) == 0) {
			items[i].stamp = ++item_clock;
			*out = items[i].s;
			return true;
		}
	}
	return false;
}

// Takes ownership of s (NULL remembers a failed build). Evicts the least recently used slot.
SDL_Surface* itemStore(const char* key, SDL_Surface* s) {
	ItemSlot* victim = &items[0];
	for (int i = 0; i < ITEM_SLOTS; i++) {
		if (!items[i].used) {
			victim = &items[i];
			break;
		}
		if (items[i].stamp < victim->stamp)
			victim = &items[i];
	}
	if (victim->s)
		GFX_freeSurfaceAndTexture(victim->s);
	snprintf(victim->key, sizeof(victim->key), "%s", key);
	victim->hash = keyHash(victim->key); // of the stored (possibly truncated) key, as itemFind compares it
	victim->s = s;
	victim->used = true;
	victim->stamp = ++item_clock;
	return s;
}

void itemsClear(void) {
	for (int i = 0; i < ITEM_SLOTS; i++) {
		if (items[i].s)
			GFX_freeSurfaceAndTexture(items[i].s);
	}
	memset(items, 0, sizeof(items));
	item_clock = 0;
	slotNamesClear();
}

// A neighbour at rest: the selected-size surface `full` (cached under full_key) scaled by `scale`, kept, keyed on that
// surface's own key. The same nearest stretch blitCentred does while an item changes size, at the same rounded size,
// so an item settling into (or leaving) the neighbour size never swaps to another fit of its text: one composition,
// scaled.
SDL_Surface* sideCopy(const char* full_key, SDL_Surface* full, float scale) {
	if (!full)
		return NULL;
	int w = (int)(full->w * scale + 0.5f), h = (int)(full->h * scale + 0.5f);
	if (w <= 0 || h <= 0)
		return NULL;
	char key[ITEM_KEY];
	snprintf(key, sizeof(key), "n|%d|%d|%s", w, h, full_key);
	SDL_Surface* s;
	if (itemFind(key, &s))
		return s;
	s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (s) {
		Uint8 oa, orr, og, ob;
		SDL_BlendMode bm;
		SDL_GetSurfaceAlphaMod(full, &oa);
		SDL_GetSurfaceColorMod(full, &orr, &og, &ob);
		SDL_GetSurfaceBlendMode(full, &bm);
		SDL_SetSurfaceBlendMode(full, SDL_BLENDMODE_NONE);
		SDL_SetSurfaceAlphaMod(full, 255);
		SDL_SetSurfaceColorMod(full, 255, 255, 255);
		// area-averaged (a neighbour is 0.4-0.62 of the selected size: a nearest pick leaves jagged edges)
		if (full->format->format != SDL_PIXELFORMAT_ARGB8888 ||
			AreaScale_argb(full->pixels, full->w, full->h, full->pitch / 4, s->pixels, w, h, s->pitch / 4) != 0)
			SDL_BlitScaled(full, NULL, s, NULL);
		SDL_SetSurfaceAlphaMod(full, oa);
		SDL_SetSurfaceColorMod(full, orr, og, ob);
		SDL_SetSurfaceBlendMode(full, bm);
		SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	}
	return itemStore(key, s);
}

// The placeholder box's size (px) in a slot_w×slot_h slot: the 0.72 portrait case, fitted.
static void placeholderBox(int slot_w, int slot_h, int* bw, int* bh) {
	*bw = slot_w;
	if ((float)slot_h * PH_ASPECT < (float)slot_w)
		*bw = (int)(slot_h * PH_ASPECT + 0.5f);
	*bh = (int)(*bw / PH_ASPECT + 0.5f);
	if (*bh > slot_h)
		*bh = slot_h;
}

// The placeholder box's shadow alone (W x H, black at the blurred box's alpha): the box's shape at 50%, 4 dp down,
// box-blurred 3 times (≈ the 8 dp blur). The same for every game's box of a size, so made once per size and copied:
// blurring it per game costs ~40 ms on the Brick, in the frame a game without box art comes into a Backdrop row.
SDL_Surface* ph_shadow = NULL;

static SDL_Surface* placeholderShadow(int W, int H, int bw, int bh, int pad, int off, int r) {
	if (ph_shadow && ph_shadow->w == W && ph_shadow->h == H)
		return ph_shadow;
	GFX_freeSurfaceAndTexture(ph_shadow);
	ph_shadow = newSurface(W, H, false);
	if (!ph_shadow)
		return NULL;
	unsigned char* a = calloc((size_t)W * H, 1);
	unsigned char* tmp = malloc((size_t)W * H);
	if (a && tmp) {
		for (int y = pad + off; y < pad + off + bh && y < H; y++)
			memset(a + (size_t)y * W + pad, SHADOW_ALPHA, (size_t)bw);
		Row_boxBlurAlpha(a, tmp, W, H, r, 3);
		if (SDL_MUSTLOCK(ph_shadow))
			SDL_LockSurface(ph_shadow);
		for (int y = 0; y < H; y++) {
			Uint32* row = (Uint32*)((Uint8*)ph_shadow->pixels + y * ph_shadow->pitch);
			for (int x = 0; x < W; x++)
				row[x] = (Uint32)a[(size_t)y * W + x] << 24; // black
		}
		if (SDL_MUSTLOCK(ph_shadow))
			SDL_UnlockSurface(ph_shadow);
	}
	free(a);
	free(tmp);
	return ph_shadow;
}

// The placeholder box fitted in a slot_w×slot_h slot, over the soft shadow, padded for it on every side. With
// `plate` (the game's abstract picture at the box's size, HomeArt_boxPlaceholder) the case shows it under a light dim
// instead of the plain dark plate.
static SDL_Surface* buildPlaceholder(int slot_w, int slot_h, float lvl, SDL_Surface* plate) {
	int bw, bh;
	placeholderBox(slot_w, slot_h, &bw, &bh);
	if (bw <= 0 || bh <= 0)
		return NULL;
	int off = NX_DPF(SHADOW_OFF_DP * lvl);
	int r = NX_DPF(SHADOW_BLUR_DP * lvl) / 3;
	if (r < 1)
		r = 1;
	int pad = off + r * 3 + 1;
	int W = bw + 2 * pad, H = bh + 2 * pad;
	SDL_Surface* base = placeholderShadow(W, H, bw, bh, pad, off, r);
	SDL_Surface* s = newSurface(W, H, false);
	if (!s)
		return NULL;
	if (base) { // a copy of the shadow every box of this size shares
		SDL_SetSurfaceBlendMode(base, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(base, NULL, s, NULL);
	}

	// the plate, its 1 dp border and the spine
	int b = NX_DPF(1.0f * lvl);
	if (b < 1)
		b = 1;
	if (plate && plate->w == bw && plate->h == bh) {
		// the abstract picture, opaque, then a light dim (the case's tone over its glows)
		SDL_SetSurfaceBlendMode(plate, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(plate, NULL, s, &(SDL_Rect){pad, pad, bw, bh});
		SDL_SetSurfaceBlendMode(plate, SDL_BLENDMODE_BLEND);
		overRect(s, pad, pad, bw, bh, 0, PH_ART_DIM_ALPHA);
	} else {
		overRect(s, pad, pad, bw, bh, 0, PH_PLATE_ALPHA);
	}
	overRect(s, pad, pad, bw, b, 255, HOMEART_CASE_BORDER_ALPHA);
	overRect(s, pad, pad + bh - b, bw, b, 255, HOMEART_CASE_BORDER_ALPHA);
	overRect(s, pad, pad + b, b, bh - 2 * b, 255, HOMEART_CASE_BORDER_ALPHA);
	overRect(s, pad + bw - b, pad + b, b, bh - 2 * b, 255, HOMEART_CASE_BORDER_ALPHA);
	overRect(s, pad + b, pad + b, (int)(bw * PH_SPINE_SHARE + 0.5f), bh - 2 * b, 255, PH_SPINE_ALPHA);

	return s;
}

// The placeholder case of a game without a picture, fitted in a cut-out's place w x h px (its slot's width at its drawn
// height, or a left-anchored place), no title (the caption names the game): with the game's abstract plate once
// HomeArt has it ("PA" key); blank (NULL) while it's being made, so nothing flashes in; the plain dark case ("P") when
// it can't be made.
SDL_Surface* RowView_placeholderCase(const char* rom_path, int w, int h, unsigned* gen) {
	char key[ITEM_KEY];
	SDL_Surface* full;
	snprintf(key, sizeof(key), "PA|%d|%d|%s", w, h, rom_path);
	if (gen) // the key's own: another game's or size's case never shares a grey copy with this one
		*gen = keyHash(key);
	if (itemFind(key, &full))
		return full;
	int bw, bh;
	placeholderBox(w, h, &bw, &bh);
	SDL_Surface* plate = NULL;
	HomeArtState st = bw > 0 && bh > 0 ? HomeArt_boxPlaceholder(rom_path, bw, bh, &plate) : HOMEART_NONE;
	if (st == HOMEART_LOADING)
		return NULL;
	if (st == HOMEART_READY && plate)
		return itemStore(key, buildPlaceholder(w, h, 1.0f, plate));
	snprintf(key, sizeof(key), "P|%d|%d|%s", w, h, rom_path);
	if (gen)
		*gen = keyHash(key);
	if (!itemFind(key, &full))
		full = itemStore(key, buildPlaceholder(w, h, 1.0f, NULL));
	return full;
}

SDL_Surface* placeholderCase(Entry* e, int w, int h, unsigned* gen) {
	return RowView_placeholderCase(e->path, w, h, gen);
}
