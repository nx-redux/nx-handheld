#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "config.h"
#include "rgba.h"
#include "text_shape.h"
#include "text_wrap.h"
#include "utils.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

GFX_Fonts font = {0};
GFX_Fonts font_ar = {0}; // secondary Arabic font (MiSans Arabic), same sizes as `font`

// Resolver for fonts outside `font` (common/ui/ui_font.c's runtime cache registers one).
static TTF_Font* (*fallback_resolver)(TTF_Font* primary) = NULL;

void GFX_setFallbackFontResolver(TTF_Font* (*resolver)(TTF_Font* primary)) {
	fallback_resolver = resolver;
}

const char* GFX_getArabicFontPath(void) {
	static char path[MAX_PATH];
	if (!path[0])
		snprintf(path, sizeof(path), "%s/font1-arabic.ttf", RES_PATH);
	return path;
}

// The Arabic-font counterpart of a primary size-font, or of a font the registered resolver knows (NULL if
// the Arabic font failed to load or `primary` is unknown).
TTF_Font* GFX_fallbackFontFor(TTF_Font* primary) {
	if (primary == font.xlarge)
		return font_ar.xlarge;
	if (primary == font.title)
		return font_ar.title;
	if (primary == font.large)
		return font_ar.large;
	if (primary == font.medium)
		return font_ar.medium;
	if (primary == font.small)
		return font_ar.small;
	if (primary == font.tiny)
		return font_ar.tiny;
	if (primary == font.micro)
		return font_ar.micro;
	if (primary == font.hint)
		return font_ar.hint;
	if (primary == font.badge)
		return font_ar.badge;
	return fallback_resolver ? fallback_resolver(primary) : NULL;
}

static SDL_Surface* apply_text_alpha(SDL_Surface* surf, Uint8 a) {
	if (surf && a < 255) {
		SDL_SetSurfaceBlendMode(surf, SDL_BLENDMODE_BLEND);
		SDL_SetSurfaceAlphaMod(surf, a);
	}
	return surf;
}

// The font to draw `*text` with. Arabic text is replaced by its visual form in `visual` and takes the Arabic font, which
// also covers Latin and digits, so a mixed string needs no per-run compositing. Without that font it stays on `primary`
// (tofu).
static TTF_Font* shapeText(TTF_Font* primary, const char** text, char* visual, int visual_size) {
	if (!TextShape_hasArabic(*text) || TextShape_toVisual(*text, visual, visual_size) <= 0)
		return primary;
	*text = visual;
	TTF_Font* fb = GFX_fallbackFontFor(primary);
	return fb ? fb : primary;
}

static SDL_Surface* render_text_internal(TTF_Font* primary, const char* text, SDL_Color color) {
	if (!primary || !text || !text[0])
		return NULL;
	Uint8 alpha = color.a ? color.a : 255; // an alpha-less SDL_Color literal means opaque
	color.a = 255;
	char visual[1024];
	TTF_Font* drawn = shapeText(primary, &text, visual, sizeof(visual));
	return apply_text_alpha(TTF_RenderUTF8_Blended(drawn, text, color), alpha);
}

SDL_Surface* GFX_renderText(TTF_Font* primary, const char* utf8, SDL_Color color) {
	return render_text_internal(primary, utf8, color);
}

void GFX_measureText(TTF_Font* primary, const char* utf8, int* w, int* h) {
	if (w)
		*w = 0;
	if (h)
		*h = 0;
	if (!primary || !utf8 || !utf8[0])
		return;
	char visual[1024];
	TTF_Font* drawn = shapeText(primary, &utf8, visual, sizeof(visual));
	TTF_SizeUTF8(drawn, utf8, w, h);
}

static SDL_Surface* GFX_renderTextWrapped(TTF_Font* primary, const char* utf8, SDL_Color color, uint32_t wrap_w) {
	if (!primary || !utf8 || !utf8[0])
		return NULL;
	Uint8 alpha = color.a ? color.a : 255; // an alpha-less SDL_Color literal means opaque
	color.a = 255;
	char visual[1024];
	TTF_Font* drawn = shapeText(primary, &utf8, visual, sizeof(visual));
	return apply_text_alpha(TTF_RenderUTF8_Blended_Wrapped(drawn, utf8, color, wrap_w), alpha);
}

