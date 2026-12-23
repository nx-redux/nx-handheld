#include "ui_toast.h"
#include "api.h"
#include "defines.h"
#include "toast_tick.h"

// The toast box for `message` on LAYER_OVERLAY (the topmost, above all content), the layer cleared first or drawn over
// as it is.
static void drawToast(SDL_Surface* screen, const char* message, bool clear_first) {
	int hw = screen->w;
	int hh = screen->h;

	SDL_Surface* toast_text = GFX_renderText(font.medium, message, COLOR_WHITE);
	if (toast_text) {
		int border = SCALE1(2);
		int toast_w = toast_text->w + SCALE1(PADDING * 3);
		int toast_h = toast_text->h + SCALE1(12);
		int toast_x = (hw - toast_w) / 2;
		int toast_y = hh - SCALE1(BUTTON_SIZE + BUTTON_MARGIN + PADDING * 3) - toast_h;

		int surface_w = toast_w + border * 2;
		int surface_h = toast_h + border * 2;

		SDL_Surface* toast_surface = SDL_CreateRGBSurfaceWithFormat(0,
																	surface_w, surface_h, 32, SDL_PIXELFORMAT_ARGB8888);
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

			if (clear_first)
				PLAT_clearLayers(LAYER_OVERLAY);
			PLAT_drawOnLayer(toast_surface, toast_x - border, toast_y - border,
							 surface_w, surface_h, 1.0f, false, LAYER_OVERLAY);

			SDL_FreeSurface(toast_surface);
		}
		SDL_FreeSurface(toast_text);
	}
}

void UI_renderToast(SDL_Surface* screen, const char* message, uint32_t toast_time) {
	if (!message || message[0] == '\0') {
		PLAT_clearLayers(LAYER_OVERLAY);
		return;
	}

	uint32_t now = SDL_GetTicks();
	if (now - toast_time >= TOAST_DURATION) {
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
	if (UI_toastTickAt(message, toast_time, SDL_GetTicks(), TOAST_DURATION, dirty))
		PLAT_clearLayers(LAYER_OVERLAY); // the page on screen now may be one that draws no toast
}

void UI_clearToast(void) {
	PLAT_clearLayers(LAYER_OVERLAY);
}
