// In-process on-screen keyboard, drawn and driven like nx-mobile's NX keyboard (NxKeyboard.kt, TextEntry.kt): the
// prompt's box (its title over an outlined field) above a docked panel of rounded keys, Space in the middle of the
// bottom row and the prompt's confirm key at its right end on the accent. The keys and the highlight's moves are
// kb_keys.h; the caret helpers kb_utf8.h.
#include "ui_keyboard.h"
#include "ui_draw.h"
#include "ui_buttonhintbar.h"
#include "kb_keys.h"
#include "kb_utf8.h"
#include "api.h"
#include "config.h"
#include "defines.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KB_MAX_INPUT 128
// the caret's blink half-period (NxEntryField's 530 ms)
#define KB_BLINK_MS 530

// nx-mobile's fixed greys (NxTheme.kt): the panels, the modal's card, a field's and a key's ground
#define KB_RGB_PANEL 0x12, 0x12, 0x12
#define KB_RGB_CARD 0x1E, 0x1E, 0x1E
#define KB_RGB_GROUND 0x2A, 0x2A, 0x2A

// Metrics in UI units (SCALE1): nx-mobile's dp tightened, as the handheld's UI units are large for its screen. A key
// 40 tall where there is room and never under 16, 4 apart, the keys 6 in from the screen's sides and the panel 6
// over them.
#define KB_KEY_H 40
#define KB_KEY_MIN_H 16
#define KB_GAP 4
#define KB_SIDE 6
#define KB_TOP 6
#define KB_KEY_RADIUS 6
// The prompt's box: the panel round a card holding the title and the field.
#define KB_MODAL_MARGIN 8
#define KB_MODAL_MAX_W 420
#define KB_MODAL_RADIUS 16
#define KB_MODAL_PAD 5
#define KB_CARD_RADIUS 11
#define KB_CARD_PAD 9
#define KB_CAPTION_GAP 6
#define KB_FIELD_PAD_X 8
#define KB_FIELD_PAD_Y 3
#define KB_FIELD_RADIUS 8
#define KB_FIELD_BORDER 1.5

typedef struct {
	const char* prompt;
	const char* confirm; // the Done key's word and the START hint's
	char input[KB_MAX_INPUT + 1];
	int len;
	int caret;	   // byte offset of the edit position, always on a char boundary
	bool on_field; // the highlight is in the field (moving the caret), not on a key
	KbPos at;	   // the key highlighted (kept while in the field, where DOWN returns to)
	int page;	   // KB_PAGE_*
	bool shift;	   // one-shot: the next letter is a capital
	bool caret_on; // the blink's phase
} KbState;

// ---------------------------------------------------------------------------------------------------------------
// Drawing helpers

static uint32_t kb_px_get(SDL_Surface* s, int x, int y) {
	uint8_t* p = (uint8_t*)s->pixels + y * s->pitch + x * s->format->BytesPerPixel;
	return s->format->BytesPerPixel == 2 ? *(uint16_t*)p : *(uint32_t*)p;
}

static void kb_px_put(SDL_Surface* s, int x, int y, uint32_t pixel) {
	uint8_t* p = (uint8_t*)s->pixels + y * s->pitch + x * s->format->BytesPerPixel;
	if (s->format->BytesPerPixel == 2)
		*(uint16_t*)p = (uint16_t)pixel;
	else
		*(uint32_t*)p = pixel;
}

static float kb_seg_dist(float px, float py, float ax, float ay, float bx, float by) {
	float dx = bx - ax, dy = by - ay;
	float l2 = dx * dx + dy * dy;
	float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
	t = t < 0 ? 0 : t > 1 ? 1
						  : t;
	float ex = ax + t * dx - px, ey = ay + t * dy - py;
	return sqrtf(ex * ex + ey * ey);
}