uint32_t THEME_COLOR1 = 0;
uint32_t THEME_COLOR2 = 0;
uint32_t THEME_COLOR3 = 0;
uint32_t THEME_COLOR4 = 0;
uint32_t THEME_COLOR5 = 0;
uint32_t THEME_COLOR6 = 0;
uint32_t THEME_COLOR7 = 0;
SDL_Color ALT_BUTTON_TEXT_COLOR = {0};

static inline uint32_t mapUint(uint32_t rgba) {
	return SDL_MapRGBA(GFX_getScreen()->format, RGBA_r(rgba), RGBA_g(rgba), RGBA_b(rgba), RGBA_a(rgba));
}


// ---- Cached text rendering ----------------------------------------------
// TTF_RenderUTF8_Blended is expensive (per-glyph FreeType rasterization). List
// animations redraw every visible row each frame; without caching that starves
// the 60fps budget. Entries are keyed on (font, text, color) — a theme colour
// change simply produces new keys, so only a font reload needs invalidation.
#define TEXT_CACHE_SIZE 48
typedef struct {
	TTF_Font* font;
	SDL_Color color;
	char text[256];
	SDL_Surface* surf;
	uint32_t lru;
} TextCacheEntry;
static TextCacheEntry text_cache[TEXT_CACHE_SIZE];
static uint32_t text_cache_lru = 0;

// ---- Cached text fitting ---------------------------------------------------
// A list row's pill width is its text measured, and a text too wide for its row truncated (a measure per candidate
// length): every visible row, every frame of a glide or a held D-pad. Kept per (font, text, room), so a row the list
// keeps showing isn't measured again; dropped with the text cache (a font reload).
#define FIT_CACHE_SIZE 64
typedef struct {
	TTF_Font* font;
	int avail, padding;
	Uint32 hash;
	char text[256];
	int raw_w;		// the text's own width
	char fit[256];	// the text as it fits the room (itself when it does)
	bool truncated; // fit is the truncated text
	uint32_t lru;
} FitCacheEntry;
static FitCacheEntry fit_cache[FIT_CACHE_SIZE];
static uint32_t fit_cache_lru = 0;

static void fitCacheForget(TTF_Font* font) {
	for (int i = 0; i < FIT_CACHE_SIZE; i++)
		if (!font || fit_cache[i].font == font)
			fit_cache[i] = (FitCacheEntry){0};
	if (!font)
		fit_cache_lru = 0;
}

bool GFX_fitTextCached(TTF_Font* font, const char* text, char* out, size_t out_size, int avail, int padding,
					   int* raw_w) {
	size_t len = text ? strlen(text) : 0;
	if (!font || !text || len >= sizeof(fit_cache[0].text)) { // uncached: as measured and truncated directly
		int w = 0;
		GFX_measureText(font, text, &w, NULL);
		if (raw_w)
			*raw_w = w;
		if (w + padding > avail) {
			GFX_truncateText(font, text, out, out_size, avail, padding);
			return true;
		}
		snprintf(out, out_size, "%s", text ? text : "");
		return false;
	}
	Uint32 hash = 2166136261u;
	for (const unsigned char* c = (const unsigned char*)text; *c; c++)
		hash = (hash ^ *c) * 16777619u;
	FitCacheEntry* slot = &fit_cache[0];
	for (int i = 0; i < FIT_CACHE_SIZE; i++) {
		FitCacheEntry* e = &fit_cache[i];
		if (e->font == font && e->hash == hash && e->avail == avail && e->padding == padding &&
			strcmp(e->text, text) == 0) {
			e->lru = ++fit_cache_lru;
			if (raw_w)
				*raw_w = e->raw_w;
			snprintf(out, out_size, "%s", e->fit);
			return e->truncated;
		}
		if (e->lru < slot->lru)
			slot = e;
	}
	FitCacheEntry e = {.font = font, .avail = avail, .padding = padding, .hash = hash};
	memcpy(e.text, text, len + 1);
	GFX_measureText(font, text, &e.raw_w, NULL);
	e.truncated = e.raw_w + padding > avail;
	if (e.truncated)
		GFX_truncateText(font, text, e.fit, sizeof(e.fit), avail, padding);
	else
		memcpy(e.fit, text, len + 1);
	e.lru = ++fit_cache_lru;
	*slot = e;
	if (raw_w)
		*raw_w = e.raw_w;
	snprintf(out, out_size, "%s", e.fit);
	return e.truncated;
}

