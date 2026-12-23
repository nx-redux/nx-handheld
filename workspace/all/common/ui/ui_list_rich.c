#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_list_rich.h"
#include "ui_list.h"
#include "api.h"
#include "defines.h"
#include "ui_draw.h"
#include "ui_list_layout.h"
#include "ui_text_sizes.h"
#include "ui_font.h"
#include "ui_accent.h"

// The selection pill's fill (ui_list.c's accentPill): the accent, screen-mapped.
static uint32_t accentPill(void) {
	return UI_accentMapped(GFX_getScreen()->format);
}

ListItemBadgedPos UI_renderListItemPillBadged(
	SDL_Surface* screen, ListLayout* layout,
	TTF_Font* title_font, TTF_Font* subtitle_font, TTF_Font* badge_font,
	const char* text, const char* subtitle, char* truncated,
	int y, bool selected, int badge_width, int extra_subtitle_width) {
	ListItemBadgedPos pos;
	// layout->item_h when the caller laid the rows out taller than a pill (fitted to whole rows,
	// UI_listFitRowHeight); 1.5 x the pill otherwise
	int item_h = layout->item_h > SCALE1(PILL_SIZE) ? layout->item_h : SCALE1(PILL_SIZE) * 3 / 2;

	// Badge area: badge content + BUTTON_PADDING on each side
	int badge_area_w = badge_width > 0 ? badge_width + SCALE1(BUTTON_PADDING * 2) : 0;

	// Calculate title pill width (reduced max to leave room for badge area)
	int title_max_width = layout->max_width - badge_area_w;
	pos.pill_width = UI_calcListPillWidth(title_font, text, truncated, title_max_width, 0);

	if (subtitle && subtitle[0]) {
		int sub_w;
		GFX_measureText(subtitle_font, subtitle, &sub_w, NULL);
		sub_w += extra_subtitle_width;
		int sub_pill_w = MIN(title_max_width, sub_w + SCALE1(BUTTON_PADDING * 2));
		if (sub_pill_w > pos.pill_width)
			pos.pill_width = sub_pill_w;
	}

	if (selected) {
		int px = UI_listPillX();

		if (badge_area_w > 0) {
			// Layer 1: THEME_COLOR2 outer capsule covering title + badge area
			int total_w = pos.pill_width + badge_area_w;
			UI_fillRoundedRect(screen, px, y, total_w, item_h, item_h / 3, THEME_COLOR2);
		}

		// Layer 2 (or only layer): the accent inner capsule for title area
		UI_fillRoundedRect(screen, px, y, pos.pill_width, item_h, item_h / 3, accentPill());
	}

	int text_start_x = UI_listPillX() + SCALE1(BUTTON_PADDING);
	int title_h = TTF_FontHeight(title_font);
	int sub_h = TTF_FontHeight(subtitle_font);
	int total_text_h = title_h + sub_h;
	int top_gap = (item_h - total_text_h) / 2;

	pos.text_x = text_start_x;
	pos.text_y = y + top_gap;

	pos.subtitle_x = text_start_x;
	pos.subtitle_y = y + top_gap + title_h;

	pos.badge_x = UI_listPillX() + pos.pill_width + SCALE1(BUTTON_PADDING);
	pos.badge_y = y + (item_h - TTF_FontHeight(badge_font)) / 2;

	// Account for right-side capsule radius reducing usable text width
	int r = item_h / 2;
	pos.text_max_width = pos.pill_width - SCALE1(BUTTON_PADDING) - r / 2;

	pos.total_width = pos.pill_width + badge_area_w;

	return pos;
}

