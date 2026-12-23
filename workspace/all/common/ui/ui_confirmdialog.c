#include "ui_confirmdialog.h"
#include "ui_draw.h"
#include "confirm_wrap.h"
#include "api.h"
#include "defines.h"

#include <string.h>
#include <stdio.h>

static int confirm_measure(void* font, const char* utf8) {
	int w = 0;
	GFX_measureText(font, utf8, &w, NULL);
	return w;
}

// Greedy word-wrap `text` to `max_w` using `font`, into up to
// CONFIRM_MAX_SUB_LINES lines (ConfirmWrap_lines). Returns the line count.
// (SDL_ttf 2.0.13's wrapped rendering left-aligns lines, so callers render
// each line centered.)
static int confirm_wrap_lines(TTF_Font* font, const char* text, int max_w,
							  char lines[CONFIRM_MAX_SUB_LINES][256]) {
	return ConfirmWrap_lines(text, max_w, confirm_measure, font, lines, CONFIRM_MAX_SUB_LINES);
}

void UI_renderConfirmDialog(SDL_Surface* dst, const char* title,
							const char* subtitle) {
	UI_renderConfirmDialogHints(dst, title, subtitle, NULL);
}

// Default button hints (file scope: a compound literal inside the function
// would not outlive the block it is declared in).
static char* confirm_default_hints[] = {"B", "CANCEL", "A", "CONFIRM", NULL};

void UI_renderConfirmDialogHints(SDL_Surface* dst, const char* title,
								 const char* subtitle, char** hints) {
	UI_renderConfirmDialogDetail(dst, title, subtitle, NULL, hints);
}

void UI_renderConfirmDialogDetail(SDL_Surface* dst, const char* title, const char* subtitle,
								  const char* detail, char** hints) {
	if (!hints)
		hints = confirm_default_hints;
	bool has_buttons = hints[0] != NULL; // {NULL}: a notice with no buttons
	int padding_x = SCALE1(PADDING * 4);
	int content_w = dst->w - padding_x * 2;

	GFX_clearLayers(LAYER_SCROLLTEXT);
	SDL_FillRect(dst, NULL, SDL_MapRGB(dst->format, 0, 0, 0));

	int btn_sz = SCALE1(BUTTON_SIZE); // the centred button row (UI_renderCenteredButtons)

	// Wrap the subtitle ourselves into centered lines so a long subtitle
	// (a) leaves room for the buttons below it and (b) stays horizontally
	// centered - SDL_ttf's own wrapped rendering left-aligns.
	char sub_lines[CONFIRM_MAX_SUB_LINES][256];
	int sub_line_count = 0;
	int sub_line_h = TTF_FontHeight(font.small);
	if (subtitle && subtitle[0])
		sub_line_count = confirm_wrap_lines(font.small, subtitle, content_w, sub_lines);

	// the optional detail block: smaller and gray, wrapped the same way
	char det_lines[CONFIRM_MAX_SUB_LINES][256];
	int det_line_count = 0;
	int det_line_h = TTF_FontHeight(font.tiny);
	if (detail && detail[0])
		det_line_count = confirm_wrap_lines(font.tiny, detail, content_w, det_lines);

	int title_h = TTF_FontHeight(font.large);
	int total_h = title_h;
	if (sub_line_count)
		total_h += SCALE1(BUTTON_MARGIN) + sub_line_count * sub_line_h;
	if (det_line_count)
		total_h += SCALE1(BUTTON_MARGIN) + det_line_count * det_line_h;
	if (has_buttons)
		total_h += SCALE1(BUTTON_MARGIN) + btn_sz;

	int y = (dst->h - total_h) / 2;

	// Title - single-line row (unlike the subtitle, which wraps): truncate
	// with an ellipsis so a long title can't overflow into the subtitle/hint
	// row below.
	char title_buf[256];
	GFX_truncateText(font.large, title, title_buf, sizeof(title_buf), content_w, 0);
	SDL_Rect title_rect = {padding_x, y, content_w, title_h};
	GFX_blitMessage(font.large, title_buf, dst, &title_rect);
	y += title_h;

	// Subtitle (optional) - each line rendered horizontally centered
	if (sub_line_count) {
		y += SCALE1(BUTTON_MARGIN);
		for (int i = 0; i < sub_line_count; i++) {
			SDL_Surface* s = GFX_renderText(font.small, sub_lines[i], COLOR_WHITE);
			if (s) {
				SDL_BlitSurface(s, NULL, dst, &(SDL_Rect){(dst->w - s->w) / 2, y});
				SDL_FreeSurface(s);
			}
			y += sub_line_h;
		}
	}

	// Detail (optional) - gray, each line centered
	if (det_line_count) {
		y += SCALE1(BUTTON_MARGIN);
		for (int i = 0; i < det_line_count; i++) {
			SDL_Surface* s = GFX_renderText(font.tiny, det_lines[i], COLOR_GRAY);
			if (s) {
				SDL_BlitSurface(s, NULL, dst, &(SDL_Rect){(dst->w - s->w) / 2, y});
				SDL_FreeSurface(s);
			}
			y += det_line_h;
		}
	}

	// Buttons
	if (has_buttons) {
		y += SCALE1(BUTTON_MARGIN);
		UI_renderCenteredButtons(dst, y, hints);
	}
}