static void GFX_clearTextCache(void) {
	for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
		if (text_cache[i].surf)
			GFX_freeSurfaceAndTexture(text_cache[i].surf); // a List row drew it as a GPU sprite
		text_cache[i] = (TextCacheEntry){0};
	}
	text_cache_lru = 0;
	fitCacheForget(NULL);
	PLAT_forgetScrollText(NULL);
}

void GFX_forgetFontText(TTF_Font* font) {
	if (!font)
		return;
	fitCacheForget(font);
	PLAT_forgetScrollText(font);
	for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
		if (text_cache[i].surf && text_cache[i].font == font) {
			GFX_freeSurfaceAndTexture(text_cache[i].surf); // a List row drew it as a GPU sprite
			text_cache[i] = (TextCacheEntry){0};
		}
	}
}

SDL_Surface* GFX_getCachedText(TTF_Font* font, const char* text, SDL_Color color) {
	if (!font || !text || !text[0])
		return NULL;
	if (strlen(text) >= sizeof(text_cache[0].text))
		return NULL; // oversized — caller falls back to a direct render

	int free_slot = -1;
	int lru_slot = 0;
	for (int i = 0; i < TEXT_CACHE_SIZE; i++) {
		TextCacheEntry* e = &text_cache[i];
		if (!e->surf) {
			if (free_slot < 0)
				free_slot = i;
			continue;
		}
		if (e->font == font && e->color.r == color.r && e->color.g == color.g &&
			e->color.b == color.b && e->color.a == color.a &&
			strcmp(e->text, text) == 0) {
			e->lru = ++text_cache_lru;
			return e->surf;
		}
		if (text_cache[lru_slot].surf && e->lru < text_cache[lru_slot].lru)
			lru_slot = i;
	}

	SDL_Surface* surf = render_text_internal(font, text, color);
	if (!surf)
		return NULL;

	int slot = (free_slot >= 0) ? free_slot : lru_slot;
	if (text_cache[slot].surf)
		GFX_freeSurfaceAndTexture(text_cache[slot].surf); // a List row drew it as a GPU sprite
	text_cache[slot].font = font;
	text_cache[slot].color = color;
	strncpy(text_cache[slot].text, text, sizeof(text_cache[slot].text) - 1);
	text_cache[slot].text[sizeof(text_cache[slot].text) - 1] = '\0';
	text_cache[slot].surf = surf;
	text_cache[slot].lru = ++text_cache_lru;
	return surf;
}

// The path GFX_loadSystemFont last opened, for runtime font caches (common/ui/ui_font.c) that open the same
// face at other sizes; and their close hook, run before every system-font (re)load (font change)
// and in GFX_quit so they reopen at the new font/scale.
static char system_font_path[MAX_PATH];
static void (*font_reload_hook)(void) = NULL;

const char* GFX_getSystemFontPath(void) {
	if (!system_font_path[0])
		snprintf(system_font_path, sizeof(system_font_path), "%s/font1.ttf", RES_PATH);
	return system_font_path;
}

void GFX_setFontReloadHook(void (*hook)(void)) {
	font_reload_hook = hook;
}

static void closeFonts(GFX_Fonts* fonts) {
	TTF_CloseFont(fonts->xlarge);
	TTF_CloseFont(fonts->title);
	TTF_CloseFont(fonts->large);
	TTF_CloseFont(fonts->medium);
	TTF_CloseFont(fonts->small);
	TTF_CloseFont(fonts->tiny);
	TTF_CloseFont(fonts->micro);
	TTF_CloseFont(fonts->hint);
	TTF_CloseFont(fonts->badge);
	memset(fonts, 0, sizeof(*fonts));
}

static void openFonts(GFX_Fonts* fonts, const char* path) {
	fonts->xlarge = TTF_OpenFont(path, SCALE1(FONT_XLARGE));
	fonts->title = TTF_OpenFont(path, SCALE1(FONT_TITLE));
	fonts->large = TTF_OpenFont(path, SCALE1(FONT_LARGE));
	fonts->medium = TTF_OpenFont(path, SCALE1(FONT_MEDIUM));
	fonts->small = TTF_OpenFont(path, SCALE1(FONT_SMALL));
	fonts->tiny = TTF_OpenFont(path, SCALE1(FONT_TINY));
	fonts->micro = TTF_OpenFont(path, SCALE1(FONT_MICRO));
	fonts->hint = TTF_OpenFont(path, NX_DP(HINT_LABEL_DP));
	fonts->badge = TTF_OpenFont(path, NX_DP(HINT_BADGE_DP));
}