ListItemRichPos UI_renderListItemPillRich(SDL_Surface* screen, ListLayout* layout,
										  const char* title, const char* subtitle,
										  char* truncated,
										  int y, bool selected, bool has_image,
										  int extra_subtitle_width) {
	ListItemRichPos pos;

	// layout->item_h when the caller laid the rows out taller than a pill (fitted to whole rows,
	// UI_listFitRowHeight); 1.5 x the pill otherwise
	int item_h = layout->item_h > SCALE1(PILL_SIZE) ? layout->item_h : SCALE1(PILL_SIZE) * 3 / 2;
	int img_padding = SCALE1(4);

	// With an image (rich rows): the thumbnail's left edge on the side margin (nx_edge.h NX_EDGE_DP,
	// the title's x) and the capsule 4 dp left of it; without one the pill keeps the list's pill edge.
	int capsule_x = UI_listPillX();
	int image_area_w;
	if (has_image) {
		pos.image_size = item_h - img_padding * 2;
		pos.image_x = UI_listTextX();
		capsule_x = pos.image_x - NX_DP(4);
		if (capsule_x < 0)
			capsule_x = 0;
		image_area_w = (pos.image_x - capsule_x) + pos.image_size + SCALE1(BUTTON_PADDING);
		pos.image_y = y + img_padding;
	} else {
		pos.image_size = 0;
		image_area_w = SCALE1(BUTTON_PADDING);
		pos.image_x = 0;
		pos.image_y = 0;
	}
	// the capsule still ends where the list's pill does
	int max_w = layout->max_width - (capsule_x - UI_listPillX());

	pos.pill_width = UI_calcListPillWidth(font.medium, title, truncated, max_w, image_area_w);
	if (subtitle && subtitle[0]) {
		int sub_w;
		GFX_measureText(font.small, subtitle, &sub_w, NULL);
		int sub_pill_w = MIN(max_w, image_area_w + sub_w + extra_subtitle_width + SCALE1(BUTTON_PADDING * 2));
		if (sub_pill_w > pos.pill_width)
			pos.pill_width = sub_pill_w;
	}

	if (selected) {
		UI_fillRoundedRect(screen, capsule_x, y, pos.pill_width, item_h,
						   item_h / 3, accentPill());
	}

	int text_start_x = capsule_x + image_area_w;
	int medium_h = TTF_FontHeight(font.medium);
	int small_h = TTF_FontHeight(font.small);
	int total_text_h = medium_h + small_h;
	int top_gap = (item_h - total_text_h) / 2;

	pos.title_x = text_start_x;
	pos.title_y = y + top_gap;

	pos.subtitle_x = text_start_x;
	pos.subtitle_y = y + top_gap + medium_h;

	pos.text_max_width = pos.pill_width - image_area_w - SCALE1(BUTTON_PADDING);

	return pos;
}

// ============================================
int UI_richRowImageSize(int row_h) {
	int s = row_h - 2 * NX_DP(4);
	return s > 0 ? s : 0;
}

RichRowPos UI_renderRichRow(SDL_Surface* screen, const ListLayout* layout, const char* title,
							const char* second, int y, bool selected) {
	RichRowPos pos;
	int row_h = layout->item_h;
	int pad = NX_DP(4);
	UIRichRowText t = UI_richRowText(row_h, SCALE1(FONT_LARGE));

	pos.image_x = UI_listTextX();
	pos.capsule_x = pos.image_x - pad;
	if (pos.capsule_x < 0)
		pos.capsule_x = 0;
	pos.image_y = y + pad;
	pos.image_size = UI_richRowImageSize(row_h);
	pos.text_x = pos.image_x + pos.image_size + NX_DP(NX_RICH_LIST_GAP_DP);

	pos.title_px = t.title_px;
	pos.second_px = t.second_px;
	// each font is fetched, measured and dropped before the next UIFont_getPx (a pointer is only valid until then)
	int content_w = 0;
	TTF_Font* f = UIFont_getPx(t.title_px, false);
	pos.title_y = y + t.title_top + (t.title_box - (f ? TTF_FontHeight(f) : t.title_box)) / 2;
	if (f && title && title[0])
		GFX_measureText(f, title, &content_w, NULL);
	f = UIFont_getPx(t.second_px, false);
	pos.second_y = y + t.second_top + (t.second_box - (f ? TTF_FontHeight(f) : t.second_box)) / 2;
	if (f && second && second[0]) {
		int w = 0;
		GFX_measureText(f, second, &w, NULL);
		if (w > content_w)
			content_w = w;
	}

	// the capsule hugs the longer line, its text ending half a row before the right end
	int max_w = screen->w - UI_listEdgeInset() - pos.capsule_x;
	pos.capsule_w = (pos.text_x - pos.capsule_x) + content_w + row_h / 2;
	if (pos.capsule_w > max_w)
		pos.capsule_w = max_w;
	pos.text_max_width = pos.capsule_x + pos.capsule_w - row_h / 2 - pos.text_x;
	if (pos.text_max_width < 0)
		pos.text_max_width = 0;

	if (selected)
		UI_fillRoundedRect(screen, pos.capsule_x, y, pos.capsule_w, row_h, row_h / 2, accentPill());
	return pos;
}
