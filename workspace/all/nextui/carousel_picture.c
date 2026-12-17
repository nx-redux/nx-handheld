// The Backdrop picture: the target picture crossfading over what showed before it (a crossfade cut short included),
// on the CPU (two opaque full-screen surfaces lerped straight into the screen) or as GPU sprites under the screen
// (textures of its own, never a CPU pass). HomeArt_backdrop decodes the pictures with CARPIC_OPACITY baked in, so
// each layer is opaque and the crossfade is a plain lerp of the two.

#include "carousel_picture.h"

#include "api.h"
#include "carousel_draw.h" // CarDraw_edgeFadeW
#include "defines.h"
#include "homeart.h"
#include "ui_buttonhintbar.h" // UI_MENU_BAR_ALPHA
#include "ui_ease.h"
#include "ui_fade.h"
#include "view_common.h" // Tween

#include <stdio.h>
#include <string.h>

#define UPLOAD_BANDS 4 // the target's texture, uploaded over this many frames (sprite mode)

// What was asked (CarPicture_set): whose, and which picture since when ("" = black).
static unsigned owner = 0;
static char want[MAX_PATH];
static Uint32 want_at = 0;

// The shown "from" layer (a private copy: HomeArt's surfaces don't outlive a later call), the target game's path
// ("" = black), and the crossfade toward it, started once the target resolved.
static SDL_Surface* pic_from = NULL;
static bool from_valid = false; // false: the from layer is black
static char to_path[MAX_PATH];
static bool to_set = false, fade_started = false;
static Tween fade_tw;
static bool pic_on = false;
static bool busy = false; // the last render crossfaded, settled or uploaded
// Sprite mode's picture: textures of its own under the screen (PLAT_spriteAddUnder), never a CPU pass. The target's is
// made once per resolved picture, keyed by HomeArt's surface and its slot generation (a re-decode after Fetch art is
// another); owned, as HomeArt's small Backdrop pool evicts a picture a few selections later while it may still be
// showing under a newer one.
static SDL_Texture* to_tex = NULL;
static const SDL_Surface* to_tex_src = NULL;
static unsigned to_tex_gen = 0;
static int to_tex_w = 0, to_tex_h = 0;
static int to_up_y = 0; // rows of the target's texture uploaded so far: its crossfade starts once all of them are
// What shows under the target: the earlier targets whose crossfade a new selection cut short, each at the alpha it had
// reached (none: black, a target without a picture), over black, flattened as they're cut short into one opaque
// screen-size texture (two, drawn into in turn: the new one starts from the old). Instead of the CPU's bake, and
// instead of blending every cut-short layer on every composite: a held D-pad stacks a layer a step, and on the Smart
// Pro S's 1280x720 five full-screen layers a frame were more than its GPU fills in a frame.
static SDL_Texture* flat_tex[2] = {NULL, NULL};
static int flat_w = 0, flat_h = 0;
static int flat_cur = -1;		  // the one that holds the stack, -1: none (black)
static bool flat_pic = false;	  // a picture shows in it (else it's all black)
static bool to_flattened = false; // the target, at full alpha, is flat_tex[flat_cur] already
static bool pic_sprites = false;  // the picture was last drawn as sprites (else the CPU's pic_from layers)
static SDL_Surface* black_px = NULL;

// The rows' ground: UI_MENU_BAR_ALPHA, CARPIC_ROW_ALPHA while a picture page is up (an owner set, whatever its
// selection shows: a folder or a game without a picture doesn't bounce the rows), eased between the two.
static Tween row_tw;
static float row_from = UI_MENU_BAR_ALPHA, row_to = UI_MENU_BAR_ALPHA;

///////////////////////////////////////
// The ground at the side edges
//
// A row's edge fades fade its items into the ground under them, so they need that ground's pixels: a CPU copy of the
// columns the fades cover at both edges, the screen's height. On the CPU it is copied from the screen as the picture
// is drawn; with sprites (no CPU frame) it is kept beside the textures: the target's columns, and the stack's, mixed
// as the stack is flattened.