int GFX_loadSystemFont(const char* fontPath) {
	// Load/Reload fonts
	if (!TTF_WasInit())
		TTF_Init();

	// Runtime font caches close first (dropping their cached text), then reopen lazily on fontPath.
	if (font_reload_hook)
		font_reload_hook();
	if (fontPath && fontPath != system_font_path)
		snprintf(system_font_path, sizeof(system_font_path), "%s", fontPath);

	// Cached text surfaces hold now-dangling font pointers; drop them all.
	GFX_clearTextCache();

	closeFonts(&font);
	openFonts(&font, fontPath);

	// Secondary Arabic font (fixed path — independent of the primary UI font).
	// Missing file => NULL entries => Arabic falls back to primary (tofu), no crash.
	const char* arPath = GFX_getArabicFontPath();
	closeFonts(&font_ar);
	openFonts(&font_ar, arPath);

	return 0;
}

int GFX_updateColors(void) {
	THEME_COLOR1 = mapUint(CFG_getColor(1));
	THEME_COLOR2 = mapUint(CFG_getColor(2));
	THEME_COLOR3 = mapUint(CFG_getColor(3));
	THEME_COLOR4 = mapUint(CFG_getColor(4));
	THEME_COLOR5 = mapUint(CFG_getColor(5));
	THEME_COLOR6 = mapUint(CFG_getColor(6));
	THEME_COLOR7 = mapUint(CFG_getColor(7));
	ALT_BUTTON_TEXT_COLOR = uintToColour(CFG_getColor(3));

	return 0;
}

static int GFX_measureWidth(void* ctx, const char* utf8) {
	int w;
	GFX_measureText((TTF_Font*)ctx, utf8, &w, NULL);
	return w;
}

int GFX_truncateText(TTF_Font* font, const char* in_name, char* out_name, size_t out_size, int max_width,
					 int padding) {
	if (!out_name || out_size == 0)
		return 0;
	return TextWrap_truncate(GFX_measureWidth, font, in_name, out_name, out_size, max_width, padding);
}

int GFX_wrapText(TTF_Font* font, char* str, int max_width, int max_lines) {
	return TextWrap_wrap(GFX_measureWidth, font, str, max_width, max_lines);
}

static int blitCenteredLine(TTF_Font* font, const char* line, SDL_Color color, SDL_Surface* surface, int y) {
	SDL_Surface* line_surface = GFX_renderText(font, line, color);
	if (line_surface) {
		SDL_BlitSurface(line_surface, NULL, surface, &(SDL_Rect){surface->w / 2 - line_surface->w / 2, y});
		y += line_surface->h;
		SDL_FreeSurface(line_surface);
	}
	return y;
}

// Word-wraps text to max_width, with each '\n' as a hard break; the last
// allowed line ends in "..." when text remains.
int GFX_blitWrappedText(TTF_Font* font, const char* text, int max_width, int max_lines, SDL_Color color, SDL_Surface* surface, int y) {
	if (!text || !text[0])
		return y;

	char* text_copy = strdup(text);
	if (!text_copy)
		return y;

	const char* blank = " \r\t\n";
	char line[512] = "";
	int line_num = 0;
	int done = 0;
	char* rest = text_copy;
	char* para;
	while (!done && (para = strsep(&rest, "\n"))) {
		char* save = NULL;
		for (char* word = strtok_r(para, blank, &save); word; word = strtok_r(NULL, blank, &save)) {
			char test_line[512];
			if (line[0] == '\0') {
				snprintf(test_line, sizeof(test_line), "%s", word);
			} else {
				snprintf(test_line, sizeof(test_line), "%s %s", line, word);
			}

			int test_width, test_height;
			GFX_measureText(font, test_line, &test_width, &test_height);

			if (test_width > max_width && line[0] != '\0') {
				if (!max_lines || line_num < max_lines - 1) {
					y = blitCenteredLine(font, line, color, surface, y);
					line_num++;
					snprintf(line, sizeof(line), "%s", word);
				} else {
					char truncated[516];
					snprintf(truncated, sizeof(truncated), "%s...", line);
					y = blitCenteredLine(font, truncated, color, surface, y);
					line[0] = '\0';
					done = 1;
					break;
				}
			} else {
				snprintf(line, sizeof(line), "%s", test_line);
			}
		}
		// end of paragraph: hard break, unless nothing but blank text follows
		if (!done && line[0] != '\0' && rest && rest[strspn(rest, blank)]) {
			if (!max_lines || line_num < max_lines - 1) {
				y = blitCenteredLine(font, line, color, surface, y);
				line_num++;
			} else {
				char truncated[516];
				snprintf(truncated, sizeof(truncated), "%s...", line);
				y = blitCenteredLine(font, truncated, color, surface, y);
				done = 1;
			}
			line[0] = '\0';
		}
	}

	if (line[0] != '\0')
		y = blitCenteredLine(font, line, color, surface, y);

	free(text_copy);
	return y;
}

