#include "ui_contextmenu.h"
#include "ui_list.h"
#include "ui_accent.h"
#include "ui_draw.h"
#include "contextmenu_layout.h"
#include "api.h"
#include "defines.h"
#include "../ui_layout_profile.h"
#include <stdio.h>
#include <string.h>

static ContextMenuItem cm_items[CONTEXTMENU_MAX_ITEMS];
static bool cm_header[CONTEXTMENU_MAX_ITEMS];
static int cm_count;
static int cm_split;	// where column 2 starts; cm_count for one column
static int cm_selected; // -1 when no row is selectable
static bool cm_open;
static int cm_close_guard; // counts down frames after close to prevent reopen

void ContextMenu_open(ContextMenuItem* items, int count) {
	if (count > CONTEXTMENU_MAX_ITEMS)
		count = CONTEXTMENU_MAX_ITEMS;
	if (count < 0)
		count = 0;
	memcpy(cm_items, items, count * sizeof(ContextMenuItem));
	for (int i = 0; i < count; i++) {
		cm_header[i] = cm_items[i].header;
		if (cm_header[i])
			cm_items[i].id = -1;
	}
	cm_count = count;
	cm_split = ContextMenu_splitColumns(cm_header, count,
										UILayout_profile(UIScale_deviceIndex(UI_DEVICE_NAME)).menu_rows_one_column);
	cm_selected = ContextMenu_firstSelectable(cm_header, count);
	cm_open = true;
}

void ContextMenu_addHeader(ContextMenuItem* items, int* idx, int max, const char* label) {
	if (max > CONTEXTMENU_MAX_ITEMS)
		max = CONTEXTMENU_MAX_ITEMS;
	if (!items || !idx || *idx >= max)
		return;
	snprintf(items[*idx].label, CONTEXTMENU_MAX_TEXT, "%s", label ? label : "");
	items[*idx].id = -1;
	items[*idx].header = true;
	(*idx)++;
}

// The menu's full-screen overlay surface, kept only while the menu is open (about 3.7 MB at 1280x720).
static SDL_Surface* cm_surf = NULL;

static void closeMenu(void) {
	cm_open = false;
	cm_close_guard = 2;
	SDL_FreeSurface(cm_surf);
	cm_surf = NULL;
	GFX_clearLayers(LAYER_OVERLAY);
}

ContextMenuResult ContextMenu_handleInput(void) {
	ContextMenuResult result = {CONTEXTMENU_NONE, -1};

	// Tick close guard (once per frame via this call)
	if (cm_close_guard > 0) {
		cm_close_guard--;
		return result;
	}

	if (!cm_open)
		return result;

	// MENU closes on the RELEASE edge: the release is what re-triggers
	// PAD_tappedMenu in the game list, so it must land inside the close-guard
	// window — closing on the press meant the release arrived frames after
	// the guard expired and instantly reopened the menu (broken toggle).
	if (PAD_justPressed(BTN_B) || PAD_justReleased(BTN_MENU)) {
		result.action = CONTEXTMENU_CANCEL;
		closeMenu();
		return result;
	}

	if (cm_count == 0)
		return result;

	if (cm_selected < 0) // only headers: nothing to choose
		return result;

	if (PAD_justPressed(BTN_A)) {
		result.action = CONTEXTMENU_SELECTED;
		result.id = cm_items[cm_selected].id;
		closeMenu();
		return result;
	}

	// UP / DOWN wrap within the column (as PAD_navigateMenu in one column without headers); LEFT / RIGHT cross
	// to the other column, if any
	if (PAD_justRepeated(BTN_UP))
		cm_selected = ContextMenu_stepRow(cm_header, cm_count, cm_split, cm_selected, -1);
	else if (PAD_justRepeated(BTN_DOWN))
		cm_selected = ContextMenu_stepRow(cm_header, cm_count, cm_split, cm_selected, +1);
	else if (PAD_justRepeated(BTN_LEFT))
		cm_selected = ContextMenu_otherColumn(cm_header, cm_count, cm_split, cm_selected, -1);
	else if (PAD_justRepeated(BTN_RIGHT))
		cm_selected = ContextMenu_otherColumn(cm_header, cm_count, cm_split, cm_selected, +1);

	return result;
}