// A line icon (the font has no ⇧ or ⌫): `n` points in a unit box, scaled to w x h at (x, y), joined into a closed
// outline; `fill` paints the inside too. `strokes` are extra loose segments (pairs of points). Anti-aliased by 4x4
// supersampling, blended over what is there.
static void kb_draw_icon(SDL_Surface* dst, int x, int y, int w, int h, const float (*pts)[2], int n, bool fill,
						 const float (*strokes)[2], int nstrokes, float thick, SDL_Color c) {
	if (SDL_MUSTLOCK(dst))
		SDL_LockSurface(dst);
	float half = thick / 2;
	int m = (int)thick + 1;
	for (int py = y - m; py < y + h + m; py++) {
		if (py < 0 || py >= dst->h)
			continue;
		for (int px = x - m; px < x + w + m; px++) {
			if (px < 0 || px >= dst->w)
				continue;
			int hits = 0;
			for (int sy = 0; sy < 4; sy++)
				for (int sx = 0; sx < 4; sx++) {
					float fx = px + (sx + 0.5f) / 4, fy = py + (sy + 0.5f) / 4;
					bool in = false;
					for (int i = 0; i < n && !in; i++) {
						const float* a = pts[i];
						const float* b = pts[(i + 1) % n];
						in = kb_seg_dist(fx, fy, x + a[0] * w, y + a[1] * h, x + b[0] * w, y + b[1] * h) <= half;
					}
					for (int i = 0; i < nstrokes * 2 && !in; i += 2) {
						const float* a = strokes[i];
						const float* b = strokes[i + 1];
						in = kb_seg_dist(fx, fy, x + a[0] * w, y + a[1] * h, x + b[0] * w, y + b[1] * h) <= half;
					}
					if (!in && fill) { // even-odd point in polygon
						for (int i = 0, j = n - 1; i < n; j = i++) {
							float yi = y + pts[i][1] * h, yj = y + pts[j][1] * h;
							float xi = x + pts[i][0] * w, xj = x + pts[j][0] * w;
							if ((yi > fy) != (yj > fy) && fx < (xj - xi) * (fy - yi) / (yj - yi) + xi)
								in = !in;
						}
					}
					hits += in;
				}
			if (!hits)
				continue;
			float cov = hits / 16.0f;
			uint8_t r, g, b;
			SDL_GetRGB(kb_px_get(dst, px, py), dst->format, &r, &g, &b);
			kb_px_put(dst, px, py,
					  SDL_MapRGB(dst->format, (uint8_t)(c.r * cov + r * (1 - cov) + 0.5f),
								 (uint8_t)(c.g * cov + g * (1 - cov) + 0.5f), (uint8_t)(c.b * cov + b * (1 - cov) + 0.5f)));
		}
	}
	if (SDL_MUSTLOCK(dst))
		SDL_UnlockSurface(dst);
}

// ⇧, outlined; filled while shift is on.
static void kb_draw_shift(SDL_Surface* dst, int cx, int cy, int size, bool on, float thick, SDL_Color c) {
	static const float arrow[][2] = {{0.5f, 0.0f}, {1.0f, 0.5f}, {0.74f, 0.5f}, {0.74f, 1.0f}, {0.26f, 1.0f}, {0.26f, 0.5f}, {0.0f, 0.5f}};
	kb_draw_icon(dst, cx - size / 2, cy - size / 2, size, size, arrow, 7, on, NULL, 0, thick, c);
}

// ⌫: a tag pointing left with an x in it.
static void kb_draw_backspace(SDL_Surface* dst, int cx, int cy, int size, float thick, SDL_Color c) {
	static const float tag[][2] = {{0.32f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.32f, 1.0f}, {0.0f, 0.5f}};
	static const float x[][2] = {{0.52f, 0.3f}, {0.8f, 0.7f}, {0.8f, 0.3f}, {0.52f, 0.7f}};
	int w = size * 4 / 3;
	kb_draw_icon(dst, cx - w / 2, cy - size / 2, w, size, tag, 5, false, x, 2, thick, c);
}

static uint32_t kb_rgb(SDL_Surface* s, uint8_t r, uint8_t g, uint8_t b) {
	return SDL_MapRGB(s->format, r, g, b);
}

