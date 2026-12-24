#include <stdio.h>
#include <string.h>
#include "ui_list.h"
#include "api.h"
#include "defines.h"
#include "config.h"
#include "ui_draw.h"
#include "text_shape.h"
#include "ui_menubar.h"
#include "ui_buttonhintbar.h"
#include "ui_list_layout.h"
#include "ui_text_sizes.h"
#include "ui_font.h"
#include "ui_accent.h"
#include "ui_fade.h"
#include "ui_ease.h"

// ============================================
// List Layout
// ============================================

ListLayout UI_calcListLayoutEx(SDL_Surface* screen, int avail_top, int avail_bottom, int row_h, int rows_wanted) {
	ListLayout layout;
	layout.avail_top = avail_top >= 0 ? avail_top : UI_pageTitleBandTop();
	layout.avail_bottom = avail_bottom >= 0 ? avail_bottom : UI_buttonHintIconTop(screen->h);
	// the pill runs from UI_listPillX() to as far short of the right edge, its text ending on the side margin there too
	layout.max_width = screen->w - UI_listEdgeInset() - UI_listPillX();
	layout.item_h = row_h;
	UI_listLayoutSetRowHeight(&layout, row_h, rows_wanted);
	return layout;
}

ListLayout UI_calcListLayout(SDL_Surface* screen) {
	return UI_calcListLayoutEx(screen, -1, -1, SCALE1(PILL_SIZE), 0);
}

void UI_listLayoutSetRowHeight(ListLayout* layout, int row_h, int rows_wanted) {
	UIListBlock b = UI_listBlock(layout->avail_top, layout->avail_bottom, row_h, rows_wanted);
	layout->item_h = row_h;
	layout->items_per_page = b.rows;
	layout->list_y = b.top;
	layout->list_h = b.rows * row_h;
	layout->strip = b.strip;
}

// The pill's end off the screen's sides: the side margin less the pill's padding (about 6 dp on every device), so a
// pill clears the screen's frame on both sides.
int UI_listEdgeInset(void) {
	return UI_listPillX();
}

// The screen's side margin (nx_edge.h): a row's text starts where the main menu's tab words and tiles do.
int UI_listTextX(void) {
	return NX_DP(NX_EDGE_DP);
}

int UI_listPillXFor(int text_x) {
	// The pill pads its text by SCALE1(BUTTON_PADDING) (14 dp), so its edge sits that far left.
	int x = text_x - SCALE1(BUTTON_PADDING);
	return x > 0 ? x : 0;
}

int UI_listPillX(void) {
	return UI_listPillXFor(UI_listTextX());
}

// ============================================
// Pill Rendering (stateless)
// ============================================

int UI_calcListPillWidth(TTF_Font* font, const char* text, char* truncated, int max_width, int prefix_width) {
	int available_width = max_width - prefix_width;
	int padding = SCALE1(BUTTON_PADDING * 2);

	int raw_text_w = 0;
	if (GFX_fitTextCached(font, text, truncated, UI_LIST_TRUNC_SIZE, available_width, padding, &raw_text_w))
		return max_width;
	return MIN(max_width, prefix_width + raw_text_w + padding);
}

// The selection pill's fill: the accent, screen-mapped like the THEME_COLORn it replaces (the GFX_*Color blits decode
// it with the screen's format).
static uint32_t accentPill(void) {
	return UI_accentMapped(GFX_getScreen()->format);
}

void UI_drawListItemBg(SDL_Surface* dst, SDL_Rect* rect, bool selected) {
	if (selected) {
		GFX_blitPillColor(ASSET_WHITE_PILL, dst, rect, accentPill(), RGB_WHITE);
	}
}

bool UI_listItemBgSprites(const SDL_Rect* rect, const SDL_Rect* clip) {
	return GFX_pillSprites(ASSET_WHITE_PILL, rect, accentPill(), clip);
}

// The frame's List rows (UI_listRowsBegin .. UI_listRowsEnd): the body's clip and the unlit names' ink.
static struct {
	bool on;
	bool has_area;
	SDL_Rect area;
	Uint8 alpha;
} rows_look;

void UI_listRowsBegin(const SDL_Rect* area, Uint8 unlit_alpha) {
	rows_look.on = true;
	rows_look.has_area = area != NULL;
	if (area)
		rows_look.area = *area;
	rows_look.alpha = unlit_alpha;
}

void UI_listRowsEnd(void) {
	rows_look.on = false;
}

// A row's text alpha: full on the lit row and outside the rows' scope.
static Uint8 rowsAlpha(bool selected) {
	return rows_look.on && !selected ? rows_look.alpha : 255;
}

