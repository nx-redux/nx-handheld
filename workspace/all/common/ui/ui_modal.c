#include "ui_modal.h"
#include "api.h"

int UI_modalLoop(const UI_ModalOpts* o) {
	int result = -1;
	bool dirty = true;
	bool drawn = false;
	// kept across frames: a page whose menu bar shows the volume / brightness indicator keeps it up for its full time
	IndicatorType show_setting = INDICATOR_NONE;
	uint32_t start = SDL_GetTicks();
	if (o->clear_layers) {
		GFX_clearLayers(LAYER_ALL);
	} else {
		// a modal that keeps the layers under it still drops the GPU sprites, which composite above the screen and so
		// over the modal (GFX_clearLayers(LAYER_ALL) drops them too)
		PLAT_spritesClear();
	}
	while (1) {
		if (o->quit_flag && *o->quit_flag)
			break;
		// never before the first frame: a 1 ms message still shows
		if (o->timeout_ms && drawn && SDL_GetTicks() - start >= o->timeout_ms)
			break;
		GFX_startFrame();
		PAD_poll();
		int r = o->handle(o->ctx);
		if (r >= 0) {
			result = r;
			break;
		}
		if (r == UI_MODAL_DIRTY)
			dirty = true;
		// keep auto-sleep and the power button alive while the modal blocks
		PWR_update(&dirty, &show_setting, o->before_sleep, o->after_sleep);
		if (dirty) {
			o->render(o->screen, o->ctx);
			GFX_flip(o->screen);
			dirty = false;
			drawn = true;
		} else {
			GFX_delay();
		}
	}
	if (o->clear_layers)
		GFX_clearLayers(LAYER_ALL);
	if (o->reset_pad) {
		PAD_poll();
		PAD_reset();
	}
	return result;
}
