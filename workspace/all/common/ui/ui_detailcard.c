#include "ui_detailcard.h"

#include <stdio.h>
#include <string.h>

#include "api.h"
#include "defines.h"
#include "ui_buttonhintbar.h"
#include "ui_font.h"
#include "ui_list.h"
#include "ui_list_layout.h"
#include "ui_menubar.h"

// ---- Status header ----

// One line at x, y in the font just fetched (UIFont pointers are only valid until the next UIFont_get). Returns the
// line's height.
static int header_line(SDL_Surface* screen, TTF_Font* f, const char* text, SDL_Color color, int x, int y) {
	if (!f)
		return 0;
	if (text && text[0]) {
		SDL_Surface* s = GFX_renderText(f, text, color);
		if (s) {
			SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){x, y});
			SDL_FreeSurface(s);
		}
	}
	return TTF_FontHeight(f);
}

int UI_renderStatusHeader(SDL_Surface* screen, const char* headline, const UIHeaderLine* lines, int count) {
	int x = UI_listTextX();
	int y = UI_menuBarHeight() + NX_DP(8);
	y += header_line(screen, UI_textRole(UI_TEXT_HEADLINE, true), headline, COLOR_WHITE, x, y);
	for (int i = 0; i < count; i++) {
		y += NX_DP(2);
		y += header_line(screen, UI_textRole(UI_TEXT_SECONDARY, false), lines[i].text, lines[i].color, x, y);
	}
	return y;
}

// ---- Detail page ----

#define HEADING_LINES 2

// Wrap text into at most max_lines lines (the last one ellipsized) in buf; lines[] points into buf. Returns the
// line count (0 for empty text).
static int wrap_lines(TTF_Font* f, const char* text, int max_w, int max_lines, char* buf, size_t n, char** lines) {
	if (!f || !text || !text[0])
		return 0;
	snprintf(buf, n, "%s", text);
	GFX_wrapText(f, buf, max_w, max_lines);
	int count = 0;
	char* cur = buf;
	while (cur && count < max_lines) {
		lines[count++] = cur;
		char* nl = strchr(cur, '\n');
		if (nl) {
			*nl = '\0';
			cur = nl + 1;
		} else {
			cur = NULL;
		}
	}
	return count;
}

// Draw a line centred on the screen in a line box of box px (the glyphs centred in it). Returns the y under the box.
static int centred_line(SDL_Surface* screen, TTF_Font* f, const char* text, int box, SDL_Color color, int y) {
	SDL_Surface* s = f && text ? GFX_renderText(f, text, color) : NULL;
	if (s) {
		SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){(screen->w - s->w) / 2, y + (box - TTF_FontHeight(f)) / 2});
		SDL_FreeSurface(s);
	}
	return y + box;
}