// How far `c`'s ink rises above the baseline in `f` (0 when the font has no such glyph).
static int kb_glyph_top(TTF_Font* f, char c) {
	int minx, maxx, miny, maxy, adv;
	return TTF_GlyphMetrics(f, (Uint16)(unsigned char)c, &minx, &maxx, &miny, &maxy, &adv) == 0 ? maxy : 0;
}

// `text` centred on (cx, cy) in `f`, or in a smaller font when it is wider than `max_w`. Centred on its letters, not
// on the font's line box (whose descender room would sit them low): an all-lowercase label ("q", "space", "abc") by
// the x-height, anything else ("1", "Search", "#+=") by the cap height, so every key in a row shares one baseline
// per kind and descenders ("g", "_") hang below as on a phone's keyboard.
static void kb_text_centred(SDL_Surface* dst, TTF_Font* f, const char* text, int cx, int cy, int max_w, SDL_Color c) {
	TTF_Font* fonts[] = {f, font.medium, font.small, font.tiny};
	TTF_Font* used = NULL;
	SDL_Surface* t = NULL;
	for (int i = 0; i < 4 && fonts[i]; i++) {
		if (t)
			SDL_FreeSurface(t);
		used = fonts[i];
		t = GFX_renderText(used, text, c);
		if (!t || t->w <= max_w)
			break;
	}
	if (!t)
		return;
	bool lower = true;
	for (const char* p = text; *p && lower; p++)
		lower = islower((unsigned char)*p);
	int band = kb_glyph_top(used, lower ? 'x' : 'H');
	// the surface's top is the font's ascent above the baseline; the band's middle goes on cy
	int y = band > 0 ? cy + band / 2 - TTF_FontAscent(used) : cy - t->h / 2;
	SDL_BlitSurface(t, NULL, dst, &(SDL_Rect){cx - t->w / 2, y});
	SDL_FreeSurface(t);
}

// ---------------------------------------------------------------------------------------------------------------
// The screen

// The keys' and the field's font: MiSans Regular (RES_PATH/font1-regular.ttf) at font.large's size, opened on first
// use and kept for the process; font.large (the Semibold UI font) when the file can't be opened. The lit key, the
// confirm key and the title use font.large itself, the Semibold of nx-mobile's keyboard.
#define KB_REGULAR_FONT_FILE "font1-regular.ttf"
static TTF_Font* kb_regular_font(void) {
	static TTF_Font* f;
	static bool tried;
	if (!tried) {
		tried = true;
		char path[512];
		snprintf(path, sizeof(path), "%s/%s", RES_PATH, KB_REGULAR_FONT_FILE);
		f = TTF_OpenFont(path, SCALE1(FONT_LARGE));
		if (!f)
			LOG_info("ui_keyboard: %s not opened (%s), the keys use the UI font\n", path, TTF_GetError());
	}
	return f ? f : font.large;
}

// The prompt's box height: its panel and card padding round the title and the field.
static int kb_modal_height(void) {
	int cap_h = TTF_FontHeight(font.large);
	int field_h = TTF_FontHeight(font.large) + SCALE1(KB_FIELD_PAD_Y) * 2;
	return SCALE1(KB_MODAL_PAD) * 2 + SCALE1(KB_CARD_PAD) * 2 + cap_h + SCALE1(KB_CAPTION_GAP) + field_h;
}

