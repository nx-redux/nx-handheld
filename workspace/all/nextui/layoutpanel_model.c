#include "layoutpanel_model.h"
#include <stddef.h>

// The words are Settings > Layouts' (settings.c), in its order.
static const int home_styles[] = {HOME_STYLE_LIST, HOME_STYLE_GRID, HOME_STYLE_CAROUSEL, HOME_STYLE_MINIMAL};
static const int tab_styles[] = {MENU_STYLE_LIST, MENU_STYLE_GRID, MENU_STYLE_CAROUSEL, MENU_STYLE_MINIMAL};
static const char* const four_labels[] = {"List", "Grid", "Carousel", "Minimal"};
static const int game_styles[] = {MENU_STYLE_LIST, MENU_STYLE_GRID, MENU_STYLE_CAROUSEL, MENU_STYLE_BACKDROP,
								  MENU_STYLE_MINIMAL};
static const char* const game_style_labels[] = {"List", "Grid", "Carousel", "Backdrop", "Minimal"};
static const int orient_values[] = {MENU_ORIENT_HORIZONTAL, MENU_ORIENT_VERTICAL};
static const char* const orient_labels[] = {"Horizontal", "Vertical"};
static const int orient3_values[] = {MENU_ORIENT3_HORIZONTAL, MENU_ORIENT3_VLEFT, MENU_ORIENT3_VRIGHT};
static const char* const orient3_labels[] = {"Horizontal", "Vertical left", "Vertical right"};
static const int list_art_values[] = {GAME_LIST_ART_SCREENSHOT, GAME_LIST_ART_MIX, GAME_LIST_ART_BOXART3D,
									  GAME_LIST_ART_BOXART2D, GAME_LIST_ART_WHEEL, GAME_LIST_ART_NONE};
static const char* const list_art_labels[] = {"Screenshot", "Mix", "3D box art", "2D box art", "Wheel", "None"};
static const int backdrop_art_values[] = {BACKDROP_ART_BOXART3D, BACKDROP_ART_BOXART2D, BACKDROP_ART_WHEEL};
static const char* const backdrop_art_labels[] = {"3D box art", "2D box art", "Wheel"};

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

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
			return copyOut(home_styles, four_labels, COUNT(home_styles), values_out, labels_out);
		if (games)
			return copyOut(game_styles, game_style_labels, COUNT(game_styles), values_out, labels_out);
		return copyOut(tab_styles, four_labels, COUNT(tab_styles), values_out, labels_out);
	case LP_ROW_ORIENT:
		if (games)
			return copyOut(orient3_values, orient3_labels, COUNT(orient3_values), values_out, labels_out);
		return copyOut(orient_values, orient_labels, COUNT(orient_values), values_out, labels_out);
	case LP_ROW_LIST_ART:
		return copyOut(list_art_values, list_art_labels, COUNT(list_art_values), values_out, labels_out);
	case LP_ROW_BACKDROP_ART:
		return copyOut(backdrop_art_values, backdrop_art_labels, COUNT(backdrop_art_values), values_out, labels_out);
	}
	return 0;
}

int LayoutPanel_layouts(LPPage page, int* styles_out) {
	return LayoutPanel_values(page, LP_ROW_LAYOUT, styles_out, NULL);
}

int LayoutPanel_rows(LPPage page, int style, LPRow* rows_out) {
	int n = 0;
	rows_out[n++] = LP_ROW_LAYOUT;
	if (page == LP_PAGE_HOME) // Home's layouts have no options here
		return n;
	if (page == LP_PAGE_GAMELISTS) {
		if (style == MENU_STYLE_CAROUSEL || style == MENU_STYLE_BACKDROP)
			rows_out[n++] = LP_ROW_ORIENT;
		if (style == MENU_STYLE_LIST)
			rows_out[n++] = LP_ROW_LIST_ART;
		if (style == MENU_STYLE_BACKDROP)
			rows_out[n++] = LP_ROW_BACKDROP_ART;
		return n;
	}
	if (style == MENU_STYLE_CAROUSEL) // a tab's Carousel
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
		return "List art";
	case LP_ROW_BACKDROP_ART:
		return "Backdrop art";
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
