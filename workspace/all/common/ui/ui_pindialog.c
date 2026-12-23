#include "ui_pindialog.h"
#include "ui_modal.h"
#include "ui_accent.h"
#include "ui_draw.h"
#include "ui_menubar.h"
#include "ui_list.h"
#include "ui_buttonhintbar.h"
#include "api.h"
#include "defines.h"
#include <stdio.h>
#include <string.h>

void UI_pinDialogInit(PinDialog* d, const char* title) {
	memset(d, 0, sizeof(*d));
	snprintf(d->title, sizeof(d->title), "%s", title ? title : "");
}

void UI_pinDialogSetError(PinDialog* d, const char* msg) {
	snprintf(d->error, sizeof(d->error), "%s", msg ? msg : "");
}

PinDialogResult UI_pinDialogHandleInput(PinDialog* d) {
	PinDialogResult result = {PINDIALOG_NONE, ""};

	if (PAD_justPressed(BTN_B)) {
		result.action = PINDIALOG_CANCEL;
		return result;
	}
	if (PAD_justPressed(BTN_A)) {
		result.action = PINDIALOG_CONFIRMED;
		for (int i = 0; i < PINDIALOG_PIN_LEN; i++)
			result.pin[i] = (char)('0' + d->digits[i]);
		result.pin[PINDIALOG_PIN_LEN] = '\0';
		return result;
	}

	if (PAD_justRepeated(BTN_UP))
		d->digits[d->focus] = (d->digits[d->focus] + 1) % 10;
	else if (PAD_justRepeated(BTN_DOWN))
		d->digits[d->focus] = (d->digits[d->focus] + 9) % 10;
	else if (PAD_justRepeated(BTN_LEFT))
		d->focus = (d->focus + PINDIALOG_PIN_LEN - 1) % PINDIALOG_PIN_LEN;
	else if (PAD_justRepeated(BTN_RIGHT))
		d->focus = (d->focus + 1) % PINDIALOG_PIN_LEN;

	return result;
}

void UI_pinDialogRender(const PinDialog* d, SDL_Surface* screen) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	SDL_FillRect(screen, NULL, SDL_MapRGB(screen->format, 0, 0, 0));

	UI_renderMenuBar(screen, d->title);

	int slot_w = SCALE1(BUTTON_SIZE * 2);
	int slot_h = SCALE1(BUTTON_SIZE * 2);
	int gap = SCALE1(BUTTON_MARGIN * 2);
	int total_w = PINDIALOG_PIN_LEN * slot_w + (PINDIALOG_PIN_LEN - 1) * gap;
	int x = (screen->w - total_w) / 2;
	// the slots (their spinner arrows sit symmetrically above and below) centred between the title's letters
	// and the hint icons, not the screen
	int band_top = UI_pageTitleBandTop();
	int band_bottom = UI_buttonHintIconTop(screen->h);
	int y = band_top + (band_bottom - band_top - slot_h) / 2;

	for (int i = 0; i < PINDIALOG_PIN_LEN; i++) {
		int focused = (i == d->focus);
		UI_fillRoundedRect(screen, x, y, slot_w, slot_h, slot_h / 4,
						   focused ? UI_accentMapped(screen->format) : THEME_COLOR2);

		if (focused) {
			char glyph[2] = {(char)('0' + d->digits[i]), '\0'};
			SDL_Surface* text = GFX_renderText(font.large, glyph, UI_onAccent());
			if (text) {
				SDL_BlitSurface(text, NULL, screen,
								&(SDL_Rect){x + (slot_w - text->w) / 2,
											y + (slot_h - text->h) / 2, 0, 0});
				SDL_FreeSurface(text);
			}

			SDL_Rect arrow;
			GFX_assetRect(ASSET_SCROLL_UP, &arrow);
			int ax = x + (slot_w - arrow.w) / 2;
			SDL_Surface* up = UI_scrollArrow(true);
			SDL_Surface* down = UI_scrollArrow(false);
			if (up)
				SDL_BlitSurface(up, NULL, screen, &(SDL_Rect){ax, y - SCALE1(BUTTON_MARGIN) - arrow.h, 0, 0});
			if (down)
				SDL_BlitSurface(down, NULL, screen, &(SDL_Rect){ax, y + slot_h + SCALE1(BUTTON_MARGIN), 0, 0});
		} else {
			// dot instead of the digit so an onlooker can't read the code
			int dot = SCALE1(8);
			UI_fillRoundedRect(screen, x + (slot_w - dot) / 2,
							   y + (slot_h - dot) / 2, dot, dot, dot / 2,
							   THEME_COLOR4);
		}
		x += slot_w + gap;
	}

	if (d->error[0]) {
		SDL_Surface* err = GFX_renderText(font.small, d->error, COLOR_GRAY);
		if (err) {
			SDL_BlitSurface(err, NULL, screen,
							&(SDL_Rect){(screen->w - err->w) / 2,
										y + slot_h + SCALE1(BUTTON_MARGIN * 2 + 24), 0, 0});
			SDL_FreeSurface(err);
		}
	}

	UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", "A", "CONFIRM", NULL});
}

typedef struct {
	PinDialog dialog;
	char* pin_out;
} UI_PinModalCtx;

static void pinModal_render(SDL_Surface* screen, void* vctx) {
	UI_PinModalCtx* ctx = vctx;
	UI_pinDialogRender(&ctx->dialog, screen);
}

static int pinModal_handle(void* vctx) {
	UI_PinModalCtx* ctx = vctx;
	PinDialogResult r = UI_pinDialogHandleInput(&ctx->dialog);
	if (r.action == PINDIALOG_CONFIRMED) {
		snprintf(ctx->pin_out, PINDIALOG_PIN_LEN + 1, "%s", r.pin);
		return 1;
	}
	if (r.action == PINDIALOG_CANCEL)
		return 0;
	// any held/pressed button may have changed a digit
	return PAD_anyPressed() ? UI_MODAL_DIRTY : UI_MODAL_CONTINUE;
}

bool UI_pinModal(SDL_Surface* screen, const char* title, const char* error, char* pin_out,
				 const volatile bool* quit_flag, bool clear_layers, bool reset_pad) {
	UI_PinModalCtx ctx = {.pin_out = pin_out};
	UI_pinDialogInit(&ctx.dialog, title);
	UI_pinDialogSetError(&ctx.dialog, error);
	UI_ModalOpts opts = {
		.screen = screen,
		.render = pinModal_render,
		.handle = pinModal_handle,
		.ctx = &ctx,
		.quit_flag = quit_flag,
		.timeout_ms = 0,
		.clear_layers = clear_layers,
		.reset_pad = reset_pad,
	};
	return UI_modalLoop(&opts) == 1;
}
