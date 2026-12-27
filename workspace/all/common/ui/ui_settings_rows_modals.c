// The Settings rows' two modals: the value picker (SettingsRows_pick) and the help card (SettingsRows_help).

#include <math.h>

#include "ui_settings_rows.h"
#include "ui_settings_rows_internal.h"
#include "defines.h"
#include "api.h"
#include "utils.h"
#include "ui_accent.h"
#include "ui_buttonhintbar.h"
#include "ui_draw.h"
#include "ui_list.h"
#include "ui_list_layout.h"
#include "ui_menubar.h"

// ============================================
// Sizes (dp, through NX_DP)
// ============================================

// The picker
#define SR_PICK_MAX_W_DP 420
#define SR_PICK_MARGIN_DP 24
#define SR_PICK_PANEL_RADIUS_DP 24
#define SR_PICK_PANEL_PAD_DP 8
#define SR_PICK_CARD_RADIUS_DP 16
#define SR_PICK_CARD_PAD_Y_DP 12
#define SR_PICK_TITLE_PAD_X_DP 16
#define SR_PICK_TITLE_GAP_DP 8
#define SR_PICK_ROW_DP 44
#define SR_PICK_ROWS 7
#define SR_PICK_CURSOR_INSET_X_DP 8
#define SR_PICK_CURSOR_INSET_Y_DP 2
#define SR_PICK_TEXT_PAD_DP 12
#define SR_PICK_DOT_DP 8
#define SR_PICK_SCRIM_ALPHA 179 // 70 %
#define SR_PICK_PANEL_RGB 0x12, 0x12, 0x12
#define SR_PICK_CARD_RGB 0x1E, 0x1E, 0x1E

// The help card
#define SR_HELP_SCRIM_ALPHA 204 // 80 %
#define SR_HELP_MIN_W_DP 280
#define SR_HELP_MAX_W_DP 480
#define SR_HELP_MARGIN_DP 16
#define SR_HELP_GAP_DP 12
#define SR_HELP_SHEET_RADIUS_DP 20
#define SR_HELP_SHEET_PAD_DP 8
#define SR_HELP_SHEET_PCT 14 // the sheet: the accent at 14 % over black
#define SR_HELP_CARD_RADIUS_DP 14
#define SR_HELP_CARD_PAD_DP 20
#define SR_HELP_EDGE_ALPHA 26 // the card's edge: white at 10 %
#define SR_HELP_TITLE_GREY 97 // the name: white at 38 % on the black card
#define SR_HELP_TITLE_GAP_DP 8
#define SR_HELP_SCROLL_DP 72

// ============================================
// Modals (the picker, the help card)
// ============================================

// The page under a modal: drawn by draw_under (the caller's page without its hint bar; NULL: what the screen holds),
// kept as an opaque snapshot (blend mode none: each redraw replaces the last frame, never blends into it). Replaces
// old: freed once the new copy is made; when it can't be made, old is returned and kept (NULL only when there was
// none).
static SDL_Surface* sr_snapshot(SDL_Surface* screen, SRDrawUnder draw_under, void* ctx, SDL_Surface* old) {
	if (draw_under)
		draw_under(screen, ctx);
	SDL_Surface* s = SDL_ConvertSurface(screen, screen->format, 0);
	if (!s)
		return old;
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
	if (old)
		SDL_FreeSurface(old);
	return s;
}

static void (*sr_before_sleep)(void);
static void (*sr_after_sleep)(void);

void SettingsRows_setSleepHooks(void (*before_sleep)(void), void (*after_sleep)(void)) {
	sr_before_sleep = before_sleep;
	sr_after_sleep = after_sleep;
}

// A modal frame's housekeeping, as the caller's own loop does it: sleep / power off / battery (PWR_update with the
// caller's sleep hooks), the status bar. True when the page under the modal should be drawn again (the clock, the
// battery, a wake).
static bool sr_modal_tick(void) {
	bool dirty = false;
	IndicatorType show_setting = INDICATOR_NONE;
	PWR_update(&dirty, &show_setting, sr_before_sleep, sr_after_sleep);
	if (UI_statusBarChanged())
		dirty = true;
	return dirty;
}