// The prompt's box at (x, y): the title and the field with its text and caret.
static void kb_draw_modal(SDL_Surface* screen, const KbState* st, int x, int y, int w, int h) {
	SDL_Color list_text = uintToColour(THEME_COLOR4_255);
	UI_fillRoundedRect(screen, x, y, w, h, SCALE1(KB_MODAL_RADIUS), kb_rgb(screen, KB_RGB_PANEL));
	int pad = SCALE1(KB_MODAL_PAD);
	int cx = x + pad, cy = y + pad, cw = w - pad * 2, ch = h - pad * 2;
	UI_fillRoundedRect(screen, cx, cy, cw, ch, SCALE1(KB_CARD_RADIUS), kb_rgb(screen, KB_RGB_CARD));
	int in_x = cx + SCALE1(KB_CARD_PAD), in_w = cw - SCALE1(KB_CARD_PAD) * 2;
	int ty = cy + SCALE1(KB_CARD_PAD);

	// The title, Semibold
	TTF_Font* cap = font.large;
	int cap_h = TTF_FontHeight(cap);
	if (st->prompt && st->prompt[0]) {
		SDL_Surface* t = GFX_renderText(cap, st->prompt, list_text);
		if (t) {
			SDL_Rect src = {0, 0, t->w < in_w ? t->w : in_w, t->h};
			SDL_BlitSurface(t, &src, screen, &(SDL_Rect){in_x, ty});
			SDL_FreeSurface(t);
		}
	}
	ty += cap_h + SCALE1(KB_CAPTION_GAP);

	// The field: an outline (full strength while the highlight is in it, else the main colour at 55%) round its
	// ground, the text scrolled to keep the caret in sight
	int text_h = TTF_FontHeight(font.large);
	int fh = text_h + SCALE1(KB_FIELD_PAD_Y) * 2;
	int border = SCALE1(KB_FIELD_BORDER);
	SDL_Color main = uintToColour(THEME_COLOR1_255);
	SDL_Color edge = st->on_field ? list_text
								  : (SDL_Color){(uint8_t)(main.r * 0.55f + 0x2A * 0.45f), (uint8_t)(main.g * 0.55f + 0x2A * 0.45f),
												(uint8_t)(main.b * 0.55f + 0x2A * 0.45f), 255};
	UI_fillRoundedRect(screen, in_x, ty, in_w, fh, SCALE1(KB_FIELD_RADIUS), kb_rgb(screen, edge.r, edge.g, edge.b));
	UI_fillRoundedRect(screen, in_x + border, ty + border, in_w - border * 2, fh - border * 2,
					   SCALE1(KB_FIELD_RADIUS) - border, kb_rgb(screen, KB_RGB_GROUND));

	int view_x = in_x + SCALE1(KB_FIELD_PAD_X);
	int view_w = in_w - SCALE1(KB_FIELD_PAD_X) * 2;
	int caret_w = SCALE1(1) > 2 ? SCALE1(1) : 2;
	int caret_x = 0; // caret offset into the rendered text
	if (st->caret > 0) {
		char head[KB_MAX_INPUT + 1];
		snprintf(head, sizeof(head), "%.*s", st->caret, st->input);
		GFX_measureText(kb_regular_font(), head, &caret_x, NULL);
	}
	SDL_Surface* t = st->input[0] ? GFX_renderText(kb_regular_font(), st->input, list_text) : NULL;
	int text_w = t ? t->w : 0;
	int src_x = 0;
	if (text_w + caret_w > view_w) {
		src_x = caret_x + caret_w - view_w;
		if (src_x < 0)
			src_x = 0;
		if (src_x > text_w + caret_w - view_w)
			src_x = text_w + caret_w - view_w;
	}
	int text_y = ty + (fh - text_h) / 2;
	if (t) {
		int shown = text_w - src_x < view_w ? text_w - src_x : view_w;
		SDL_BlitSurface(t, &(SDL_Rect){src_x, 0, shown, t->h}, screen, &(SDL_Rect){view_x, text_y});
		SDL_FreeSurface(t);
	}
	if (st->caret_on)
		SDL_FillRect(screen, &(SDL_Rect){view_x + caret_x - src_x, text_y + text_h / 8, caret_w, text_h * 3 / 4},
					 kb_rgb(screen, list_text.r, list_text.g, list_text.b));
}