// clip narrowed to the rows' body (a row partly past it), into *out. False when nothing of it is left.
static bool rowsClip(const SDL_Rect* clip, SDL_Rect* out) {
	if (!rows_look.on || !rows_look.has_area) {
		*out = *clip;
		return true;
	}
	return SDL_IntersectRect(clip, &rows_look.area, out);
}

// A cached text surface as a sprite at (x, y), cut at max_w px and clipped to clip, in the rows' look (a lit row at
// full ink). False when the text isn't cacheable (the caller draws it the software way).
static bool textSprite(TTF_Font* font, const char* text, SDL_Color color, int x, int y, int max_w, const SDL_Rect* clip,
					   bool selected, int* drawn_w) {
	SDL_Surface* surf = GFX_getCachedText(font, text, color);
	SDL_Texture* tex = surf ? PLAT_textureForSurface(surf) : NULL;
	if (!tex)
		return false;
	int w = surf->w > max_w ? max_w : surf->w;
	SDL_Rect cut;
	if (w > 0 && rowsClip(clip, &cut))
		PLAT_spriteAdd(tex, &(SDL_Rect){0, 0, w, surf->h}, &(SDL_Rect){x, y, w, surf->h}, rowsAlpha(selected), &cut);
	if (drawn_w)
		*drawn_w = surf->w;
	return true;
}

bool UI_listItemTextSprite(const char* text, TTF_Font* font, int text_x, int text_y, int max_text_width,
						   bool selected) {
	if (!text || !text[0])
		return true;
	SDL_Rect clip = {text_x, text_y, max_text_width, TTF_FontHeight(font)};
	return textSprite(font, text, UI_getListTextColor(selected), text_x, text_y, max_text_width, &clip, selected, NULL);
}

bool UI_listItemTextFits(const char* text, TTF_Font* font, int max_text_width, bool selected) {
	if (!text || !text[0])
		return true;
	SDL_Surface* surf = GFX_getCachedText(font, text, UI_getListTextColor(selected));
	return surf && surf->w <= max_text_width;
}

bool UI_listItemTextDimSuffixSprite(const char* name, const char* suffix, TTF_Font* font, int text_x, int text_y,
									int max_text_width, bool selected) {
	SDL_Rect clip = {text_x, text_y, max_text_width, TTF_FontHeight(font)};
	int name_w = 0;
	if (name && name[0] &&
		!textSprite(font, name, UI_getListTextColor(selected), text_x, text_y, max_text_width, &clip, selected,
					&name_w))
		return false;
	if (suffix && suffix[0] && name_w < max_text_width)
		return textSprite(font, suffix, COLOR_DARK_TEXT, text_x + name_w, text_y, max_text_width - name_w, &clip,
						  selected, NULL);
	return true;
}

SDL_Texture* UI_listItemMarqueeHoldSprite(const ScrollTextState* state, TTF_Font* font, int text_x, int text_y,
										  bool selected) {
	if (!state->text[0] || state->needs_scroll)
		return NULL;
	SDL_Color color = UI_getListTextColor(selected);
	SDL_Surface* surf = GFX_getCachedText(font, state->text, color);
	if (!surf) {
		// a title too long for the text cache: one owned render, kept until the title or its colour changes
		static SDL_Surface* own = NULL;
		static char own_text[sizeof(state->text)];
		static SDL_Color own_color;
		static TTF_Font* own_font = NULL;
		if (!own || own_font != font || strcmp(own_text, state->text) != 0 || own_color.r != color.r ||
			own_color.g != color.g || own_color.b != color.b || own_color.a != color.a) {
			if (own) {
				PLAT_freeSurfaceTexture(own);
				SDL_FreeSurface(own);
			}
			own = GFX_renderText(font, state->text, color);
			strcpy(own_text, state->text);
			own_color = color;
			own_font = font;
		}
		surf = own;
	}
	SDL_Texture* tex = surf ? PLAT_textureForSurface(surf) : NULL;
	if (!tex)
		return NULL;
	int max_w = state->max_width;
	int w = surf->w > max_w ? max_w : surf->w;
	// as ScrollText_render's hold: an overflowing RTL title shows its right edge (the start of the Arabic)
	int src_x = (state->rtl && surf->w > max_w) ? surf->w - max_w : 0;
	SDL_Rect cut;
	if (w > 0 && rowsClip(&(SDL_Rect){text_x, text_y, max_w, TTF_FontHeight(font)}, &cut))
		PLAT_spriteAdd(tex, &(SDL_Rect){src_x, 0, w, surf->h}, &(SDL_Rect){text_x, text_y, w, surf->h}, 255, &cut);
	return tex;
}

