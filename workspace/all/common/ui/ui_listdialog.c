#include "ui_listdialog.h"
#include "ui_modal.h"
#include "ui_list.h"
#include "list_nav.h"
#include "ui_list_layout.h"
#include "ui_accent.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ui_draw.h"
#include "api.h"
#include "defines.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

void UI_listDialogInit(ListDialog* d, const char* title) {
	snprintf(d->title, sizeof(d->title), "%s", title ? title : "");
	d->count = 0;
	d->selected = 0;
	d->scroll = 0;
	free(d->items);
	d->items = NULL;
}

void UI_listDialogSetItems(ListDialog* d, const ListDialogItem* items, int count) {
	if (items == NULL || count < 0)
		count = 0;
	if (count > 0) {
		ListDialogItem* copy = realloc(d->items, (size_t)count * sizeof(ListDialogItem));
		if (copy) {
			d->items = copy;
			memcpy(d->items, items, (size_t)count * sizeof(ListDialogItem));
		} else {
			count = 0; // out of memory: no rows
		}
	}
	d->count = count;
	ListNav_clampSelection(d->count, &d->selected, &d->scroll);
}

ListDialogResult UI_listDialogHandleInput(ListDialog* d) {
	ListDialogResult result = {LISTDIALOG_NONE, -1};

	if (PAD_justPressed(BTN_B)) {
		result.action = LISTDIALOG_CANCEL;
		return result;
	}

	if (d->count == 0)
		return result;

	if (PAD_justPressed(BTN_A)) {
		result.action = LISTDIALOG_SELECTED;
		result.index = d->selected;
		return result;
	}

	PAD_navigateMenu(&d->selected, d->count);

	return result;
}

// Total width of an icon array (-1 terminated)
static int calc_icons_width(const int* icons) {
	int w = 0;
	for (int i = 0; i < LISTDIALOG_MAX_ICONS && icons[i] >= 0; i++) {
		if (w > 0)
			w += SCALE1(BUTTON_MARGIN);
		SDL_Rect r;
		GFX_assetRect(icons[i], &r);
		w += r.w;
	}
	return w;
}

// Render an icon array horizontally, returns x after last icon
static int render_icons(SDL_Surface* screen, const int* icons,
						int x, int center_y, uint32_t color) {
	for (int i = 0; i < LISTDIALOG_MAX_ICONS && icons[i] >= 0; i++) {
		if (i > 0)
			x += SCALE1(BUTTON_MARGIN);
		SDL_Rect r;
		GFX_assetRect(icons[i], &r);
		int iy = center_y - r.h / 2;
		GFX_blitAssetColor(icons[i], NULL, screen,
						   &(SDL_Rect){x, iy, 0, 0}, color);
		x += r.w;
	}
	return x;
}

