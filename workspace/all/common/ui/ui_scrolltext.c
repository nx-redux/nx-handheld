#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_scrolltext.h"
#include "api.h"
#include "defines.h"
#include "text_shape.h"

// Scroll gap for software scrolling
#define SCROLL_GAP 30

// Delay before scrolling starts (ms) - show static text first
#define SCROLL_START_DELAY 1000


// The no-background scroll's strip out, with its GPU texture (a texture of an earlier video init is already gone).
static void free_scroll_strip(ScrollTextState* state) {
	SDL_Surface* strip = state->cached_scroll_surface;
	if (!strip)
		return;
	if (state->strip_video_gen != PLAT_videoGeneration())
		strip->userdata = NULL;
	GFX_freeSurfaceAndTexture(strip);
	state->cached_scroll_surface = NULL;
}

void ScrollText_reset(ScrollTextState* state, const char* text, TTF_Font* font, int max_width, bool use_gpu) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	// The GPU marquee keeps its offset in platform statics that outlive this
	// state struct. Reset them here, not just in ScrollText_render's
	// activation branch: idle-driven hosts activate via
	// ScrollText_activateAfterDelay and never take that branch, so a stale
	// offset from the previous item would make the new marquee start mid-text.
	GFX_resetScrollText();

	free_scroll_strip(state);

	strncpy(state->text, text, sizeof(state->text) - 1);
	state->text[sizeof(state->text) - 1] = '\0';
	state->rtl = TextShape_baseIsRTL(state->text);
	int text_h = 0;
	GFX_measureText(font, state->text, &state->text_width, &text_h);
	state->max_width = max_width;
	state->start_time = SDL_GetTicks();
	// RTL starts right-aligned (window at the text's right edge); LTR at 0.
	state->scroll_offset = (state->rtl && state->text_width > max_width)
							   ? state->text_width - max_width
							   : 0;
	state->use_gpu_scroll = use_gpu;
	state->scroll_active = false;
	state->needs_scroll = false;
	state->clear_ground = false;
}

void ScrollText_clear(ScrollTextState* state) {
	free_scroll_strip(state);
	state->text[0] = '\0';
	state->needs_scroll = false;
	state->scroll_active = false;
	state->clear_ground = false;
}

bool ScrollText_isScrolling(ScrollTextState* state) {
	return state->needs_scroll;
}

bool ScrollText_needsRender(ScrollTextState* state) {
	return state->text[0] && state->text_width > state->max_width && !state->needs_scroll;
}

void ScrollText_activateAfterDelay(ScrollTextState* state) {
	if (!state->needs_scroll && state->text_width > state->max_width &&
		SDL_GetTicks() - state->start_time >= SCROLL_START_DELAY) {
		state->needs_scroll = true;
	}
}

void ScrollText_animateOnly(ScrollTextState* state) {
	if (!state->text[0] || !state->needs_scroll || !state->use_gpu_scroll)
		return;
	if (!state->last_font)
		return;

	GFX_clearLayers(LAYER_SCROLLTEXT);
	GFX_scrollTextTexture(
		state->last_font,
		state->text,
		state->last_x, state->last_y,
		state->max_width,
		TTF_FontHeight(state->last_font),
		state->last_color,
		1.0f,
		state->rtl,
		NULL,
		state->clip.w > 0 ? &state->clip : NULL,
		state->clear_ground);
}

