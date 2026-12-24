#include "ui_notice.h"
#include "ui_confirmdialog.h"
#include "ui_modal.h"
#include "api.h"

typedef struct {
	const char* title;
	const char* subtitle;
	char** hints;
} NoticeCtx;

// no button row
static char* notice_no_hints[] = {NULL};

static void notice_render(SDL_Surface* screen, void* vctx) {
	NoticeCtx* ctx = vctx;
	UI_renderConfirmDialogHints(screen, ctx->title, ctx->subtitle, ctx->hints ? ctx->hints : notice_no_hints);
}

static int notice_handle(void* vctx) {
	(void)vctx;
	if (PAD_justPressed(BTN_A))
		return 1;
	if (PAD_justPressed(BTN_B))
		return 0;
	return UI_MODAL_CONTINUE;
}

int UI_noticeModal(SDL_Surface* screen, const char* title, const char* subtitle, char** hints, uint32_t timeout_ms,
				   const volatile bool* quit_flag) {
	NoticeCtx ctx = {title, subtitle, hints};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = notice_render,
		.handle = notice_handle,
		.ctx = &ctx,
		.quit_flag = quit_flag,
		.timeout_ms = timeout_ms,
		.clear_layers = true,
		.reset_pad = true,
	};
	return UI_modalLoop(&opts);
}
