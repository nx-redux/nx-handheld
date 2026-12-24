#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "defines.h"
#include "api.h"
#include "config.h"
#include "utils.h"
#include "recents.h"
#include "homeart.h"
#include "homeart_internal.h"
#include "homeart_model.h"
#include "placeholder_art.h"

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
static SDL_atomic_t loadedFlag;
static SDL_atomic_t changes; // finished loads and forgets (HomeArt_changes)

///////////////////////////////////////
// The slot being built (worker thread)

// The slot being built and its gen at pick time (worker thread only). Between the stages the build checks whether the
// UI thread evicted or forgot the slot meanwhile (art scrolled past) and stops early; the hand-back's gen check
// still drops a result that loses the race after the last check.
static const Slot* buildSlot = NULL;
static unsigned buildGen = 0;

bool cancelled(void) {
	if (!buildSlot)
		return false;
	SDL_LockMutex(mutex);
	bool gone = !buildSlot->used || buildSlot->gen != buildGen;
	SDL_UnlockMutex(mutex);
	return gone;
}

// Frees s and returns true when the build was cancelled.
bool dropIfCancelled(SDL_Surface* s) {
	if (!cancelled())
		return false;
	if (s)
		SDL_FreeSurface(s);
	return true;
}

///////////////////////////////////////
// Worker

static int workerMain(void* arg) {
	(void)arg;
	PWR_pinHelperThread(); // the app's helper core set, when one is recorded (no-op otherwise)
	SDL_LockMutex(mutex);
	for (;;) {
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

HomeArtState HomeArt_continue(const char* rom_path, const char* preview_path, int w, int h, SDL_Surface** out) {
	return lookup(KIND_CONTINUE, rom_path, preview_path, w, h, 0, out, NULL, NULL);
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