void GFX_blitMessage(TTF_Font* font, char* msg, SDL_Surface* dst, SDL_Rect* dst_rect) {
	SDL_Rect full_rect;
	if (!dst_rect) {
		full_rect = (SDL_Rect){0, 0, dst->w, dst->h};
		dst_rect = &full_rect;
	}

	if (dst_rect->w <= 0 || dst_rect->h <= 0)
		return;

#define TEXT_BOX_MAX_ROWS 16
	SDL_Surface* rows[TEXT_BOX_MAX_ROWS];
	int row_h[TEXT_BOX_MAX_ROWS];
	int row_count = 0;
	int line_height = TTF_FontHeight(font);
	int rendered_height = 0;

	// a row too wide for the box is wrapped inside its surface, so its height is only known once rendered
	const char* next = msg;
	while (next && row_count < TEXT_BOX_MAX_ROWS) {
		size_t len = strcspn(next, "\n");
		char line[256];
		size_t kept = MIN(len, sizeof(line) - 1);
		memcpy(line, next, kept);
		line[kept] = '\0';
		next = next[len] ? next + len + 1 : NULL;

		SDL_Surface* text = GFX_renderTextWrapped(font, line, COLOR_WHITE, dst_rect->w);
		rows[row_count] = text;
		row_h[row_count] = text ? MAX(line_height, text->h) : line_height;
		rendered_height += row_h[row_count++];
	}

	int y = dst_rect->y + (dst_rect->h - rendered_height) / 2;
	for (int i = 0; i < row_count; i++) {
		if (rows[i]) {
			SDL_BlitSurface(rows[i], NULL, dst, &(SDL_Rect){dst_rect->x + (dst_rect->w - rows[i]->w) / 2, y});
			SDL_FreeSurface(rows[i]);
		}
		y += row_h[i];
	}
}

#define MAX_TEXT_LINES 16
void GFX_blitText(TTF_Font* font, const char* str, int leading, SDL_Color color, SDL_Surface* dst, SDL_Rect* dst_rect) {
	SDL_Rect full_rect;
	if (dst_rect == NULL) {
		full_rect = (SDL_Rect){0, 0, dst->w, dst->h};
		dst_rect = &full_rect;
	}

	const char* lines[MAX_TEXT_LINES];
	int count = 0;

	const char* tmp;
	lines[count++] = str;
	while ((tmp = strchr(lines[count - 1], '\n')) != NULL) {
		if (count + 1 > MAX_TEXT_LINES)
			break;
		lines[count++] = tmp + 1;
	}
	int x = dst_rect->x;
	int y = dst_rect->y;

	SDL_Surface* text;
	char line[256];
	for (int i = 0; i < count; i++) {
		int len;
		if (i + 1 < count)
			len = lines[i + 1] - lines[i] - 1;
		else
			len = strlen(lines[i]);
		if (len < 0)
			len = 0;
		if (len > (int)sizeof(line) - 1) // clamp: a single line may exceed the buffer
			len = sizeof(line) - 1;
		memcpy(line, lines[i], len);
		line[len] = '\0';

		if (len) {
			text = GFX_renderText(font, line, color);
			if (text) {
				SDL_BlitSurface(text, NULL, dst, &(SDL_Rect){x + ((dst_rect->w - text->w) / 2), y + (i * leading)});
				SDL_FreeSurface(text);
			}
		}
	}
}


void GFX_quitFonts(void) {
	if (font_reload_hook)
		font_reload_hook();
	GFX_clearTextCache();
	closeFonts(&font);
	closeFonts(&font_ar);
}