SDL_Color UI_getListTextColor(bool selected) {
	return selected ? UI_onAccent() : uintToColour(THEME_COLOR4_255);
}

ListItemPos UI_renderListItemPill(SDL_Surface* screen, ListLayout* layout,
								  TTF_Font* font, const char* text,
								  char* truncated, int y, bool selected,
								  int prefix_width) {
	ListItemPos pos;

	pos.pill_width = UI_calcListPillWidth(font, text, truncated, layout->max_width, prefix_width);

	SDL_Rect pill_rect = {UI_listPillX(), y, pos.pill_width, layout->item_h};
	UI_drawListItemBg(screen, &pill_rect, selected);

	pos.text_x = UI_listPillX() + SCALE1(BUTTON_PADDING);
	pos.text_y = y + (layout->item_h - TTF_FontHeight(font)) / 2;

	return pos;
}

// Intersect the current clip with a list-item text run at (text_x, text_y) of
// size (max_text_width x font height) and set it, saving the previous clip in
// *old_clip. Returns false (clip left untouched) when the intersection is
// empty, so the caller can skip drawing. Pair with list_text_end_clip.
static bool list_text_begin_clip(SDL_Surface* screen, int text_x, int text_y, int max_text_width, TTF_Font* font, SDL_Rect* old_clip) {
	SDL_GetClipRect(screen, old_clip);
	SDL_Rect clip = {text_x, text_y, max_text_width, TTF_FontHeight(font)};
	if (old_clip->w > 0 && old_clip->h > 0) {
		int left = clip.x > old_clip->x ? clip.x : old_clip->x;
		int top = clip.y > old_clip->y ? clip.y : old_clip->y;
		int right = (clip.x + clip.w) < (old_clip->x + old_clip->w) ? (clip.x + clip.w) : (old_clip->x + old_clip->w);
		int bottom = (clip.y + clip.h) < (old_clip->y + old_clip->h) ? (clip.y + clip.h) : (old_clip->y + old_clip->h);
		if (right > left && bottom > top) {
			clip = (SDL_Rect){left, top, right - left, bottom - top};
		} else {
			return false;
		}
	}
	SDL_SetClipRect(screen, &clip);
	return true;
}

// Restore the clip saved by list_text_begin_clip.
static void list_text_end_clip(SDL_Surface* screen, const SDL_Rect* old_clip) {
	if (old_clip->w > 0 && old_clip->h > 0)
		SDL_SetClipRect(screen, old_clip);
	else
		SDL_SetClipRect(screen, NULL);
}

void UI_renderListItemText(SDL_Surface* screen, ScrollTextState* scroll_state,
						   const char* text, TTF_Font* font,
						   int text_x, int text_y, int max_text_width,
						   bool selected) {
	SDL_Color text_color = UI_getListTextColor(selected);

	SDL_Rect old_clip;
	if (!list_text_begin_clip(screen, text_x, text_y, max_text_width, font, &old_clip))
		return;

	if (selected && scroll_state) {
		// Logical text + primary font: the marquee's own renders go through the
		// Arabic-aware GFX_renderText/measureText (single shaping point), and
		// ScrollText picks the RTL scroll direction from the text itself.
		ScrollText_update(scroll_state, text, font, max_text_width,
						  text_color, screen, text_x, text_y, true);
	} else {
		// Cached surface (owned by the cache — do NOT free). Falls back to a
		// one-off render+free only for oversized strings the cache rejects.
		SDL_Surface* text_surf = GFX_getCachedText(font, text, text_color);
		bool owned = false;
		if (!text_surf) {
			text_surf = GFX_renderText(font, text, text_color);
			owned = true;
		}
		if (text_surf) {
			SDL_Rect src = {0, 0, text_surf->w > max_text_width ? max_text_width : text_surf->w, text_surf->h};
			// an unlit row of the frame's List: the cached surface is shared, so its alpha goes back after
			SDL_SetSurfaceAlphaMod(text_surf, rowsAlpha(selected));
			SDL_BlitSurface(text_surf, &src, screen, &(SDL_Rect){text_x, text_y, 0, 0});
			SDL_SetSurfaceAlphaMod(text_surf, 255);
			if (owned)
				SDL_FreeSurface(text_surf);
		}
	}

	list_text_end_clip(screen, &old_clip);
}

