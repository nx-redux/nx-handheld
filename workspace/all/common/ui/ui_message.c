#include "ui_message.h"
#include "ui_modal.h"
#include "api.h"

static void showMessage_render(SDL_Surface* screen, void* ctx) {
	GFX_clear(screen);
	UI_renderCenteredMessage(screen, (const char*)ctx);
}

static int showMessage_handle(void* ctx) {
	(void)ctx;
	return UI_MODAL_CONTINUE; // held for its time: no button closes it
}

// On the modal loop rather than an SDL_Delay: sleep and the power button stay alive for the hold, and a press made
// during it is dropped, not left for the page behind.
void UI_showMessage(SDL_Surface* screen, const char* message, int hold_ms) {
	UI_ModalOpts opts = {
		.screen = screen,
		.render = showMessage_render,
		.handle = showMessage_handle,
		.ctx = (void*)message,
		.timeout_ms = hold_ms > 0 ? (uint32_t)hold_ms : 1,
		.clear_layers = false,
		.reset_pad = true,
	};
	UI_modalLoop(&opts);
}

void UI_renderCenteredMessage(SDL_Surface* dst, const char* message) {
	SDL_Rect fullscreen_rect = {0, 0, dst->w, dst->h};
	GFX_blitMessage(font.large, (char*)message, dst, &fullscreen_rect);
}