typedef struct {
	SDL_Surface* s; // (2 × edge columns) × the screen's height: the left edge's columns, then the right edge's
	bool pic;		// false: all black (s not read)
} Edges;
static Edges edge_to, edge_stack, ground;
static unsigned edge_ver = 0, ground_gen = 0; // edge_ver: edge_to or edge_stack changed
// what ground was last mixed from (sprite mode): edge_ver, the target's alpha over the stack, whether it had a texture
static struct {
	bool valid;
	unsigned ver;
	Uint8 a;
	bool to_ready;
} ground_of;
// Sprite mode mixes ground only over the rows the fades ask for (CarPicture_edges), not the screen's height on every
// crossfade frame: rows [top, bottom) are mixed for this ground_gen. lazy false: ground is whole (the CPU's copy).
static struct {
	bool lazy;
	int top, bottom;
} ground_rows;

static void edgesFree(Edges* e) {
	SDL_FreeSurface(e->s);
	*e = (Edges){0};
}

// e sized for screen (its contents unset); false when it can't be
static bool edgesFor(Edges* e, const SDL_Surface* screen) {
	int w = 2 * CarDraw_edgeFadeW(screen->w), h = screen->h;
	if (w <= 0 || h <= 0)
		return false;
	if (e->s && e->s->w == w && e->s->h == h)
		return true;
	SDL_FreeSurface(e->s);
	e->s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	e->pic = false;
	return e->s != NULL;
}

// e as full's edge columns (full: the screen's size, ARGB8888); black when it isn't
static void edgesCopy(Edges* e, const SDL_Surface* screen, SDL_Surface* full) {
	e->pic = false;
	if (!full || full->w != screen->w || full->h != screen->h || full->format->BytesPerPixel != 4 ||
		!edgesFor(e, screen))
		return;
	int ew = e->s->w / 2;
	for (int y = 0; y < e->s->h; y++) {
		const Uint32* src = (const Uint32*)((const Uint8*)full->pixels + y * full->pitch);
		Uint32* dst = (Uint32*)((Uint8*)e->s->pixels + y * e->s->pitch);
		memcpy(dst, src, ew * 4);
		memcpy(dst + ew, src + full->w - ew, ew * 4);
	}
	e->pic = true;
}

static Uint32* edgesRow(const Edges* e, int y) {
	return (Uint32*)((Uint8*)e->s->pixels + y * e->s->pitch);
}

// One row of w pixels: d (black when !d_pic) with s (NULL: black) over it at alpha a, opaque, as the GPU layers them
static void mixRow(Uint32* d, bool d_pic, const Uint32* s, int w, Uint8 a) {
	Uint32 k = a, keep = 255 - a;
	for (int x = 0; x < w; x++) {
		Uint32 dp = d_pic ? d[x] : 0, sp = s ? s[x] : 0, out = 0xFF000000u;
		for (int sh = 0; sh < 24; sh += 8) {
			Uint32 c = (((dp >> sh) & 0xFF) * keep + ((sp >> sh) & 0xFF) * k + 127) / 255;
			out |= c << sh;
		}
		d[x] = out;
	}
}

// Whether src's pixels can be read into dst's (both made, the same size)
static bool edgesMatch(const Edges* src, const Edges* dst) {
	return src && src->pic && src->s && dst->s && src->s->w == dst->s->w && src->s->h == dst->s->h;
}

// dst over black with src (NULL or not pic: black) over it at alpha a, as the GPU layers them
static void edgesMix(Edges* dst, const Edges* src, Uint8 a, const SDL_Surface* screen) {
	bool src_pic = src && src->pic && src->s;
	if (a == 0)
		return;
	if (!dst->pic && !src_pic)
		return; // black over black
	if (!edgesFor(dst, screen)) {
		dst->pic = false;
		return;
	}
	src_pic = edgesMatch(src, dst);
	for (int y = 0; y < dst->s->h; y++)
		mixRow(edgesRow(dst, y), dst->pic, src_pic ? edgesRow(src, y) : NULL, dst->s->w, a);
	dst->pic = src_pic || (a < 255 && dst->pic);
}

static void edgesChanged(void) {
	edge_ver++;
}

///////////////////////////////////////
// Sprite mode's textures

