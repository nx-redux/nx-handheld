#include "layoutpanel_model.h"
#include <stddef.h>

#include "layouts_words.h" // Settings > Layouts' values and words, in its order

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

// the callers' buffers hold every table
_Static_assert(COUNT(home_style_values) <= LP_MAX_CELLS && COUNT(game_list_style_values) <= LP_MAX_CELLS &&
				   COUNT(menu_style_values) <= LP_MAX_CELLS,
			   "LP_MAX_CELLS");
_Static_assert(COUNT(orient3_values) <= LP_MAX_VALUES && COUNT(orient_values) <= LP_MAX_VALUES &&
				   COUNT(list_art_values) <= LP_MAX_VALUES && COUNT(car_art_values) <= LP_MAX_VALUES &&
				   COUNT(backdrop_values) <= LP_MAX_VALUES && COUNT(home_art_values) <= LP_MAX_VALUES,
			   "LP_MAX_VALUES");

static int copyOut(const int* v, const char* const* l, int n, int* values_out, const char** labels_out) {
	for (int i = 0; i < n; i++) {
		if (values_out)
			values_out[i] = v[i];
		if (labels_out)
			labels_out[i] = l[i];
	}
	return n;
}

int LayoutPanel_values(LPPage page, LPRow row, int* values_out, const char** labels_out) {
	bool games = page == LP_PAGE_GAMELISTS;
	switch (row) {
	case LP_ROW_LAYOUT:
		if (page == LP_PAGE_HOME)
			return copyOut(home_style_values, home_style_labels, COUNT(home_style_values), values_out, labels_out);
		if (games)
			return copyOut(game_list_style_values, game_list_style_labels, COUNT(game_list_style_values), values_out, labels_out);
		return copyOut(menu_style_values, menu_style_labels, COUNT(menu_style_values), values_out, labels_out);
	case LP_ROW_ORIENT: // the game lists' and Home's Carousel stand on end at either side
		if (games || page == LP_PAGE_HOME)
			return copyOut(orient3_values, orient3_labels, COUNT(orient3_values), values_out, labels_out);
		return copyOut(orient_values, orient_labels, COUNT(orient_values), values_out, labels_out);
	case LP_ROW_LIST_ART:
	case LP_ROW_HOME_LIST_ART:
		return copyOut(list_art_values, list_art_labels, COUNT(list_art_values), values_out, labels_out);
	case LP_ROW_CAR_ART:
	case LP_ROW_HOME_CAR_ART:
		return copyOut(car_art_values, car_art_labels, COUNT(car_art_values), values_out, labels_out);
	case LP_ROW_BACKDROP:
	case LP_ROW_HOME_BACKDROP:
		return copyOut(backdrop_values, backdrop_labels, COUNT(backdrop_values), values_out, labels_out);
	case LP_ROW_HOME_ART:
	case LP_ROW_GRID_ART:
		return copyOut(home_art_values, home_art_labels, COUNT(home_art_values), values_out, labels_out);
	}
	return 0;
}

int LayoutPanel_layouts(LPPage page, int* styles_out) {
	return LayoutPanel_values(page, LP_ROW_LAYOUT, styles_out, NULL);
}

bool LayoutPanel_hasOrient(LPPage page) {
	return page != LP_PAGE_COLLECTIONS && page != LP_PAGE_TOOLS;
}

int LayoutPanel_rows(LPPage page, int style, LPRow* rows_out) {
	int n = 0;
	rows_out[n++] = LP_ROW_LAYOUT;
	if (page == LP_PAGE_HOME) { // Minimal has no option here
		if (style == HOME_STYLE_GRID)
			rows_out[n++] = LP_ROW_HOME_ART;
		if (style == HOME_STYLE_LIST)
			rows_out[n++] = LP_ROW_HOME_LIST_ART;
		if (style == HOME_STYLE_CAROUSEL) {
			rows_out[n++] = LP_ROW_ORIENT;
			rows_out[n++] = LP_ROW_HOME_CAR_ART;
			rows_out[n++] = LP_ROW_HOME_BACKDROP;
		}
		return n;
	}
	if (page == LP_PAGE_GAMELISTS) {
		if (style == MENU_STYLE_CAROUSEL) {
			rows_out[n++] = LP_ROW_ORIENT;
			rows_out[n++] = LP_ROW_CAR_ART;
			rows_out[n++] = LP_ROW_BACKDROP;
		}
		if (style == MENU_STYLE_LIST)
			rows_out[n++] = LP_ROW_LIST_ART;
		if (style == MENU_STYLE_GRID)
			rows_out[n++] = LP_ROW_GRID_ART;
		return n;
	}
	if (style == MENU_STYLE_CAROUSEL && LayoutPanel_hasOrient(page)) // a tab's Carousel
		rows_out[n++] = LP_ROW_ORIENT;
	return n;
}

int LayoutPanel_step(int value, int count, int dir) {
	if (count <= 0)
		return 0;
	if (value < 0 || value >= count)
		value = 0;
	return ((value + dir) % count + count) % count;
}

int LayoutPanel_indexOf(LPPage page, LPRow row, int value) {
	int v[LP_MAX_VALUES];
	int n = LayoutPanel_values(page, row, v, NULL);
	for (int i = 0; i < n; i++)
		if (v[i] == value)
			return i;
	return 0;
}

const char* LayoutPanel_rowLabel(LPRow row) {
	switch (row) {
	case LP_ROW_LAYOUT:
		return "Layout";
	case LP_ROW_ORIENT:
		return "Orientation";
	case LP_ROW_LIST_ART:
	case LP_ROW_HOME_LIST_ART:
		return "List art";
	case LP_ROW_CAR_ART:
	case LP_ROW_HOME_CAR_ART:
	case LP_ROW_HOME_ART:
	case LP_ROW_GRID_ART:
		return "Art type";
	case LP_ROW_BACKDROP:
	case LP_ROW_HOME_BACKDROP:
		return "Backdrop";
	}
	return "";
}

int LayoutPanel_glyphStyle(LPPage page, int style) {
	if (page != LP_PAGE_HOME)
		return style;
	switch (style) {
	case HOME_STYLE_LIST:
		return MENU_STYLE_LIST;
	case HOME_STYLE_GRID:
		return MENU_STYLE_GRID;
	case HOME_STYLE_CAROUSEL:
		return MENU_STYLE_CAROUSEL;
	default:
		return MENU_STYLE_MINIMAL;
	}
}