void UI_renderListItemTextDimSuffix(SDL_Surface* screen,
									const char* name, const char* suffix,
									TTF_Font* font, int text_x, int text_y,
									int max_text_width, bool selected) {
	SDL_Rect old_clip;
	if (!list_text_begin_clip(screen, text_x, text_y, max_text_width, font, &old_clip))
		return;

	// Name in the normal list colour. Cached surface is owned by the cache
	// (do NOT free); the fallback render is owned and freed after blitting.
	int name_w = 0;
	SDL_Color name_color = UI_getListTextColor(selected);
	SDL_Surface* name_surf = GFX_getCachedText(font, name, name_color);
	bool name_owned = false;
	if (!name_surf) {
		name_surf = GFX_renderText(font, name, name_color);
		name_owned = true;
	}
	Uint8 alpha = rowsAlpha(selected); // an unlit row of the frame's List; the cached surfaces are shared: put back
	if (name_surf) {
		SDL_Rect src = {0, 0, name_surf->w > max_text_width ? max_text_width : name_surf->w, name_surf->h};
		SDL_SetSurfaceAlphaMod(name_surf, alpha);
		SDL_BlitSurface(name_surf, &src, screen, &(SDL_Rect){text_x, text_y, 0, 0});
		SDL_SetSurfaceAlphaMod(name_surf, 255);
		name_w = name_surf->w;
		if (name_owned)
			SDL_FreeSurface(name_surf);
	}

	// Suffix (the disambiguator) dimmed in COLOR_DARK_TEXT, right after the
	// name — only while some width remains. src.w is clamped to what's left.
	if (suffix && suffix[0] && name_w < max_text_width) {
		SDL_Surface* suffix_surf = GFX_getCachedText(font, suffix, COLOR_DARK_TEXT);
		bool suffix_owned = false;
		if (!suffix_surf) {
			suffix_surf = GFX_renderText(font, suffix, COLOR_DARK_TEXT);
			suffix_owned = true;
		}
		if (suffix_surf) {
			int avail = max_text_width - name_w;
			SDL_Rect src = {0, 0, suffix_surf->w > avail ? avail : suffix_surf->w, suffix_surf->h};
			SDL_SetSurfaceAlphaMod(suffix_surf, alpha);
			SDL_BlitSurface(suffix_surf, &src, screen, &(SDL_Rect){text_x + name_w, text_y, 0, 0});
			SDL_SetSurfaceAlphaMod(suffix_surf, 255);
			if (suffix_owned)
				SDL_FreeSurface(suffix_surf);
		}
	}

	list_text_end_clip(screen, &old_clip);
}

// ============================================
// Group Label
// ============================================

static void group_label_upper(const char* label, char* upper, int size) {
	int n = 0;
	for (; label[n] && n < size - 1; n++)
		upper[n] = (label[n] >= 'a' && label[n] <= 'z') ? (char)(label[n] - 'a' + 'A') : label[n];
	upper[n] = '\0';
}

void UI_renderGroupLabel(SDL_Surface* dst, const char* label, int x, int y, int row_h, int max_w) {
	if (!dst || !label || !label[0])
		return;
	char upper[256];
	group_label_upper(label, upper, sizeof(upper));
	char fitted[256];
	GFX_truncateText(font.tiny, upper, fitted, sizeof(fitted), max_w, 0);
	SDL_Color c = UI_getListTextColor(0);
	c.a = 0x80;
	SDL_Surface* surf = GFX_renderText(font.tiny, fitted, c);
	if (surf) {
		SDL_BlitSurface(surf, NULL, dst, &(SDL_Rect){x, y + (row_h - TTF_FontHeight(font.tiny)) / 2, 0, 0});
		SDL_FreeSurface(surf);
	}
}

int UI_groupLabelWidth(const char* label) {
	if (!label || !label[0])
		return 0;
	char upper[256];
	group_label_upper(label, upper, sizeof(upper));
	int w = 0;
	GFX_measureText(font.tiny, upper, &w, NULL);
	return w;
}

// ============================================
// Scroll Helpers
// ============================================

TTF_Font* UI_mainListFont(void) {
	int px = (int)TextPx_for(TEXT_MENU_LIST, UIScale_deviceIndex(UI_DEVICE_NAME));
	TTF_Font* f = px > 0 && px != SCALE1(FONT_LARGE) ? UIFont_getPx(px, false) : NULL;
	return f ? f : font.large;
}