static SDL_Texture* blackTexture(void) {
	if (!black_px) {
		black_px = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!black_px)
			return NULL;
		SDL_FillRect(black_px, NULL, SDL_MapRGBA(black_px->format, 0, 0, 0, 255));
	}
	return PLAT_textureForSurface(black_px);
}

static void toTexFree(void) {
	to_up_y = 0;
	to_flattened = false;
	PLAT_freeTexture(to_tex);
	to_tex = NULL;
	to_tex_src = NULL;
	to_tex_gen = 0;
	if (edge_to.pic)
		edgesChanged();
	edge_to.pic = false;
}

static void picLayersClear(void) {
	flat_cur = -1;
	flat_pic = false;
	to_flattened = false;
	if (edge_stack.pic)
		edgesChanged();
	edge_stack.pic = false;
}

static void picLayersFree(void) {
	picLayersClear();
	for (int i = 0; i < 2; i++) {
		PLAT_freeTexture(flat_tex[i]);
		flat_tex[i] = NULL;
	}
	flat_w = flat_h = 0;
}

// A layer over the stack at alpha a (t NULL: black), drawn into the next flat texture over the current one (once: the
// composite then draws a single opaque layer); its edge columns e (NULL: black) mixed into the stack's the same way.
// Doesn't take t.
static void picLayerPush(SDL_Surface* screen, SDL_Texture* t, int w, int h, Uint8 a, const Edges* e) {
	if (a == 0 || (!t && flat_cur < 0))
		return; // nothing shows of it, or black over black
	if (flat_w != screen->w || flat_h != screen->h) {
		picLayersFree();
		flat_w = screen->w;
		flat_h = screen->h;
	}
	int next = flat_cur == 0 ? 1 : 0;
	if (!flat_tex[next])
		flat_tex[next] = PLAT_targetCreate(flat_w, flat_h);
	if (!flat_tex[next]) { // (no target: black from here on)
		picLayersClear();
		return;
	}
	SDL_Rect full = {0, 0, flat_w, flat_h};
	PLAT_targetBegin(flat_tex[next]); // black
	if (flat_cur >= 0 && a < 255)
		PLAT_targetDraw(flat_tex[flat_cur], &full, 255);
	if (t)
		PLAT_targetDraw(t, &(SDL_Rect){(flat_w - w) / 2, (flat_h - h) / 2, w, h}, a);
	else
		PLAT_targetDraw(blackTexture(), &full, a);
	PLAT_targetEnd();
	flat_pic = t ? true : (a < 255 && flat_pic);
	flat_cur = next;
	edgesMix(&edge_stack, t ? e : NULL, a, screen);
	edgesChanged();
}

static void resetPicture(void) {
	picLayersFree();
	toTexFree();
	pic_on = false;
	busy = false;
	from_valid = false;
	to_set = false;
	fade_started = false;
	fade_tw.active = false;
	to_path[0] = '\0';
	if (pic_from) { // 3-4 MB: only held while a picture page draws on the CPU
		GFX_freeSurfaceAndTexture(pic_from);
		pic_from = NULL;
	}
	ground.pic = false;
	ground_of.valid = false;
	ground_rows.lazy = false;
	ground_gen++;
}

static float fadeProgress(void) {
	return fade_started ? UI_easeStandard(tweenProgress(&fade_tw, CARPIC_FADE_MS)) : 0.0f;
}

// s centred on dst at alpha a (another size than the screen's: not expected)
static void blitCentred(SDL_Surface* dst, SDL_Surface* s, Uint8 a) {
	SDL_BlendMode bm;
	Uint8 oa;
	SDL_GetSurfaceBlendMode(s, &bm);
	SDL_GetSurfaceAlphaMod(s, &oa);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceAlphaMod(s, a);
	SDL_BlitSurface(s, NULL, dst, &(SDL_Rect){(dst->w - s->w) / 2, (dst->h - s->h) / 2, s->w, s->h});
	SDL_SetSurfaceAlphaMod(s, oa);
	SDL_SetSurfaceBlendMode(s, bm);
}