typedef struct {
	const char* title;
	const char* subtitle;
	const char* detail;
	char** hints;
} UI_ConfirmModalCtx;

static void confirmModal_render(SDL_Surface* screen, void* vctx) {
	UI_ConfirmModalCtx* ctx = vctx;
	UI_renderConfirmDialogDetail(screen, ctx->title, ctx->subtitle, ctx->detail, ctx->hints);
}

static int confirmModal_handle(void* vctx) {
	(void)vctx;
	if (PAD_justPressed(BTN_A))
		return 1;
	if (PAD_justPressed(BTN_B))
		return 0;
	return UI_MODAL_CONTINUE;
}

bool UI_confirmModal(SDL_Surface* screen, const char* title, const char* subtitle,
					 const volatile bool* quit_flag, bool clear_layers, bool reset_pad) {
	return UI_confirmModalHints(screen, title, subtitle, NULL, quit_flag, clear_layers, reset_pad);
}

bool UI_confirmModalHints(SDL_Surface* screen, const char* title, const char* subtitle,
						  char** hints, const volatile bool* quit_flag, bool clear_layers,
						  bool reset_pad) {
	return UI_confirmModalDetail(screen, title, subtitle, NULL, hints, quit_flag, clear_layers, reset_pad);
}

bool UI_confirmModalDetail(SDL_Surface* screen, const char* title, const char* subtitle,
						   const char* detail, char** hints, const volatile bool* quit_flag,
						   bool clear_layers, bool reset_pad) {
	UI_ConfirmModalCtx ctx = {title, subtitle, detail, hints};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = confirmModal_render,
		.handle = confirmModal_handle,
		.ctx = &ctx,
		.quit_flag = quit_flag,
		.timeout_ms = 0,
		.clear_layers = clear_layers,
		.reset_pad = reset_pad,
	};
	return UI_modalLoop(&opts) == 1;
}

typedef struct {
	const char* title;
	const char* subtitle;
	char* buttons[7];
} UI_ChoiceModalCtx;

static void choiceModal_render(SDL_Surface* screen, void* vctx) {
	UI_ChoiceModalCtx* ctx = vctx;
	UI_renderConfirmDialogHints(screen, ctx->title, ctx->subtitle, ctx->buttons);
}

static int choiceModal_handle(void* vctx) {
	(void)vctx;
	if (PAD_justPressed(BTN_A))
		return UI_CHOICE_YES;
	if (PAD_justPressed(BTN_X))
		return UI_CHOICE_NO;
	if (PAD_justPressed(BTN_B))
		return UI_CHOICE_CANCEL;
	return UI_MODAL_CONTINUE;
}

int UI_choiceModal(SDL_Surface* screen, const char* title, const char* subtitle,
				   const volatile bool* quit_flag, bool clear_layers, bool reset_pad) {
	UI_ChoiceModalCtx ctx = {
		.title = title,
		.subtitle = subtitle,
		.buttons = {"B", "CANCEL", "X", "NO", "A", "YES", NULL},
	};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = choiceModal_render,
		.handle = choiceModal_handle,
		.ctx = &ctx,
		.quit_flag = quit_flag,
		.timeout_ms = 0,
		.clear_layers = clear_layers,
		.reset_pad = reset_pad,
	};
	int result = UI_modalLoop(&opts);
	return result >= 0 ? result : UI_CHOICE_CANCEL;
}