// ============================================
// The picker
// ============================================

int SettingsRows_pick(SDL_Surface* screen, SRDrawUnder draw_under, void* ctx, const char* title,
					  const char* const* labels, int count, int current) {
	if (!screen || !labels || count <= 0)
		return -1;
	SDL_Surface* under = sr_snapshot(screen, draw_under, ctx, NULL);
	if (!under)
		return -1;

	int cursor = current >= 0 && current < count ? current : 0;
	int row_h = NX_DP(SR_PICK_ROW_DP);
	int margin = NX_DP(SR_PICK_MARGIN_DP);
	int pad = NX_DP(SR_PICK_PANEL_PAD_DP);
	int card_pad_y = NX_DP(SR_PICK_CARD_PAD_Y_DP);
	int title_h = TTF_FontHeight(font.tiny);
	int title_gap = NX_DP(SR_PICK_TITLE_GAP_DP);
	int hint_top = UI_buttonHintBarTop(screen->h);

	int panel_w = NX_DP(SR_PICK_MAX_W_DP);
	if (panel_w > screen->w - 2 * margin)
		panel_w = screen->w - 2 * margin;
	int card_w = panel_w - 2 * pad;
	int fixed_h = 2 * pad + 2 * card_pad_y + title_h + title_gap;
	int rows = count < SR_PICK_ROWS ? count : SR_PICK_ROWS;
	int fit = (hint_top - margin - fixed_h) / row_h; // the panel over the hint bar, margin clear of the top
	if (rows > fit)
		rows = fit;
	if (rows < 1)
		rows = 1;
	int panel_h = fixed_h + rows * row_h;
	int panel_x = (screen->w - panel_w) / 2;
	int panel_y = (screen->h - panel_h) / 2;
	if (panel_y + panel_h > hint_top)
		panel_y = hint_top - panel_h;
	if (panel_y < margin)
		panel_y = margin;
	int card_x = panel_x + pad, card_y = panel_y + pad, card_h = panel_h - 2 * pad;
	int list_y = card_y + card_pad_y + title_h + title_gap;
	int list_h = rows * row_h;

	SDL_Surface* scrim = NULL; // the 70 % scrim (a full screen): freed on close
	int scroll = UI_scrollKeepClear(cursor, cursor - rows / 2, rows, count);
	int result = -1;
	bool dirty = true;
	PAD_reset();
	while (1) {
		if (app_quit) // a caught SIGTERM: back to the app's loop, which saves on its way out
			break;
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_B))
			break;
		if (PAD_justPressed(BTN_A)) {
			result = cursor;
			break;
		}
		if (PAD_justRepeated(BTN_UP)) {
			cursor = (cursor - 1 + count) % count;
			dirty = true;
		} else if (PAD_justRepeated(BTN_DOWN)) {
			cursor = (cursor + 1) % count;
			dirty = true;
		} else if (PAD_justRepeated(BTN_L1)) {
			cursor = cursor - rows < 0 ? 0 : cursor - rows;
			dirty = true;
		} else if (PAD_justRepeated(BTN_R1)) {
			cursor = cursor + rows >= count ? count - 1 : cursor + rows;
			dirty = true;
		}
		if (sr_modal_tick()) {
			under = sr_snapshot(screen, draw_under, ctx, under); // the clock / battery as they are now
			dirty = true;
		}
		if (!dirty) {
			GFX_sync();
			continue;
		}
		dirty = false;
		scroll = UI_scrollKeepClear(cursor, scroll, rows, count);

		SDL_BlitSurface(under, NULL, screen, NULL);
		SDL_Surface* s = UI_getScrimAlpha(&scrim, screen->w, screen->h, SR_PICK_SCRIM_ALPHA);
		if (s)
			SDL_BlitSurface(s, NULL, screen, NULL);
		UI_fillRoundedRect(screen, panel_x, panel_y, panel_w, panel_h, NX_DP(SR_PICK_PANEL_RADIUS_DP),
						   SDL_MapRGB(screen->format, SR_PICK_PANEL_RGB));
		UI_fillRoundedRect(screen, card_x, card_y, card_w, card_h, NX_DP(SR_PICK_CARD_RADIUS_DP),
						   SDL_MapRGB(screen->format, SR_PICK_CARD_RGB));

		int tpad = NX_DP(SR_PICK_TITLE_PAD_X_DP);
		char fitted[256];
		GFX_truncateText(font.tiny, title ? title : "", fitted, sizeof(fitted), card_w - 2 * tpad, 0);
		sr_text(screen, font.tiny, fitted, COLOR_GRAY, card_x + tpad, card_y + card_pad_y);

		SDL_Rect old_clip;
		SDL_GetClipRect(screen, &old_clip);
		SDL_SetClipRect(screen, &(SDL_Rect){card_x, list_y, card_w, list_h});
		int cin_x = NX_DP(SR_PICK_CURSOR_INSET_X_DP), cin_y = NX_DP(SR_PICK_CURSOR_INSET_Y_DP);
		int text_pad = NX_DP(SR_PICK_TEXT_PAD_DP), dot = NX_DP(SR_PICK_DOT_DP);
		for (int i = scroll; i < count && i < scroll + rows; i++) {
			int ry = list_y + (i - scroll) * row_h;
			bool on = i == cursor;
			if (on)
				sr_shape(screen, card_x + cin_x, ry + cin_y, card_w - 2 * cin_x, row_h - 2 * cin_y,
						 (row_h - 2 * cin_y) / 2.0f, 0, UI_accent());
			SDL_Color c = on ? UI_onAccent() : UI_getListTextColor(0);
			int tx = card_x + cin_x + text_pad;
			int tmax = card_w - 2 * (cin_x + text_pad) - (dot + text_pad);
			GFX_truncateText(font.small, labels[i] ? labels[i] : "", fitted, sizeof(fitted), tmax > 0 ? tmax : 0, 0);
			sr_text(screen, font.small, fitted, c, tx, ry + (row_h - TTF_FontHeight(font.small)) / 2);
			if (i == current) // the value in force: a dot at the row's end
				sr_shape(screen, card_x + card_w - cin_x - text_pad - dot, ry + (row_h - dot) / 2, dot, dot, dot / 2.0f,
						 0, c);
		}
		SDL_SetClipRect(screen, &old_clip);
		UI_renderScrollFadesOver(screen, card_x, list_y, card_w, list_h, scroll > 0, scroll + rows < count,
								 (SDL_Color){SR_PICK_CARD_RGB, 255});

		UI_renderButtonHintBar(screen, (char*[]){"B", "CANCEL", "A", "SELECT", NULL});
		GFX_flip(screen);
	}
	PAD_poll();
	PAD_reset(); // the closing press stays here
	SDL_FreeSurface(under);
	if (scrim)
		SDL_FreeSurface(scrim);
	return result;
}