// The arrow art is dark grey (0x26, drawn for light grounds): its coverage kept, in white, at UI_SCROLL_ARROW_ALPHA.
// Baked into the pixels (not an alpha mod), so a blend onto a cleared layer and the layer's own blend can't apply it
// twice. Built once (the scale is fixed for the process).
SDL_Surface* UI_scrollArrow(bool up) {
	static SDL_Surface* arrows[2] = {NULL, NULL};
	SDL_Surface** a = &arrows[up ? 0 : 1];
	if (*a)
		return *a;
	int asset = up ? ASSET_SCROLL_UP : ASSET_SCROLL_DOWN;
	SDL_Rect r;
	GFX_assetRect(asset, &r);
	if (r.w <= 0 || r.h <= 0)
		return NULL;
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_FillRect(s, NULL, SDL_MapRGBA(s->format, 255, 255, 255, 0));
	GFX_blitAsset(asset, NULL, s, &(SDL_Rect){0, 0});
	if (SDL_MUSTLOCK(s))
		SDL_LockSurface(s);
	for (int y = 0; y < s->h; y++) {
		Uint32* px = (Uint32*)((Uint8*)s->pixels + y * s->pitch);
		for (int x = 0; x < s->w; x++)
			px[x] = (((px[x] >> 24) * UI_SCROLL_ARROW_ALPHA + 127) / 255) << 24 | 0x00FFFFFF;
	}
	if (SDL_MUSTLOCK(s))
		SDL_UnlockSurface(s);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	*a = s;
	return s;
}

// Scroll fades: black from alpha 0 on the inner side to UI_SCROLL_FADE_ALPHA at the list's
// edge. UI_easedFadeAlpha's curve, edge · (1 − t^p)³, is flat at both ends for p > 1; p = 2.3 is the closest it comes
// to a smoothstep (within 0.042 of 3s² − 2s³ over the whole fade, about 10 of the 230 alpha levels).
#define UI_SCROLL_FADE_DP 20
#define UI_SCROLL_FADE_ALPHA 230
#define UI_SCROLL_FADE_POWER 2.3f

void UI_renderScrollFades(SDL_Surface* screen, int x, int y, int w, int h, bool top, bool bottom) {
	if (!screen || w <= 0 || h <= 0 || (!top && !bottom))
		return;
	int fh = NX_DP(UI_SCROLL_FADE_DP);
	if (fh > h / 2)
		fh = h / 2;
	if (fh <= 0)
		return;
	float edge = UI_SCROLL_FADE_ALPHA / 255.0f;
	if (top)
		UI_blitFade(UI_easedFadeSurface(w, fh, edge, UI_SCROLL_FADE_POWER, true), NULL, screen, x, y);
	if (bottom)
		UI_blitFade(UI_easedFadeSurface(w, fh, edge, UI_SCROLL_FADE_POWER, false), NULL, screen, x, y + h - fh);
}

// One fade in `bg` instead of black: built for the call (a modal draws only on input), rows of the same curve.
static void scroll_fade_over(SDL_Surface* screen, int x, int y, int w, int fh, bool dark_at_top, SDL_Color bg) {
	SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, fh, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return;
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	float edge = UI_SCROLL_FADE_ALPHA / 255.0f;
	int span = fh > 1 ? fh - 1 : 1;
	for (int row = 0; row < fh; row++) {
		int dist = dark_at_top ? row : fh - 1 - row;
		float a = UI_easedFadeAlpha(edge, (float)dist / span, UI_SCROLL_FADE_POWER);
		SDL_FillRect(s, &(SDL_Rect){0, row, w, 1}, SDL_MapRGBA(s->format, bg.r, bg.g, bg.b, (Uint8)(a * 255 + 0.5f)));
	}
	SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){x, y});
	SDL_FreeSurface(s);
}

void UI_renderScrollFadesOver(SDL_Surface* screen, int x, int y, int w, int h, bool top, bool bottom, SDL_Color bg) {
	if (!screen || w <= 0 || h <= 0 || (!top && !bottom))
		return;
	int fh = NX_DP(UI_SCROLL_FADE_DP);
	if (fh > h / 2)
		fh = h / 2;
	if (fh <= 0)
		return;
	if (top)
		scroll_fade_over(screen, x, y, w, fh, true, bg);
	if (bottom)
		scroll_fade_over(screen, x, y + h - fh, w, fh, false, bg);
}

void UI_renderScrollIndicatorsAt(SDL_Surface* screen, const ListLayout* layout, int scroll, int items_per_page,
								 int total_count) {
	if (!screen || !layout || total_count <= items_per_page)
		return;
	UI_renderScrollFades(screen, 0, layout->list_y, screen->w, items_per_page * layout->item_h, scroll > 0,
						 scroll + items_per_page < total_count);
}

// ============================================
// Rounded Rectangle Background
// ============================================

void UI_renderRoundedRectBg(SDL_Surface* screen, int x, int y, int w, int h, uint32_t color) {
	UI_fillRoundedRect(screen, x, y, w, h, SCALE1(7), color);
}