static void kb_draw_key(SDL_Surface* screen, const KbState* st, const KbKey* key, bool lit, int x, int y, int w, int h) {
	bool action = key->kind == KB_KEY_DONE;
	uint32_t bg = lit ? THEME_COLOR1 : action ? THEME_COLOR2
											  : kb_rgb(screen, KB_RGB_GROUND);
	UI_fillRoundedRect(screen, x, y, w, h, SCALE1(KB_KEY_RADIUS), bg);
	SDL_Color ink = lit ? uintToColour(THEME_COLOR5_255) : action ? (SDL_Color){255, 255, 255, 255}
																  : uintToColour(THEME_COLOR4_255);
	int cx = x + w / 2, cy = y + h / 2;
	// the lit key and the confirm key in Semibold, the rest in Regular, as nx-mobile's
	TTF_Font* f = (lit || action) ? font.large : kb_regular_font();
	int icon = TTF_FontHeight(font.large) * 9 / 20;
	float thick = SCALE1(1) * 0.9f > 1.5f ? SCALE1(1) * 0.9f : 1.5f;
	char label[2] = {0};
	switch (key->kind) {
	case KB_KEY_CHAR:
		label[0] = st->shift && st->page == KB_PAGE_LETTERS ? (char)toupper((unsigned char)key->c) : key->c;
		kb_text_centred(screen, f, label, cx, cy, w, ink);
		break;
	case KB_KEY_SHIFT:
		kb_draw_shift(screen, cx, cy, icon, st->shift, thick, ink);
		break;
	case KB_KEY_BACKSPACE:
		kb_draw_backspace(screen, cx, cy, icon, thick, ink);
		break;
	case KB_KEY_SYMBOLS:
		kb_text_centred(screen, f, st->page == KB_PAGE_LETTERS ? "#+=" : "abc", cx, cy, w - SCALE1(4), ink);
		break;
	case KB_KEY_SPACE:
		kb_text_centred(screen, f, "space", cx, cy, w - SCALE1(4), ink);
		break;
	case KB_KEY_DONE:
		kb_text_centred(screen, f, st->confirm, cx, cy, w - SCALE1(4), ink);
		break;
	}
}

static void kb_draw(SDL_Surface* screen, const KbState* st) {
	int W = screen->w, H = screen->h;
	int bar_h = BAR_HEIGHT;
	int gap = SCALE1(KB_GAP);

	SDL_FillRect(screen, NULL, kb_rgb(screen, 0, 0, 0));

	// Keys: as tall as they may be with the prompt's box above them and the hint bar under them
	int modal_h = kb_modal_height();
	int margin = SCALE1(KB_MODAL_MARGIN);
	int room = H - bar_h - SCALE1(KB_TOP) * 2 - margin * 2 - modal_h - gap * (KB_KEY_ROWS - 1);
	int key_h = room / KB_KEY_ROWS;
	if (key_h > SCALE1(KB_KEY_H))
		key_h = SCALE1(KB_KEY_H);
	if (key_h < SCALE1(KB_KEY_MIN_H))
		key_h = SCALE1(KB_KEY_MIN_H);
	int keys_h = KB_KEY_ROWS * key_h + (KB_KEY_ROWS - 1) * gap;
	int panel_y = H - bar_h - keys_h - SCALE1(KB_TOP) * 2;
	SDL_FillRect(screen, &(SDL_Rect){0, panel_y, W, H - panel_y}, kb_rgb(screen, KB_RGB_PANEL));

	// The prompt's box, centred in the room above the keyboard
	int modal_w = W - margin * 2;
	if (modal_w > SCALE1(KB_MODAL_MAX_W))
		modal_w = SCALE1(KB_MODAL_MAX_W);
	int modal_y = (panel_y - modal_h) / 2;
	if (modal_y < margin)
		modal_y = margin;
	kb_draw_modal(screen, st, (W - modal_w) / 2, modal_y, modal_w, modal_h);

	// Each row stretched across the panel, its keys sharing the width by their weights
	int left = SCALE1(KB_SIDE);
	int row_w = W - left * 2;
	int y = panel_y + SCALE1(KB_TOP);
	for (int r = 0; r < KB_KEY_ROWS; r++) {
		int n = KbKeys_rowLen(st->page, r);
		int units = KbKeys_rowUnits(st->page, r);
		int avail = row_w - gap * (n - 1);
		int cum = 0;
		for (int c = 0; c < n; c++) {
			const KbKey* key = &KbKeys_row(st->page, r)[c];
			int u = KbKeys_width(key->kind);
			int x0 = left + avail * cum / units + gap * c;
			int x1 = left + avail * (cum + u) / units + gap * c;
			cum += u;
			bool lit = !st->on_field && st->at.row == r && st->at.col == c;
			kb_draw_key(screen, st, key, lit, x0, y, x1 - x0, key_h);
		}
		y += key_h + gap;
	}

	// What the buttons do here (nx-mobile's keyboardHints minus B, which the bar's four-hint cap drops first anyway)
	char confirm_hint[32];
	snprintf(confirm_hint, sizeof(confirm_hint), "%s", st->confirm);
	for (char* p = confirm_hint; *p; p++)
		*p = (char)toupper((unsigned char)*p);
	if (st->on_field)
		UI_renderButtonHintBar(screen, (char*[]){"START", confirm_hint, "LEFT/RIGHT", "MOVE CURSOR", "Y", "SPACE", "X",
												 "DELETE", NULL});
	else
		UI_renderButtonHintBar(screen, (char*[]){"START", confirm_hint, "Y", "SPACE", "X", "DELETE", "A", "TYPE", NULL});

	GFX_flip(screen);
}