void ScrollText_render(ScrollTextState* state, TTF_Font* font, SDL_Color color,
					   SDL_Surface* screen, int x, int y) {
	if (!state->text[0])
		return;

	state->last_x = x;
	state->last_y = y;
	state->last_font = font;
	state->last_color = color;

	if (!state->needs_scroll && state->text_width > state->max_width &&
		SDL_GetTicks() - state->start_time >= SCROLL_START_DELAY) {
		if (state->use_gpu_scroll && !state->scroll_active) {
			GFX_resetScrollText();
			state->scroll_active = true;
		} else {
			state->needs_scroll = true;
		}
	}

	if (!state->needs_scroll) {
		GFX_clearLayers(LAYER_SCROLLTEXT);
		SDL_Surface* surf = GFX_renderText(font, state->text, color);
		if (surf) {
			// RTL overflow (pre-scroll hold): show the right edge (the start of
			// the Arabic) rather than the left edge.
			int src_x = (state->rtl && surf->w > state->max_width) ? surf->w - state->max_width : 0;
			SDL_Rect src = {src_x, 0, surf->w > state->max_width ? state->max_width : surf->w, surf->h};
			SDL_BlitSurface(surf, &src, screen, &(SDL_Rect){x, y, 0, 0});
			SDL_FreeSurface(surf);
		}
		return;
	}

	if (state->use_gpu_scroll) {
		GFX_clearLayers(LAYER_SCROLLTEXT);
		GFX_scrollTextTexture(
			font,
			state->text,
			x, y,
			state->max_width,
			TTF_FontHeight(font),
			color,
			1.0f,
			state->rtl,
			NULL,
			state->clip.w > 0 ? &state->clip : NULL,
			state->clear_ground);
	} else {
		GFX_clearLayers(LAYER_SCROLLTEXT);

		SDL_Surface* single_surf = GFX_renderText(font, state->text, color);
		if (!single_surf)
			return;

		SDL_Surface* full_surf = SDL_CreateRGBSurfaceWithFormat(0,
																state->text_width * 2 + SCROLL_GAP, single_surf->h, 32, SDL_PIXELFORMAT_ARGB8888);
		if (!full_surf) {
			SDL_FreeSurface(single_surf);
			return;
		}

		SDL_FillRect(full_surf, NULL, 0);
		SDL_SetSurfaceBlendMode(single_surf, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(single_surf, NULL, full_surf, &(SDL_Rect){0, 0, 0, 0});
		SDL_BlitSurface(single_surf, NULL, full_surf, &(SDL_Rect){state->text_width + SCROLL_GAP, 0, 0, 0});
		SDL_FreeSurface(single_surf);

		if (state->rtl) {
			state->scroll_offset -= 2; // window moves left -> text scrolls right
			if (state->scroll_offset < 0)
				state->scroll_offset += state->text_width + SCROLL_GAP;
		} else {
			state->scroll_offset += 2;
			if (state->scroll_offset >= state->text_width + SCROLL_GAP)
				state->scroll_offset = 0;
		}

		SDL_SetSurfaceBlendMode(full_surf, SDL_BLENDMODE_BLEND);
		SDL_Rect src = {state->scroll_offset, 0, state->max_width, full_surf->h};
		SDL_Rect dst = {x, y, 0, 0};
		SDL_BlitSurface(full_surf, &src, screen, &dst);
		SDL_FreeSurface(full_surf);
	}
}

void ScrollText_update(ScrollTextState* state, const char* text, TTF_Font* font,
					   int max_width, SDL_Color color, SDL_Surface* screen, int x, int y, bool use_gpu) {
	// Reset on width change too, not just text change: the async thumbnail
	// arriving narrows the row mid-selection, and a stale max_width leaves
	// the scroll band wider than the pill it sits on (and the needs-scroll
	// decision measured against the wrong width).
	if (strcmp(state->text, text) != 0 || state->max_width != max_width) {
		ScrollText_reset(state, text, font, max_width, use_gpu);
	}
	ScrollText_render(state, font, color, screen, x, y);
}

// The title drawn twice with the scroll gap between, so a window sliding over it wraps seamlessly.
static SDL_Surface* build_scroll_strip(const ScrollTextState* state, TTF_Font* font, SDL_Color color) {
	int padding = SCALE1(SCROLL_GAP);
	SDL_Surface* strip = SDL_CreateRGBSurfaceWithFormat(0, state->text_width * 2 + padding, TTF_FontHeight(font), 32,
														SDL_PIXELFORMAT_ARGB8888);
	if (!strip)
		return NULL;
	SDL_FillRect(strip, NULL, 0);

	SDL_Surface* text_surf = GFX_renderText(font, state->text, color);
	if (text_surf) {
		SDL_SetSurfaceBlendMode(text_surf, SDL_BLENDMODE_NONE);
		SDL_BlitSurface(text_surf, NULL, strip, &(SDL_Rect){0, 0, 0, 0});
		SDL_BlitSurface(text_surf, NULL, strip, &(SDL_Rect){state->text_width + padding, 0, 0, 0});
		SDL_FreeSurface(text_surf);
	}
	return strip;
}

void ScrollText_renderGPU_NoBg(ScrollTextState* state, TTF_Font* font,
							   SDL_Color color, int x, int y) {
	// Built here, not in ScrollText_reset: list marquees scroll through GFX_scrollTextTexture and never read it
	if (state->cached_scroll_surface &&
		(state->last_font != font ||
		 state->last_color.r != color.r || state->last_color.g != color.g ||
		 state->last_color.b != color.b || state->last_color.a != color.a)) {
		free_scroll_strip(state);
	}
	if (font && state->text[0] && state->needs_scroll && state->use_gpu_scroll && !state->cached_scroll_surface)
		state->cached_scroll_surface = build_scroll_strip(state, font, color);

	if (!state->text[0] || !state->needs_scroll || !state->cached_scroll_surface) {
		PLAT_clearLayers(LAYER_SCROLLTEXT);
		return;
	}

	state->last_x = x;
	state->last_y = y;
	state->last_font = font;
	state->last_color = color;

	int padding = SCALE1(SCROLL_GAP);
	SDL_Surface* strip = state->cached_scroll_surface;
	int height = strip->h;

	// The strip's texture is uploaded once and kept with it; each frame copies a window of it onto the layer. Blend
	// mode NONE: the window replaces the (cleared) layer's pixels, alpha included.
	if (strip->userdata && state->strip_video_gen != PLAT_videoGeneration())
		strip->userdata = NULL;
	SDL_Texture* tex = PLAT_textureForSurface(strip);
	PLAT_clearLayers(LAYER_SCROLLTEXT);
	if (tex) {
		state->strip_video_gen = PLAT_videoGeneration();
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_NONE);
		SDL_Rect src = {state->scroll_offset, 0, state->max_width, height};
		SDL_Rect dst = {x, y, state->max_width, height};
		PLAT_drawTextureRegionOnLayer(tex, &src, &dst, LAYER_SCROLLTEXT);
	} else {
		// no texture: a strip wider than the GPU's largest texture (a very long title). Upload the window alone.
		SDL_Surface* window = SDL_CreateRGBSurfaceWithFormat(0, state->max_width, height, 32, SDL_PIXELFORMAT_ARGB8888);
		if (window) {
			SDL_FillRect(window, NULL, 0);
			SDL_SetSurfaceBlendMode(strip, SDL_BLENDMODE_NONE);
			SDL_BlitSurface(strip, &(SDL_Rect){state->scroll_offset, 0, state->max_width, height}, window, NULL);
			PLAT_drawOnLayer(window, x, y, state->max_width, height, 1.0f, false, LAYER_SCROLLTEXT);
			SDL_FreeSurface(window);
		}
	}

	if (state->rtl) {
		state->scroll_offset -= 1; // window moves left -> text scrolls right
		if (state->scroll_offset < 0)
			state->scroll_offset = state->text_width + padding - 1;
	} else {
		state->scroll_offset += 1;
		if (state->scroll_offset >= state->text_width + padding)
			state->scroll_offset = 0;
	}

	PLAT_GPU_Flip();
}