// ============================================
// The help card
// ============================================

// The 80 % scrim with the row's plate left lit: alpha 0 inside the rounded rect, SR_HELP_SCRIM_ALPHA outside (the
// edge anti-aliased). *cache / *last: the card's own (freed when it closes), rebuilt when the size or rect changes.
static SDL_Surface* sr_scrim_hole(SDL_Surface** cache, SDL_Rect* last, int w, int h, SDL_Rect hole, float radius) {
	SDL_Surface* s = *cache;
	if (s && s->w == w && s->h == h && last->x == hole.x && last->y == hole.y && last->w == hole.w &&
		last->h == hole.h)
		return s;
	if (s)
		SDL_FreeSurface(s);
	*cache = s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!s)
		return NULL;
	SDL_FillRect(s, NULL, (Uint32)SR_HELP_SCRIM_ALPHA << 24);
	if (SDL_MUSTLOCK(s))
		SDL_LockSurface(s);
	for (int y = 0; y < hole.h; y++) {
		int sy = hole.y + y;
		if (sy < 0 || sy >= h)
			continue;
		Uint32* px = (Uint32*)((Uint8*)s->pixels + sy * s->pitch);
		for (int x = 0; x < hole.w; x++) {
			int sx = hole.x + x;
			if (sx < 0 || sx >= w)
				continue;
			float cov = sr_clamp01(0.5f - sr_box_d(x, y, hole.w, hole.h, radius));
			px[sx] = (Uint32)lroundf((1.0f - cov) * SR_HELP_SCRIM_ALPHA) << 24;
		}
	}
	if (SDL_MUSTLOCK(s))
		SDL_UnlockSurface(s);
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	*last = hole;
	return s;
}