// ---------------------------------------------------------------------------------------------------------------
// Editing

// Insert one ASCII character at the caret; false when the input is full.
static bool kb_insert(KbState* st, char c) {
	if (st->len >= KB_MAX_INPUT)
		return false;
	memmove(st->input + st->caret + 1, st->input + st->caret, st->len - st->caret + 1);
	st->input[st->caret] = c;
	st->len++;
	st->caret++;
	return true;
}

// Delete the character before the caret.
static bool kb_backspace(KbState* st) {
	if (st->caret == 0)
		return false;
	int start = KbUtf8_prev(st->input, st->caret);
	memmove(st->input + start, st->input + st->caret, st->len - st->caret + 1);
	st->len -= st->caret - start;
	st->caret = start;
	return true;
}

// The confirm: the typed text, or NULL when there is none (empty = cancel).
static char* kb_confirm(const KbState* st) {
	PAD_reset();
	return st->len == 0 ? NULL : strdup(st->input);
}

char* UIKeyboard_open(const char* prompt) {
	return UIKeyboard_openEx(prompt, NULL, NULL);
}

char* UIKeyboard_openWith(const char* prompt, const char* initial) {
	return UIKeyboard_openEx(prompt, initial, NULL);
}

char* UIKeyboard_openEx(const char* prompt, const char* initial, const char* confirm) {
	SDL_Surface* screen = GFX_getScreen();
	if (!screen) {
		LOG_error("UIKeyboard_open: no screen (GFX_init not called?)\n");
		return NULL;
	}

	KbState st = {
		.prompt = prompt,
		.confirm = confirm && confirm[0] ? confirm : "OK",
		.at = {KB_HOME_ROW, KB_HOME_COL},
		.page = KB_PAGE_LETTERS,
		.caret_on = true,
	};
	if (initial) {
		snprintf(st.input, sizeof(st.input), "%s", initial);
		st.len = KbUtf8_boundary(st.input, (int)strlen(st.input));
		st.input[st.len] = '\0';
	}
	st.caret = st.len;
	bool dirty = true;
	uint32_t blink_at = SDL_GetTicks();

	// The keyboard takes over the whole screen, but hardware overlay layers
	// (game-list thumbnail art, marquee scroll text) composite ABOVE the
	// surface kb_draw paints — left uncleared they float over the keys.
	// Callers repaint from scratch after the keyboard closes anyway.
	GFX_clearLayers(LAYER_ALL);

	// Don't let the button press that opened the keyboard leak in.
	PAD_reset();

	while (1) {
		GFX_startFrame();
		PAD_poll();
		uint32_t now = SDL_GetTicks();
		bool edited = false;

		// B cancels. START (a tap: START + volume is the color-temp combo PWR_update services, and its release must
		// not confirm) answers the prompt from anywhere, as the confirm key does.
		if (PAD_justPressed(BTN_B)) {
			PAD_reset();
			return NULL;
		}
		if (PAD_tappedStart(now))
			return kb_confirm(&st);

		// BTN_UP/DOWN/LEFT/RIGHT are composites (BTN_DPAD_* | BTN_ANALOG_*), so the left analog stick navigates too
		// on devices that have one, with repeat handled by PAD_setAnalog in the input layer.
		if (PAD_justRepeated(BTN_X)) {
			edited = kb_backspace(&st);
		} else if (PAD_justRepeated(BTN_Y)) {
			edited = kb_insert(&st, ' ');
		} else if (PAD_justRepeated(BTN_L1)) {
			if (st.caret > 0)
				st.caret = KbUtf8_prev(st.input, st.caret), edited = true;
		} else if (PAD_justRepeated(BTN_R1)) {
			if (st.caret < st.len)
				st.caret = KbUtf8_next(st.input, st.caret, st.len), edited = true;
		} else if (st.on_field) {
			// In the field: LEFT/RIGHT move the caret, DOWN goes back to the key it came from
			if (PAD_justRepeated(BTN_LEFT)) {
				if (st.caret > 0)
					st.caret = KbUtf8_prev(st.input, st.caret), edited = true;
			} else if (PAD_justRepeated(BTN_RIGHT)) {
				if (st.caret < st.len)
					st.caret = KbUtf8_next(st.input, st.caret, st.len), edited = true;
			} else if (PAD_justPressed(BTN_DOWN)) {
				st.on_field = false;
				dirty = true;
			}
		} else {
			int dir = PAD_justRepeated(BTN_UP)		? KB_DIR_UP
					  : PAD_justRepeated(BTN_DOWN)	? KB_DIR_DOWN
					  : PAD_justRepeated(BTN_LEFT)	? KB_DIR_LEFT
					  : PAD_justRepeated(BTN_RIGHT) ? KB_DIR_RIGHT
													: -1;
			if (dir >= 0) {
				KbPos to = KbKeys_move(st.page, st.at, (KbDir)dir);
				if (to.row == KB_FIELD_ROW) {
					// a held UP stops at the top row; only a fresh press leaves for the field
					if (PAD_justPressed(BTN_UP))
						st.on_field = true, dirty = true;
				} else if (to.row != st.at.row || to.col != st.at.col) {
					st.at = to;
					dirty = true;
				}
			} else if (PAD_justPressed(BTN_A)) {
				const KbKey* key = &KbKeys_row(st.page, st.at.row)[st.at.col];
				switch (key->kind) {
				case KB_KEY_CHAR: {
					char c = st.shift && st.page == KB_PAGE_LETTERS ? (char)toupper((unsigned char)key->c) : key->c;
					edited = kb_insert(&st, c);
					st.shift = false;
					dirty = true;
					break;
				}
				case KB_KEY_SHIFT:
					st.shift = !st.shift;
					dirty = true;
					break;
				case KB_KEY_SYMBOLS:
					st.page = st.page == KB_PAGE_LETTERS ? KB_PAGE_SYMBOLS : KB_PAGE_LETTERS;
					dirty = true;
					break;
				case KB_KEY_SPACE:
					edited = kb_insert(&st, ' ');
					break;
				case KB_KEY_BACKSPACE:
					edited = kb_backspace(&st);
					break;
				case KB_KEY_DONE:
					return kb_confirm(&st);
				}
			}
		}

		// The caret shows steady while editing, then blinks
		if (edited) {
			dirty = true;
			st.caret_on = true;
			blink_at = now;
		} else if (now - blink_at >= KB_BLINK_MS) {
			st.caret_on = !st.caret_on;
			blink_at = now;
			dirty = true;
		}

		PWR_update(&dirty, NULL, NULL, NULL);

		if (dirty) {
			kb_draw(screen, &st);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
}