// Layout: [prepend_icons] Title ... [append_icons or detail text]
static void render_item(SDL_Surface* screen, ListLayout* layout,
						ListDialogItem* item, int y, bool selected) {
	int prepend_w = calc_icons_width(item->prepend_icons);
	int prepend_gap = prepend_w > 0 ? SCALE1(BUTTON_MARGIN) : 0;

	bool has_append = (item->append_icons[0] >= 0);
	int suffix_w = 0;
	if (has_append) {
		suffix_w = calc_icons_width(item->append_icons);
	} else if (item->detail[0]) {
		GFX_measureText(font.small, item->detail, &suffix_w, NULL);
	}
	int suffix_gap = suffix_w > 0 ? SCALE1(BUTTON_MARGIN) : 0;

	int extra = prepend_w + prepend_gap + suffix_w + suffix_gap;
	char truncated[256];
	int pill_width = UI_calcListPillWidth(font.small, item->text, truncated,
										  layout->max_width, extra);

	if (selected) {
		UI_fillRoundedRect(screen, UI_listPillX(), y, pill_width,
						   layout->item_h, layout->item_h / 3, UI_accentMapped(GFX_getScreen()->format));
	}

	int text_x = UI_listPillX() + SCALE1(BUTTON_PADDING);
	int text_y = y + (layout->item_h - TTF_FontHeight(font.small)) / 2;
	int center_y_pos = y + layout->item_h / 2;
	uint32_t icon_color = selected ? UI_onAccentMapped(GFX_getScreen()->format) : THEME_COLOR4;

	if (prepend_w > 0) {
		render_icons(screen, item->prepend_icons, text_x, center_y_pos, icon_color);
		text_x += prepend_w + prepend_gap;
	}

	SDL_Color text_color = UI_getListTextColor(selected);
	int max_text_w = pill_width - SCALE1(BUTTON_PADDING * 2) - extra;
	SDL_Surface* text_surf = GFX_renderText(font.small, truncated, text_color);
	if (text_surf) {
		SDL_Rect src = {0, 0, text_surf->w > max_text_w ? max_text_w : text_surf->w, text_surf->h};
		SDL_BlitSurface(text_surf, &src, screen,
						&(SDL_Rect){text_x, text_y, 0, 0});
		SDL_FreeSurface(text_surf);
	}

	int right_x = UI_listPillX() + pill_width - SCALE1(BUTTON_PADDING) - suffix_w;

	if (has_append) {
		render_icons(screen, item->append_icons, right_x, center_y_pos, icon_color);
	} else if (item->detail[0]) {
		SDL_Color detail_color = selected ? UI_getListTextColor(true) : COLOR_GRAY;
		SDL_Surface* detail_surf = GFX_renderText(font.small, item->detail, detail_color);
		if (detail_surf) {
			int dy = center_y_pos - detail_surf->h / 2;
			SDL_BlitSurface(detail_surf, NULL, screen,
							&(SDL_Rect){right_x, dy, 0, 0});
			SDL_FreeSurface(detail_surf);
		}
	}
}

void UI_listDialogRender(ListDialog* d, SDL_Surface* screen) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	SDL_FillRect(screen, NULL, SDL_MapRGB(screen->format, 0, 0, 0));

	UI_renderMenuBar(screen, d->title);

	if (d->count == 0) {
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		return;
	}

	// compact rows (3/4 pill) in the standard block (its half-row strips as margins), centred under the title
	ListLayout layout = UI_calcListLayoutEx(screen, -1, -1, SCALE1(PILL_SIZE) * 3 / 4, 0);

	// in view, a row clear of the scroll fades
	d->scroll = UI_scrollKeepClear(d->selected, d->scroll, layout.items_per_page, d->count);

	int end = d->scroll + layout.items_per_page;
	if (end > d->count)
		end = d->count;

	for (int i = d->scroll; i < end; i++) {
		bool selected = (i == d->selected);
		int y = layout.list_y + (i - d->scroll) * layout.item_h;
		ListDialogItem* item = &d->items[i];

		render_item(screen, &layout, item, y, selected);
	}

	UI_renderScrollIndicatorsAt(screen, &layout, d->scroll, layout.items_per_page, d->count);
	UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "SELECT", NULL});
}

void UI_listDialogQuit(ListDialog* d) {
	free(d->items);
	d->items = NULL;
	d->count = 0;
	d->selected = 0;
	d->scroll = 0;
	d->title[0] = '\0';
}

static void listDialogModal_render(SDL_Surface* screen, void* vctx) {
	UI_listDialogRender(vctx, screen);
}

static int listDialogModal_handle(void* vctx) {
	ListDialog* d = vctx;
	int before = d->selected;
	ListDialogResult r = UI_listDialogHandleInput(d);
	if (r.action == LISTDIALOG_SELECTED)
		return r.index + 1;
	if (r.action == LISTDIALOG_CANCEL)
		return 0;
	return d->selected != before ? UI_MODAL_DIRTY : UI_MODAL_CONTINUE;
}

int UI_listDialogModal(SDL_Surface* screen, const char* title, const ListDialogItem* items, int count,
					   const volatile bool* quit_flag, bool clear_layers, bool reset_pad) {
	ListDialog d = {0};
	UI_listDialogInit(&d, title);
	UI_listDialogSetItems(&d, items, count);
	UI_ModalOpts opts = {
		.screen = screen,
		.render = listDialogModal_render,
		.handle = listDialogModal_handle,
		.ctx = &d,
		.quit_flag = quit_flag,
		.clear_layers = clear_layers,
		.reset_pad = reset_pad,
	};
	int r = UI_modalLoop(&opts);
	UI_listDialogQuit(&d);
	return r > 0 ? r - 1 : -1;
}