#define SR_HELP_LINES 96

void SettingsRows_help(SDL_Surface* screen, SRDrawUnder draw_under, void* ctx, const SDL_Rect* row, const char* title,
					   const char* text) {
	if (!screen || !row || !text || !text[0])
		return;
	SDL_Surface* under = sr_snapshot(screen, draw_under, ctx, NULL);
	if (!under)
		return;

	int margin = NX_DP(SR_HELP_MARGIN_DP), gap = NX_DP(SR_HELP_GAP_DP);
	int pad = NX_DP(SR_HELP_SHEET_PAD_DP), card_pad = NX_DP(SR_HELP_CARD_PAD_DP);
	int title_gap = NX_DP(SR_HELP_TITLE_GAP_DP);
	int hint_h = SCALE1(BUTTON_SIZE) + pad; // the DOWN SCROLL hint under the card (pad over it; the sheet's pad under)
	int tiny_h = TTF_FontHeight(font.tiny), small_h = TTF_FontHeight(font.small);

	// the note's width from the row's, its text wrapped to the card
	int note_w = SR_helpWidth(screen->w, row->w, NX_DP(SR_HELP_MIN_W_DP), NX_DP(SR_HELP_MAX_W_DP), margin);
	int text_w = note_w - 2 * pad - 2 * card_pad;
	static char title_lines[2][SR_LINE_MAX];
	static char body[SR_HELP_LINES][SR_LINE_MAX];
	bool more = false;
	int nt = sr_wrap(font.tiny, title ? title : "", text_w, title_lines, 2, &more);
	int nb = sr_wrap(font.small, text, text_w, body, SR_HELP_LINES, &more);
	int content_h = nt * tiny_h + (nt > 0 ? title_gap : 0) + nb * small_h;
	int note_h = 2 * pad + 2 * card_pad + content_h;

	int scroll = 0;
	bool dirty = true;
	SDL_Surface* scrim_cache = NULL; // the scrim with the plate's hole (a full screen): freed on close
	SDL_Rect scrim_rect = {0, 0, 0, 0};
	PAD_reset();
	while (1) {
		if (app_quit) // a caught SIGTERM: back to the app's loop, which saves on its way out
			break;
		GFX_startFrame();
		PAD_poll();
		if (PAD_justPressed(BTN_A) || PAD_justPressed(BTN_B) || PAD_justPressed(BTN_X) || PAD_justPressed(BTN_MENU))
			break;
		if (sr_modal_tick()) {
			under = sr_snapshot(screen, draw_under, ctx, under); // the clock / battery as they are now
			dirty = true;
		}

		// where the note goes (the row may move when the page under it is drawn again)
		SRHelpPlace place = SR_helpPlace(screen->w, screen->h, row->x, row->y, row->h, note_w, note_h, gap, margin);
		place = SR_helpClamp(place, screen->h, note_h, 2 * pad + 2 * card_pad + 2 * small_h + hint_h, margin);
		bool scrolls = note_h > place.max_h;
		int sheet_h = scrolls ? place.max_h : note_h;
		int card_h = sheet_h - 2 * pad - (scrolls ? hint_h : 0);
		int view_h = card_h - 2 * card_pad;
		int max_scroll = content_h - view_h > 0 ? content_h - view_h : 0;

		int step = NX_DP(SR_HELP_SCROLL_DP);
		if (PAD_justRepeated(BTN_DOWN) && scroll < max_scroll) {
			scroll = scroll + step < max_scroll ? scroll + step : max_scroll;
			dirty = true;
		} else if (PAD_justRepeated(BTN_UP) && scroll > 0) {
			scroll = scroll - step > 0 ? scroll - step : 0;
			dirty = true;
		}
		if (scroll > max_scroll)
			scroll = max_scroll;
		if (!dirty) {
			GFX_sync();
			continue;
		}
		dirty = false;

		// the page under the scrim, the row's plate left lit
		SDL_BlitSurface(under, NULL, screen, NULL);
		SDL_Surface* scrim = sr_scrim_hole(&scrim_cache, &scrim_rect, screen->w, screen->h, *row, NX_DP(SR_PLATE_RADIUS_DP));
		if (scrim)
			SDL_BlitSurface(scrim, NULL, screen, NULL);

		// the sheet (the accent at 14 % over black), the black card with its 1 dp white-10 % edge
		SDL_Color a = UI_accent();
		int sx = place.x, sy = place.y;
		UI_fillRoundedRect(screen, sx, sy, note_w, sheet_h, NX_DP(SR_HELP_SHEET_RADIUS_DP),
						   SDL_MapRGB(screen->format, a.r * SR_HELP_SHEET_PCT / 100, a.g * SR_HELP_SHEET_PCT / 100,
									  a.b * SR_HELP_SHEET_PCT / 100));
		int cx = sx + pad, cy = sy + pad, cw = note_w - 2 * pad;
		UI_fillRoundedRect(screen, cx, cy, cw, card_h, NX_DP(SR_HELP_CARD_RADIUS_DP), SDL_MapRGB(screen->format, 0, 0, 0));
		sr_shape(screen, cx, cy, cw, card_h, NX_DP(SR_HELP_CARD_RADIUS_DP), SR_DPF(1),
				 (SDL_Color){255, 255, 255, SR_HELP_EDGE_ALPHA});

		// the name (white 38 % on the black card) and the text, scrolled, clipped to the card's padding
		SDL_Rect view = {cx + card_pad, cy + card_pad, text_w, view_h};
		SDL_Rect old_clip;
		SDL_GetClipRect(screen, &old_clip);
		SDL_SetClipRect(screen, &view);
		int ty = view.y - scroll;
		SDL_Color dim = {SR_HELP_TITLE_GREY, SR_HELP_TITLE_GREY, SR_HELP_TITLE_GREY, 255};
		for (int i = 0; i < nt; i++, ty += tiny_h)
			sr_text(screen, font.tiny, title_lines[i], dim, view.x, ty);
		if (nt > 0)
			ty += title_gap;
		for (int i = 0; i < nb; i++, ty += small_h) {
			if (ty + small_h <= view.y || ty >= view.y + view.h)
				continue;
			sr_text(screen, font.small, body[i], COLOR_WHITE, view.x, ty);
		}
		SDL_SetClipRect(screen, &old_clip);
		if (scrolls) {
			UI_renderScrollFades(screen, cx + 1, view.y, cw - 2, view_h, scroll > 0, scroll < max_scroll);
			if (scroll < max_scroll) { // DOWN SCROLL under the card, inside the sheet
				int bw = GFX_getButtonWidth("SCROLL", "DOWN");
				GFX_blitButton("SCROLL", "DOWN", screen,
							   &(SDL_Rect){sx + (note_w - bw) / 2, cy + card_h + pad, 0, 0});
			}
		}
		GFX_flip(screen);
	}
	PAD_poll();
	PAD_reset(); // the closing press stays here
	SDL_FreeSurface(under);
	if (scrim_cache)
		SDL_FreeSurface(scrim_cache);
}
