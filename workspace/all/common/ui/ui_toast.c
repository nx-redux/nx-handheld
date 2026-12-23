#include "ui_toast.h"
#include "api.h"
#include "defines.h"
#include "toast_tick.h"
#include <stdio.h>
#include <string.h>

// The last toast's box, kept with its GPU texture while that toast shows, so a page that redraws under it does not
// build and upload it again each frame. Dropped when the toast is over or cleared.
static struct {
	char message[256];
	SDL_Surface* surface;
	unsigned video_gen; // the texture's PLAT_videoGeneration
} toast_cache = {0};

static void toastCacheDrop(void) {
	if (!toast_cache.surface)
		return;
	if (toast_cache.video_gen != PLAT_videoGeneration())
		toast_cache.surface->userdata = NULL; // its texture went with the old renderer
	GFX_freeSurfaceAndTexture(toast_cache.surface);
	toast_cache.surface = NULL;
	toast_cache.message[0] = '\0';
}

// The box (border, ground and text) for message, or NULL.
static SDL_Surface* buildToast(const char* message) {
	SDL_Surface* toast_text = GFX_renderText(font.medium, message, COLOR_WHITE);
	if (!toast_text)
		return NULL;
	int border = SCALE1(2);
	int toast_w = toast_text->w + SCALE1(PADDING * 3);
	int toast_h = toast_text->h + SCALE1(12);
	SDL_Surface* toast_surface = SDL_CreateRGBSurfaceWithFormat(0, toast_w + border * 2, toast_h + border * 2, 32,
																SDL_PIXELFORMAT_ARGB8888);
	if (toast_surface) {
		SDL_SetSurfaceBlendMode(toast_surface, SDL_BLENDMODE_NONE);

		// the border
		SDL_FillRect(toast_surface, NULL, SDL_MapRGBA(toast_surface->format, 200, 200, 200, 255));

		SDL_Rect bg_rect = {border, border, toast_w, toast_h};
		SDL_FillRect(toast_surface, &bg_rect, SDL_MapRGBA(toast_surface->format, 40, 40, 40, 255));

		SDL_SetSurfaceBlendMode(toast_surface, SDL_BLENDMODE_BLEND);
		int text_x = border + (toast_w - toast_text->w) / 2;
		int text_y = border + (toast_h - toast_text->h) / 2;
		SDL_BlitSurface(toast_text, NULL, toast_surface, &(SDL_Rect){text_x, text_y});
	}
	SDL_FreeSurface(toast_text);
	return toast_surface;
}

// The toast box for `message` on LAYER_OVERLAY (the topmost, above all content), the layer cleared first or drawn over
// as it is.
static void drawToast(SDL_Surface* screen, const char* message, bool clear_first) {
	if (!toast_cache.surface || strcmp(toast_cache.message, message) != 0) {
		toastCacheDrop();
		toast_cache.surface = buildToast(message);
		if (!toast_cache.surface)
			return;
		snprintf(toast_cache.message, sizeof(toast_cache.message), "%s", message);
	}
	SDL_Surface* box = toast_cache.surface;
	if (box->userdata && toast_cache.video_gen != PLAT_videoGeneration())
		box->userdata = NULL;

	// the box sits its 2 dp border outside the toast's own rect, as before
	int x = (screen->w - box->w) / 2;
	int y = screen->h - SCALE1(BUTTON_SIZE + BUTTON_MARGIN + PADDING * 3) - box->h + SCALE1(2);

	if (clear_first)
		PLAT_clearLayers(LAYER_OVERLAY);
	SDL_Texture* tex = PLAT_textureForSurface(box);
	if (tex) {
		toast_cache.video_gen = PLAT_videoGeneration();
		PLAT_drawTextureOnLayer(tex, &(SDL_Rect){x, y, box->w, box->h}, LAYER_OVERLAY);
	} else {
		PLAT_drawOnLayer(box, x, y, box->w, box->h, 1.0f, false, LAYER_OVERLAY);
	}
}

void UI_renderToast(SDL_Surface* screen, const char* message, uint32_t toast_time) {
	if (!message || message[0] == '\0') {
		toastCacheDrop();
		PLAT_clearLayers(LAYER_OVERLAY);
		return;
	}

	uint32_t now = SDL_GetTicks();
	if (now - toast_time >= TOAST_DURATION) {
		toastCacheDrop();
		PLAT_clearLayers(LAYER_OVERLAY);
		return;
	}

	drawToast(screen, message, true);
}

void UI_drawToastOver(SDL_Surface* screen, const char* message) {
	if (message && message[0] != '\0')
		drawToast(screen, message, false);
}

void UI_tickToast(char* message, uint32_t toast_time, bool* dirty) {
	if (UI_toastTickAt(message, toast_time, SDL_GetTicks(), TOAST_DURATION, dirty)) {
		toastCacheDrop();
		PLAT_clearLayers(LAYER_OVERLAY); // the page on screen now may be one that draws no toast
	}
}

void UI_clearToast(void) {
	toastCacheDrop();
	PLAT_clearLayers(LAYER_OVERLAY);
}
