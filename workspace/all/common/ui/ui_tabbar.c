#include "ui_tabbar.h"
#include "ui_accent.h"
#include "ui_menubar.h"
#include "api.h"
#include "defines.h"

int UI_renderTabBar(SDL_Surface* screen, const ListLayout* layout, const char* const* labels, int tab_count,
					int active_tab) {
	if (tab_count > UI_TABBAR_MAX_TABS)
		tab_count = UI_TABBAR_MAX_TABS;
	// just under the page title (6 dp below its text), not at the list's own top, which leaves a wide gap at any UI
	// scale; the list's rows then start right under it (ListView.list_anchor_top)
	int y = UI_pageTitleBandTop() + NX_DP(6);
	if (y > layout->list_y)
		y = layout->list_y;
	int strip_h = (layout->item_h * 3) / 4;
	int inset = SCALE1(3);
	int x = UI_listPillX(); // a pill's edge: the first tab's word sits on the side margin

	// Pass 1: every segment's cell width, so the strip (drawn before any segment) is as wide as their sum.
	// UI_calcListPillWidth's truncated-text buffer is UI_LIST_TRUNC_SIZE bytes however short the label.
	int cell_w[UI_TABBAR_MAX_TABS];
	char cell_text[UI_TABBAR_MAX_TABS][UI_LIST_TRUNC_SIZE];
	int total_w = 0;
	for (int t = 0; t < tab_count; t++) {
		cell_w[t] = UI_calcListPillWidth(font.small, labels[t], cell_text[t], layout->max_width, 0);
		total_w += cell_w[t];
	}

	UI_renderRoundedRectBg(screen, x, y, total_w, strip_h, THEME_COLOR2);

	int cx = x;
	for (int t = 0; t < tab_count; t++) {
		bool selected = (t == active_tab);
		if (selected) {
			UI_renderRoundedRectBg(screen, cx + inset, y + inset, cell_w[t] - inset * 2, strip_h - inset * 2,
								   UI_accentMapped(screen->format));
		}

		// The inactive label is COLOR_GRAY, not UI_getListTextColor(false): the ordinary list-row colour reads as
		// bright as the active one.
		SDL_Color color = selected ? UI_getListTextColor(true) : COLOR_GRAY;
		SDL_Surface* surf = GFX_renderText(font.small, cell_text[t], color);
		if (surf) {
			int tx = cx + (cell_w[t] - surf->w) / 2;
			int ty = y + (strip_h - surf->h) / 2;
			SDL_BlitSurface(surf, NULL, screen, &(SDL_Rect){tx, ty, 0, 0});
			SDL_FreeSurface(surf);
		}
		cx += cell_w[t];
	}

	return y + strip_h;
}