void UI_renderDetailCard(SDL_Surface* screen, const UIDetailCard* card, int* offset) {
	// the band: the title's letters to the hint icons, 16 dp in; scroll fades over its top and bottom
	int strip = NX_DP(16);
	int band_top = UI_pageTitleBandTop() + strip;
	int band_h = UI_buttonHintIconTop(screen->h) - strip - band_top;
	int text_w = screen->w - 2 * NX_DP(24);

	// line boxes are 1.2 x the text's size (each role's font fetched where it's measured; UIFont pointers stay valid
	// while only these two sizes are in use)
	int head_box = (int)(UI_textRolePx(UI_TEXT_HEADLINE) * 1.2f + 0.5f);
	int sec_box = (int)(UI_textRolePx(UI_TEXT_SECONDARY) * 1.2f + 0.5f);
	char head_buf[256], body_buf[512];
	char* head[HEADING_LINES];
	char* body[UI_DETAIL_BODY_LINES];
	int n_head = wrap_lines(UI_textRole(UI_TEXT_HEADLINE, true), card->heading, text_w, HEADING_LINES, head_buf,
							sizeof(head_buf), head);
	int n_body = wrap_lines(UI_textRole(UI_TEXT_SECONDARY, false), card->body, text_w, UI_DETAIL_BODY_LINES, body_buf,
							sizeof(body_buf), body);

	int text_h = (card->picture ? NX_DP(10) : 0) + n_head * head_box;
	if (n_body)
		text_h += NX_DP(4) + n_body * sec_box;
	if (card->info_count)
		text_h += NX_DP(8) + card->info_count * sec_box;

	int pic_size = card->picture ? UI_detailBadgeSize(band_h, text_h, NX_DP(40), NX_DP(96)) : 0;
	int total_h = pic_size + text_h;
	int max_offset = total_h > band_h ? total_h - band_h : 0;
	if (*offset > max_offset)
		*offset = max_offset;
	if (*offset < 0)
		*offset = 0;
	int y = total_h <= band_h ? band_top + (band_h - total_h) / 2 : band_top - *offset;

	SDL_Rect old_clip;
	SDL_GetClipRect(screen, &old_clip);
	SDL_SetClipRect(screen, &(SDL_Rect){0, band_top, screen->w, band_h});

	if (card->picture) {
		SDL_Surface* pic = card->picture(card->ctx, pic_size);
		if (pic)
			SDL_BlitSurface(pic, NULL, screen, &(SDL_Rect){(screen->w - pic_size) / 2, y});
		y += pic_size + NX_DP(10);
	}
	TTF_Font* f = UI_textRole(UI_TEXT_HEADLINE, true);
	for (int i = 0; i < n_head; i++)
		y = centred_line(screen, f, head[i], head_box, COLOR_WHITE, y);
	f = UI_textRole(UI_TEXT_SECONDARY, false);
	if (n_body)
		y += NX_DP(4);
	for (int i = 0; i < n_body; i++)
		y = centred_line(screen, f, body[i], sec_box, COLOR_WHITE, y);
	y += NX_DP(8);
	for (int i = 0; i < card->info_count; i++)
		y = centred_line(screen, f, card->info[i], sec_box, COLOR_GRAY, y);

	SDL_SetClipRect(screen, &old_clip);
	if (max_offset > 0)
		UI_renderScrollFades(screen, 0, band_top, screen->w, band_h, *offset > 0, *offset < max_offset);
}

// Its own loop rather than UI_modalLoop: the page has a menu bar, whose volume and brightness indicators need the
// PWR_update setting state kept between frames to stay up after the press.
int UI_runTextDetailModal(SDL_Surface* screen, const UITextDetailOpts* o) {
	int i = o->start;
	int offset = 0;
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;
	char* hints_one[] = {"B", "BACK", NULL};
	char* hints_many[] = {"LEFT/RIGHT", "PREV/NEXT", "B", "BACK", NULL};
	while (!(o->quit_flag && *o->quit_flag)) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justPressed(BTN_B))
			break;
		if (PAD_justPressed(BTN_LEFT) || PAD_justRepeated(BTN_LEFT)) {
			i = (i - 1 + o->count) % o->count;
			offset = 0;
			dirty = true;
		} else if (PAD_justPressed(BTN_RIGHT) || PAD_justRepeated(BTN_RIGHT)) {
			i = (i + 1) % o->count;
			offset = 0;
			dirty = true;
		} else if (PAD_justRepeated(BTN_UP) && offset > 0) {
			offset -= UI_textRolePx(UI_TEXT_SECONDARY); // clamped by the draw
			dirty = true;
		} else if (PAD_justRepeated(BTN_DOWN)) {
			offset += UI_textRolePx(UI_TEXT_SECONDARY);
			dirty = true;
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			UIDetailCard card = {0};
			o->fill(o->ctx, i, &card);
			GFX_clear(screen);
			UI_renderMenuBarAt(screen, o->title, o->suffix, NULL, -1, true, false);
			UI_renderDetailCard(screen, &card, &offset);
			UI_renderButtonHintBar(screen, o->count > 1 ? hints_many : hints_one);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_sync();
		}
	}
	PAD_poll();
	PAD_reset();
	return i;
}