// The target is about to change: bake what is shown now (from, and the old target at the fade's progress) into
// the from layer, so the next crossfade starts from exactly this picture.
static void settlePicture(SDL_Surface* screen) {
	if (!fade_started)
		return; // the old target never showed: the from layer is still what's on screen
	float p = fadeProgress();
	SDL_Surface* prev = NULL;
	HomeArtState st = to_path[0] ? HomeArt_backdrop(to_path, screen->w, screen->h, &prev) : HOMEART_NONE;
	bool prev_ok = st == HOMEART_READY && prev;
	if (p >= 1.0f && !prev_ok) {
		from_valid = false; // fully faded to black
		return;
	}
	if (!pic_from || pic_from->w != screen->w || pic_from->h != screen->h) {
		if (pic_from)
			GFX_freeSurfaceAndTexture(pic_from);
		pic_from = SDL_CreateRGBSurfaceWithFormat(0, screen->w, screen->h, 32, SDL_PIXELFORMAT_ARGB8888);
		from_valid = false;
		if (!pic_from)
			return;
		SDL_SetSurfaceBlendMode(pic_from, SDL_BLENDMODE_NONE);
	}
	if (p >= 1.0f) {
		SDL_BlendMode bm;
		SDL_GetSurfaceBlendMode(prev, &bm);
		SDL_SetSurfaceBlendMode(prev, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(prev, NULL, pic_from, NULL);
		SDL_SetSurfaceBlendMode(prev, bm);
		from_valid = true;
		return;
	}
	if (!from_valid)
		SDL_FillRect(pic_from, NULL, SDL_MapRGBA(pic_from->format, 0, 0, 0, 255));
	Uint8 a = (Uint8)(p * 255.0f + 0.5f);
	if (prev_ok && prev->w == pic_from->w && prev->h == pic_from->h)
		UI_blitOpaque(prev, NULL, 0, 0, prev->w, prev->h, pic_from, 0, 0, a); // both opaque
	else if (prev_ok)
		blitCentred(pic_from, prev, a);
	else
		UI_dimRect(pic_from, NULL, a);
	from_valid = true;
}

// settlePicture's sprite-mode counterpart: the target as it shows now becomes a layer of the from stack (its texture
// moves there), frozen at the alpha its crossfade reached; a target that never showed leaves the stack as it is.
static void settlePictureSprites(SDL_Surface* screen) {
	if (!fade_started) {
		toTexFree();
		return;
	}
	Uint8 a = (Uint8)(fadeProgress() * 255.0f + 0.5f);
	// (a finished target is in the stack already; one still uploading never showed: the stack stays as it is)
	if (!(to_flattened && a == 255) && (!to_tex || to_up_y >= to_tex_h))
		picLayerPush(screen, to_tex, to_tex_w, to_tex_h, a, &edge_to); // NULL (no picture): black
	toTexFree();
	to_flattened = false;
}

// One layer of the picture under the screen: its texture (NULL: black over the whole screen) centred, at alpha a
static void pictureSprite(SDL_Surface* screen, SDL_Texture* t, int w, int h, Uint8 a) {
	SDL_Rect r = {0, 0, screen->w, screen->h};
	if (t)
		r = (SDL_Rect){(screen->w - w) / 2, (screen->h - h) / 2, w, h};
	else
		t = blackTexture();
	if (t && a)
		PLAT_spriteAddUnder(t, NULL, &r, a, NULL);
}

// A texture of the target, its edge columns with it.
static void toTexMade(SDL_Surface* screen, SDL_Surface* to, unsigned gen, int up_y) {
	to_tex_src = to;
	to_tex_gen = gen;
	to_tex_w = to->w;
	to_tex_h = to->h;
	to_up_y = up_y;
	edgesCopy(&edge_to, screen, to);
	edgesChanged();
}

// The target's texture, made when its picture resolves and filled a band a frame: a full-screen upload in one go
// (3-4 MB) cost ~10 ms on the Brick, a late frame each time a held D-pad settled on a new game. Four bands ~2.5 ms each,
// and the crossfade waits for the last (~4 frames, unseen at the fade's start). Returns whether the upload is still
// under way (the fade must not start yet).
static bool pictureUploadStep(SDL_Surface* screen, HomeArtState st, SDL_Surface* to, unsigned gen) {
	if (st == HOMEART_READY && to && (to != to_tex_src || gen != to_tex_gen)) {
		toTexFree();
		bool bands = to->format->format == SDL_PIXELFORMAT_ARGB8888;
		// (a failure: black, not retried)
		to_tex = bands ? PLAT_textureCreate(to->w, to->h) : PLAT_textureFromSurface(to);
		toTexMade(screen, to, gen, bands ? 0 : to->h);
	} else if (st == HOMEART_NONE) {
		toTexFree(); // none (any more): black. While a re-decode is LOADING the old picture stays.
		return false;
	}
	if (!to_tex || to_up_y >= to_tex_h)
		return false;
	if (st != HOMEART_READY || to != to_tex_src) // the surface went (evicted mid-upload): start over when it's back
		return true;
	int band = (to_tex_h + UPLOAD_BANDS - 1) / UPLOAD_BANDS;
	PLAT_textureUpdateRows(to_tex, to, to_up_y, band);
	to_up_y += band;
	return to_up_y < to_tex_h;
}

// The edge ground as this sprite frame composites it: the stack (or black), the target over it at alpha a (black when
// it has none yet). Mixed again only when one of them changed, and then only over the rows the fades ask for
// (groundRowsMixed).
static void groundSprites(SDL_Surface* screen, bool to_ready, Uint8 a) {
	if (ground_of.valid && ground_of.ver == edge_ver && ground_of.a == a && ground_of.to_ready == to_ready)
		return;
	ground_of.valid = true;
	ground_of.ver = edge_ver;
	ground_of.a = a;
	ground_of.to_ready = to_ready;
	bool mix = a > 0 && a < 255;
	bool to_pic = mix && to_ready && edge_to.pic && edge_to.s;
	ground.pic = (edge_stack.pic || to_pic) && edgesFor(&ground, screen);
	ground_rows.lazy = true;
	ground_rows.top = ground_rows.bottom = 0;
	ground_gen++;
}

// Ground rows [y0, y1) as groundSprites keyed them: the stack's (or black), the target's (or black) over them at its
// alpha while it crossfades.
static void groundMixRows(int y0, int y1) {
	Uint8 a = ground_of.a;
	bool base = edgesMatch(&edge_stack, &ground), mix = a > 0 && a < 255;
	bool to_pic = mix && ground_of.to_ready && edgesMatch(&edge_to, &ground);
	int w = ground.s->w;
	for (int y = y0; y < y1; y++) {
		Uint32* d = edgesRow(&ground, y);
		if (base)
			memcpy(d, edgesRow(&edge_stack, y), w * 4);
		if (mix)
			mixRow(d, base, to_pic ? edgesRow(&edge_to, y) : NULL, w, a);
	}
}

// Sprite mode: ground's rows [y0, y1) mixed for this ground_gen, those already mixed left as they are.
static void groundRowsMixed(int y0, int y1) {
	if (y0 < 0)
		y0 = 0;
	if (y1 > ground.s->h)
		y1 = ground.s->h;
	if (y0 >= y1)
		return;
	int t = ground_rows.top, b = ground_rows.bottom;
	if (t >= b || y1 < t || y0 > b) { // none mixed yet, or apart from those: these alone
		groundMixRows(y0, y1);
		ground_rows.top = y0, ground_rows.bottom = y1;
		return;
	}
	if (y0 < t)
		groundMixRows(y0, t);
	if (y1 > b)
		groundMixRows(b, y1);
	ground_rows.top = y0 < t ? y0 : t;
	ground_rows.bottom = y1 > b ? y1 : b;
}

// st: the target's picture (its texture: pictureUploadStep). Returns whether a picture shows.
static bool drawPictureSprites(SDL_Surface* screen, HomeArtState st, float p) {
	bool to_ready = to_tex && to_up_y >= to_tex_h;
	Uint8 a = (Uint8)(p * 255.0f + 0.5f);
	// a finished crossfade: the target becomes the stack, alone (one opaque layer from then on), once it is known: its
	// texture whole, or no picture (black). A texture made again under a finished fade (back from a context menu, a
	// re-decode after Fetch art) uploads over a few frames meanwhile, the stack as it was showing until then.
	bool resolved = to_ready || st == HOMEART_NONE || (st == HOMEART_READY && !to_tex);
	if (a == 255 && !to_flattened && resolved) {
		picLayersClear();
		picLayerPush(screen, to_ready ? to_tex : NULL, to_tex_w, to_tex_h, 255, &edge_to);
		to_flattened = true;
	}
	SDL_Rect full = {0, 0, screen->w, screen->h};
	// the stack (or black): opaque over the whole screen, so the background layers under it aren't drawn
	SDL_Texture* base = flat_cur >= 0 ? flat_tex[flat_cur] : blackTexture();
	if (base)
		PLAT_spriteAddUnderOpaque(base, &full);
	if (p > 0.0f && a < 255)
		pictureSprite(screen, to_ready ? to_tex : NULL, to_tex_w, to_tex_h, a);
	groundSprites(screen, to_ready, a);
	return (p < 1.0f && flat_pic) || (to_ready && p > 0.0f);
}

// Sprites or the CPU, as the frame is drawn: a switch carries the from layer over as far as it can. Into sprites the
// CPU's from picture becomes the stack's base (a texture of it); out of sprites the stack isn't on the CPU, so a
// crossfade cut short there starts from black (only under a context menu opened mid-fade).
static void switchMode(SDL_Surface* screen, bool spr) {
	picLayersClear();
	toTexFree();
	if (spr && from_valid && pic_from && fadeProgress() < 1.0f) { // (a finished crossfade's target covers it)
		SDL_Texture* t = PLAT_textureFromSurface(pic_from);
		Edges e = {0};
		edgesCopy(&e, screen, pic_from);
		picLayerPush(screen, t, pic_from->w, pic_from->h, 255, &e);
		edgesFree(&e);
		PLAT_freeTexture(t);
	} else if (spr && fade_started && fadeProgress() >= 1.0f && to_path[0]) {
		// a finished crossfade (back from a context menu): its target's texture in one go, so it is the stack this
		// frame, not black for the few frames a banded upload takes (pictureUploadStep keeps it: same surface, gen)
		SDL_Surface* s = NULL;
		if (HomeArt_backdrop(to_path, screen->w, screen->h, &s) == HOMEART_READY && s &&
			(to_tex = PLAT_textureFromSurface(s)))
			toTexMade(screen, s, HomeArt_lastGen(), s->h);
	}
	from_valid = false;
	if (pic_from) { // sprite mode keeps no CPU copy (3-4 MB); the CPU's next settle makes it again
		GFX_freeSurfaceAndTexture(pic_from);
		pic_from = NULL;
	}
	pic_sprites = spr;
}

// The CPU's picture: both layers are prepared opaque full-screen surfaces, so the crossfade is one exact lerp pass of
// the two straight into the screen (UI_blitOpaque), not a copy and an SDL alpha blit over it. Returns whether a
// picture shows.
static bool drawPicture(SDL_Surface* screen, HomeArtState st, SDL_Surface* to, float p) {
	bool to_ok = st == HOMEART_READY && to;
	bool from_ok = from_valid && pic_from && pic_from->w == screen->w && pic_from->h == screen->h;
	Uint8 a = (Uint8)(p * 255.0f + 0.5f);
	if (to_ok && p > 0.0f && to->w == screen->w && to->h == screen->h) {
		if (p < 1.0f && from_ok) {
			UI_blitOpaque(to, pic_from, 0, 0, to->w, to->h, screen, 0, 0, a);
		} else {
			if (p < 1.0f)
				SDL_FillRect(screen, NULL, SDL_MapRGBA(screen->format, 0, 0, 0, 255));
			UI_blitOpaque(to, NULL, 0, 0, to->w, to->h, screen, 0, 0, p >= 1.0f ? 255 : a);
		}
	} else {
		if (p < 1.0f) {
			if (from_ok)
				UI_blitOpaque(pic_from, NULL, 0, 0, pic_from->w, pic_from->h, screen, 0, 0, 255);
			else
				SDL_FillRect(screen, NULL, SDL_MapRGBA(screen->format, 0, 0, 0, 255));
		} else if (to_ok) {
			SDL_FillRect(screen, NULL, SDL_MapRGBA(screen->format, 0, 0, 0, 255)); // every pixel painted
		}
		if (p > 0.0f) {
			if (to_ok)
				blitCentred(screen, to, a);
			else
				UI_dimRect(screen, NULL, a);
		}
	}
	bool shown = (p < 1.0f && from_valid && pic_from) || (to_ok && p > 0.0f);
	// the edges as drawn, before anything goes over them
	if (shown)
		edgesCopy(&ground, screen, screen);
	else
		ground.pic = false;
	ground_gen++;
	ground_of.valid = false;
	ground_rows.lazy = false;
	return shown;
}

///////////////////////////////////////

static void rowTarget(bool page) {
	float t = page ? CARPIC_ROW_ALPHA : UI_MENU_BAR_ALPHA;
	if (t == row_to)
		return;
	row_from = CarPicture_rowAlpha();
	row_to = t;
	tweenStart(&row_tw);
}

void CarPicture_set(const char* rom_path, unsigned who) {
	if (who != owner) {
		resetPicture();
		owner = who;
		want[0] = '\0';
		rowTarget(who != 0);
		if (!who) {
			edgesFree(&edge_to);
			edgesFree(&edge_stack);
			edgesFree(&ground);
		}
	}
	const char* p = who && rom_path ? rom_path : "";
	if (strcmp(p, want) != 0) {
		snprintf(want, sizeof(want), "%s", p);
		want_at = SDL_GetTicks();
	}
}

bool CarPicture_render(SDL_Surface* screen, bool sprites) {
	pic_on = false;
	busy = false;
	if (!screen || !owner)
		return false;
	if (sprites != pic_sprites)
		switchMode(screen, sprites);
	// the target: the asked picture, once the selection rests on it when it replaces a picture (the first picture,
	// and black, at once)
	bool settling = false;
	if (!to_set || strcmp(want, to_path) != 0) {
		if (to_set && to_path[0] && want[0] && SDL_GetTicks() - want_at < CARPIC_SETTLE_MS) {
			settling = true;
		} else {
			if (to_set && sprites)
				settlePictureSprites(screen);
			else if (to_set)
				settlePicture(screen);
			else
				toTexFree();
			snprintf(to_path, sizeof(to_path), "%s", want);
			to_set = true;
			fade_started = false;
			fade_tw.active = false;
		}
	}

	SDL_Surface* to = NULL;
	HomeArtState st = to_path[0] ? HomeArt_backdrop(to_path, screen->w, screen->h, &to) : HOMEART_NONE;
	unsigned gen = to_path[0] ? HomeArt_lastGen() : 0; // the slot of that picture: keys its texture (sprite mode)
	bool uploading = sprites && pictureUploadStep(screen, st, to, gen);
	if (st != HOMEART_LOADING && !uploading && !fade_started) {
		fade_started = true;
		tweenStart(&fade_tw); // animations off: inactive, so the progress is 1 at once
	}
	float p = fadeProgress();
	pic_on = sprites ? drawPictureSprites(screen, st, p) : drawPicture(screen, st, to, p);
	busy = settling || uploading || (fade_started && p < 1.0f);
	return busy;
}

bool CarPicture_shown(void) {
	return pic_on;
}

Uint8 CarPicture_rowAlpha(void) {
	float p = UI_easeStandard(tweenProgress(&row_tw, CARPIC_FADE_MS));
	return (Uint8)(row_from + (row_to - row_from) * p + 0.5f);
}

bool CarPicture_animating(void) {
	bool rows = tweenTick(&row_tw, CARPIC_FADE_MS);
	return busy || rows;
}

SDL_Surface* CarPicture_edges(int top, int h, unsigned* gen) {
	if (gen)
		*gen = ground_gen;
	if (!(owner && pic_on && ground.pic && ground.s))
		return NULL;
	if (ground_rows.lazy)
		groundRowsMixed(top, top + h);
	return ground.s;
}

void CarPicture_quit(void) {
	CarPicture_set(NULL, 0);
	GFX_freeSurfaceAndTexture(black_px);
	black_px = NULL;
}