void ContextMenu_render(SDL_Surface* screen) {
	if (!cm_open || cm_count == 0)
		return;

	int sw = screen->w;
	int sh = screen->h;

	// Render onto an ARGB surface, then blit to LAYER_OVERLAY (on top of everything)
	if (!cm_surf || cm_surf->w != sw || cm_surf->h != sh) {
		SDL_FreeSurface(cm_surf);
		cm_surf = SDL_CreateRGBSurface(SDL_SWSURFACE, sw, sh, 32,
									   0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
		if (!cm_surf)
			return;
	}
	SDL_Surface* surf = cm_surf;

	// Semi-transparent backdrop
	SDL_FillRect(surf, NULL, SDL_MapRGBA(surf->format, 0, 0, 0, 178));

	// Layout calculations
	int pad = SCALE1(PADDING);
	int item_h = SCALE1(PILL_SIZE) * 3 / 4;
	int text_pad = SCALE1(BUTTON_PADDING);
	bool two = cm_split < cm_count;
	// columns: each a pill-wide strip; one column fills the panel (3/4 of the screen), two take their widest row
	int col_start[2] = {0, cm_split}, col_end[2] = {cm_split, cm_count}, col_w[2] = {0, 0};
	int panel_w;
	if (!two) {
		panel_w = sw * 3 / 4;
		col_w[0] = panel_w - pad * 2;
	} else {
		for (int c = 0; c < 2; c++) {
			for (int i = col_start[c]; i < col_end[c]; i++) {
				int w = 0;
				if (cm_header[i])
					w = UI_groupLabelWidth(cm_items[i].label);
				else
					GFX_measureText(font.small, cm_items[i].label, &w, NULL);
				if (w + text_pad * 2 > col_w[c])
					col_w[c] = w + text_pad * 2;
			}
		}
		// within the screen less its margins: both columns give up width in proportion
		int avail = sw - pad * 2 - pad * 3; // the margins, the panel's insets and the gap
		if (col_w[0] + col_w[1] > avail) {
			int total = col_w[0] + col_w[1];
			col_w[0] = col_w[0] * avail / total;
			col_w[1] = avail - col_w[0];
		}
		panel_w = pad + col_w[0] + pad + col_w[1] + pad;
	}
	// the taller column, its gaps included: half a row over each group label after a column's first row
	int col_h = 0;
	for (int c = 0; c < (two ? 2 : 1); c++) {
		int rows = col_end[c] - col_start[c];
		int gaps = ContextMenu_columnHalfRows(cm_header, col_start[c], col_end[c]) - 2 * rows;
		int h = rows * item_h + gaps * (item_h / 2);
		if (h > col_h)
			col_h = h;
	}
	int panel_h = col_h + pad * 2;
	int panel_x = (sw - panel_w) / 2;
	int panel_y = (sh - panel_h) / 2;
	int col_x[2] = {panel_x + pad, panel_x + pad + col_w[0] + pad};

	// Panel background (dark rounded rect)
	uint32_t panel_color = SDL_MapRGBA(surf->format, 30, 30, 30, 255);
	UI_fillRoundedRect(surf, panel_x, panel_y, panel_w, panel_h, SCALE1(8), panel_color);

	// Items, both columns top-aligned
	int items_y = panel_y + pad;
	for (int c = 0; c < (two ? 2 : 1); c++) {
		int y = items_y;
		for (int i = col_start[c]; i < col_end[c]; y += item_h, i++) {
			int x = col_x[c];
			if (cm_header[i] && i > col_start[c])
				y += item_h / 2; // the gap between groups
			int text_x = x + text_pad;

			// Group label: upper case, font.tiny, 50% list text colour, on the row text x; never selected
			if (cm_header[i]) {
				UI_renderGroupLabel(surf, cm_items[i].label, text_x, y, item_h, col_w[c] - text_pad * 2);
				continue;
			}

			bool selected = (i == cm_selected);

			// Selection highlight (themed rounded pill)
			if (selected) {
				// Convert the accent (mapped to screen format) to ARGB for our surface, carrying the alpha through
				uint8_t cr, cg, cb, ca;
				SDL_GetRGBA(UI_accentMapped(screen->format), screen->format, &cr, &cg, &cb, &ca);
				uint32_t pill_color = SDL_MapRGBA(surf->format, cr, cg, cb, ca);
				UI_fillRoundedRect(surf, x, y, col_w[c], item_h, item_h / 3, pill_color);
			}

			// Item text (themed colors matching list items); two columns cut a row too long for its column
			SDL_Color text_color = UI_getListTextColor(selected);
			const char* label = cm_items[i].label;
			char fitted[CONTEXTMENU_MAX_TEXT * 2];
			if (two) {
				GFX_truncateText(font.small, label, fitted, sizeof(fitted), col_w[c] - text_pad * 2, 0);
				label = fitted;
			}
			SDL_Surface* text_surf = GFX_renderText(font.small, label, text_color);
			if (text_surf) {
				SDL_SetSurfaceBlendMode(text_surf, SDL_BLENDMODE_BLEND);
				int text_y = y + (item_h - text_surf->h) / 2;
				SDL_BlitSurface(text_surf, NULL, surf, &(SDL_Rect){text_x, text_y, 0, 0});
				SDL_FreeSurface(text_surf);
			}
		}
	}

	// Clear and draw on the topmost GPU layer
	GFX_clearLayers(LAYER_OVERLAY);
	GFX_drawOnLayer(surf, 0, 0, sw, sh, 1.0f, false, LAYER_OVERLAY);
}


bool ContextMenu_isOpen(void) {
	return cm_open || cm_close_guard > 0;
}
