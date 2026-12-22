#ifndef VIEW_COMMON_H
#define VIEW_COMMON_H

// The timing, units, small entry helpers and position key the main-menu views share: Grid (gridview.c), Carousel
// and Backdrop (rowview.c, and through rowview_shared.h the Vertical stack, stackview.c) and Home (home.c),
// and their drawing parts with them (tiles.c, infoband.c, minimal_draw.c). Header-only. Not for any other module.

#include "api.h" // GFX_measureText
#include "config.h"
#include "defines.h"
#include "launcher.h"
#include "menutabs.h"
#include "sdl.h"
#include "types.h"
#include "utils.h"
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

///////////////////////////////////////
// Timing

typedef struct {
	bool active;
	Uint32 start;
} Tween;

static inline bool animationsOn(void) {
	return CFG_getMenuAnimations();
}

static inline float tweenProgress(const Tween* t, Uint32 ms) {
	if (!t->active)
		return 1.0f;
	Uint32 elapsed = SDL_GetTicks() - t->start;
	return elapsed >= ms ? 1.0f : (float)elapsed / (float)ms;
}

static inline void tweenStart(Tween* t) {
	t->active = animationsOn();
	t->start = SDL_GetTicks();
}

// One settled frame: a finished tween reports true once more as it clears.
static inline bool tweenTick(Tween* t, Uint32 ms) {
	if (!t->active)
		return false;
	if (SDL_GetTicks() - t->start >= ms)
		t->active = false;
	return true;
}

///////////////////////////////////////
// Units

// the header and the hint bar: 28 logical each (BAR_HEIGHT), in dp
#define BAR_DP (28.0f * 42.0f / 30.0f)

static inline float pxPerDp(void) {
	return FIXED_SCALE * 30.0f / 42.0f;
}

// dp as px, rounded half up: floored, so below -0.5 px it rounds down where a cast toward zero would round up.
static inline int View_dpPx(float dp) {
	return (int)floorf(dp * pxPerDp() + 0.5f);
}

// FIXED_SCALE in hundredths: a key that tells 2.25 from 2.5 (an (int) cast truncates both to 2).
static inline int View_scaleKey(void) {
	return (int)lroundf(FIXED_SCALE * 100.0f);
}

static inline float pxPerSp(void) {
	return FIXED_SCALE * 12.0f / 14.0f;
}

// The tab row's (or the game list's title's) and the hint bar's height: 28 logical each.
static inline int barPx(void) {
	return BAR_HEIGHT;
}

///////////////////////////////////////
// Entries

// An entry's name as shown: its unique name when it has one, less the sorting prefix.
static inline char* View_displayName(Entry* e) {
	char* name = e->unique ? e->unique : e->name;
	trimSortingMeta(&name);
	return name;
}

// top's selection clamped into a list of n (0 when n is 0).
static inline int View_selectedIndex(int n) {
	int s = top->selected;
	if (s >= n)
		s = n - 1;
	return s < 0 ? 0 : s;
}

///////////////////////////////////////
// Text

// A text field that shows something: neither NULL nor "".
static inline bool View_hasText(const char* s) {
	return s && s[0];
}

// Text's drawn width (px); 0 for no font or no text.
static inline int textW(TTF_Font* f, const char* text) {
	int w = 0;
	GFX_measureText(f, text, &w, NULL);
	return w;
}

///////////////////////////////////////
// Cache stamps (FNV-1a, 32-bit; in-memory keys only, never persisted)

static inline Uint32 View_fnv(Uint32 h, const void* data, size_t n) {
	const unsigned char* p = data;
	for (size_t i = 0; i < n; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static inline Uint32 View_fnvStr(Uint32 h, const char* s) {
	return s ? View_fnv(h, s, strlen(s) + 1) : View_fnv(h, "\xff", 1); // NULL (no name while loading) differs from ""
}

///////////////////////////////////////
// The position's key

// What a view's position belongs to: the list (Directory serial top, 0 = none, and tab generation), its length, the
// screen width, the scale (View_scaleKey) and the view's kind. A change of any snaps the position.
typedef struct {
	unsigned top, gen;
	int n, screen_w, scale, kind;
} ViewSeen;

// No change since the last record (records nothing). A forgotten list (top 0) is never the same: no Directory has
// serial 0.
static inline bool ViewSeen_same(const ViewSeen* s, int n, int screen_w, int scale_key, int kind) {
	return s->top != 0 && top->serial == s->top && MenuTabs_generation() == s->gen && n == s->n &&
		   screen_w == s->screen_w && scale_key == s->scale && kind == s->kind;
}

// Records the current key; true when it differs from the last one (snap). other_screen: the last frame showed another
// screen (snap too).
static inline bool ViewSeen_sync(ViewSeen* s, int n, int screen_w, int scale_key, int kind, bool other_screen) {
	if (!other_screen && ViewSeen_same(s, n, screen_w, scale_key, kind))
		return false;
	*s = (ViewSeen){top->serial, MenuTabs_generation(), n, screen_w, scale_key, kind};
	return true;
}

#endif
