// The in-menu Layout panel's cells and rows (nextui/layoutpanel_model.c).
#include "../../nextui/layoutpanel_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void ints_are(const int* got, int n, const int* want, int wn, const char* what) {
	bool ok = n == wn;
	for (int i = 0; ok && i < n; i++)
		ok = got[i] == want[i];
	if (!ok) {
		printf("%s: got %d:", what, n);
		for (int i = 0; i < n; i++)
			printf(" %d", got[i]);
		printf("\n");
		assert(0);
	}
}

static void rows_are(LPPage page, int style, const LPRow* want, int wn, const char* what) {
	LPRow rows[LP_MAX_ROWS];
	int n = LayoutPanel_rows(page, style, rows);
	int got[LP_MAX_ROWS], w[LP_MAX_ROWS];
	for (int i = 0; i < n; i++)
		got[i] = rows[i];
	for (int i = 0; i < wn; i++)
		w[i] = want[i];
	ints_are(got, n, w, wn, what);
}

static void test_cells(void) {
	int s[LP_MAX_CELLS];
	int n = LayoutPanel_layouts(LP_PAGE_GAMELISTS, s);
	ints_are(s, n, (int[]){MENU_STYLE_LIST, MENU_STYLE_GRID, MENU_STYLE_CAROUSEL, MENU_STYLE_MINIMAL}, 4,
			 "game lists' cells");
	n = LayoutPanel_layouts(LP_PAGE_HOME, s);
	ints_are(s, n, (int[]){HOME_STYLE_LIST, HOME_STYLE_GRID, HOME_STYLE_CAROUSEL, HOME_STYLE_MINIMAL}, 4, "Home's cells");
	LPPage tabs[] = {LP_PAGE_CONSOLES, LP_PAGE_COLLECTIONS, LP_PAGE_TOOLS};
	for (int i = 0; i < 3; i++) {
		n = LayoutPanel_layouts(tabs[i], s);
		ints_are(s, n, (int[]){MENU_STYLE_LIST, MENU_STYLE_GRID, MENU_STYLE_CAROUSEL, MENU_STYLE_MINIMAL}, 4,
				 "a tab's cells");
	}
}

static void test_rows(void) {
	rows_are(LP_PAGE_GAMELISTS, MENU_STYLE_CAROUSEL, (LPRow[]){LP_ROW_LAYOUT, LP_ROW_ORIENT, LP_ROW_CAR_ART, LP_ROW_BACKDROP},
			 4, "game lists Carousel");
	rows_are(LP_PAGE_GAMELISTS, MENU_STYLE_LIST, (LPRow[]){LP_ROW_LAYOUT, LP_ROW_LIST_ART}, 2, "game lists List");
	rows_are(LP_PAGE_GAMELISTS, MENU_STYLE_GRID, (LPRow[]){LP_ROW_LAYOUT, LP_ROW_GRID_ART}, 2, "game lists Grid");
	rows_are(LP_PAGE_GAMELISTS, MENU_STYLE_MINIMAL, (LPRow[]){LP_ROW_LAYOUT}, 1, "game lists Minimal");
	rows_are(LP_PAGE_CONSOLES, MENU_STYLE_CAROUSEL, (LPRow[]){LP_ROW_LAYOUT, LP_ROW_ORIENT}, 2, "Consoles Carousel");
	rows_are(LP_PAGE_TOOLS, MENU_STYLE_CAROUSEL, (LPRow[]){LP_ROW_LAYOUT}, 1, "Tools Carousel (never turns)");
	rows_are(LP_PAGE_COLLECTIONS, MENU_STYLE_CAROUSEL, (LPRow[]){LP_ROW_LAYOUT}, 1, "Collections Carousel (never turns)");
	rows_are(LP_PAGE_COLLECTIONS, MENU_STYLE_LIST, (LPRow[]){LP_ROW_LAYOUT}, 1, "Collections List (no List art)");
	rows_are(LP_PAGE_CONSOLES, MENU_STYLE_GRID, (LPRow[]){LP_ROW_LAYOUT}, 1, "Consoles Grid");
	rows_are(LP_PAGE_COLLECTIONS, MENU_STYLE_GRID, (LPRow[]){LP_ROW_LAYOUT}, 1, "Collections Grid");
	rows_are(LP_PAGE_TOOLS, MENU_STYLE_GRID, (LPRow[]){LP_ROW_LAYOUT}, 1, "Tools Grid");
	rows_are(LP_PAGE_HOME, HOME_STYLE_GRID, (LPRow[]){LP_ROW_LAYOUT, LP_ROW_HOME_ART}, 2, "Home Grid");
	rows_are(LP_PAGE_HOME, HOME_STYLE_LIST, (LPRow[]){LP_ROW_LAYOUT, LP_ROW_HOME_LIST_ART}, 2, "Home List");
	rows_are(LP_PAGE_HOME, HOME_STYLE_CAROUSEL,
			 (LPRow[]){LP_ROW_LAYOUT, LP_ROW_ORIENT, LP_ROW_HOME_CAR_ART, LP_ROW_HOME_BACKDROP}, 4, "Home Carousel");
	rows_are(LP_PAGE_HOME, HOME_STYLE_MINIMAL, (LPRow[]){LP_ROW_LAYOUT}, 1, "Home Minimal");
}

static void test_has_orient(void) {
	assert(LayoutPanel_hasOrient(LP_PAGE_CONSOLES));
	assert(LayoutPanel_hasOrient(LP_PAGE_GAMELISTS));
	assert(LayoutPanel_hasOrient(LP_PAGE_HOME));
	assert(!LayoutPanel_hasOrient(LP_PAGE_COLLECTIONS));
	assert(!LayoutPanel_hasOrient(LP_PAGE_TOOLS));
}

static void test_step(void) {
	assert(LayoutPanel_step(0, 5, 1) == 1);
	assert(LayoutPanel_step(4, 5, 1) == 0);
	assert(LayoutPanel_step(0, 5, -1) == 4);
	assert(LayoutPanel_step(2, 3, -1) == 1);
	assert(LayoutPanel_step(9, 3, 1) == 1);	  // out of range starts from 0
	assert(LayoutPanel_step(-2, 3, -1) == 2); // out of range starts from 0
	assert(LayoutPanel_step(0, 0, 1) == 0);
	assert(LayoutPanel_step(0, 1, 1) == 0);
}

static void test_values(void) {
	int v[LP_MAX_VALUES];
	const char* l[LP_MAX_VALUES];
	int n = LayoutPanel_values(LP_PAGE_GAMELISTS, LP_ROW_ORIENT, v, l);
	ints_are(v, n, (int[]){MENU_ORIENT3_HORIZONTAL, MENU_ORIENT3_VLEFT, MENU_ORIENT3_VRIGHT}, 3, "game lists Orientation");
	assert(!strcmp(l[0], "Horizontal") && !strcmp(l[1], "Vertical left") && !strcmp(l[2], "Vertical right"));
	n = LayoutPanel_values(LP_PAGE_CONSOLES, LP_ROW_ORIENT, v, l);
	ints_are(v, n, (int[]){MENU_ORIENT_HORIZONTAL, MENU_ORIENT_VERTICAL}, 2, "a tab's Orientation");
	assert(!strcmp(l[1], "Vertical"));
	n = LayoutPanel_values(LP_PAGE_GAMELISTS, LP_ROW_LIST_ART, v, l);
	ints_are(v, n,
			 (int[]){GAME_LIST_ART_SCREENSHOT, GAME_LIST_ART_MIX, GAME_LIST_ART_BOXART3D, GAME_LIST_ART_BOXART2D,
					 GAME_LIST_ART_WHEEL, GAME_LIST_ART_NONE},
			 6, "List art");
	assert(!strcmp(l[2], "3D box art") && !strcmp(l[5], "None"));
	n = LayoutPanel_values(LP_PAGE_HOME, LP_ROW_ORIENT, v, l);
	ints_are(v, n, (int[]){MENU_ORIENT3_HORIZONTAL, MENU_ORIENT3_VLEFT, MENU_ORIENT3_VRIGHT}, 3, "Home's Orientation");
	assert(!strcmp(l[0], "Horizontal") && !strcmp(l[1], "Vertical left") && !strcmp(l[2], "Vertical right"));
	static const char* const arts[] = {"3D box art", "2D box art", "Wheel", "Mix",
									   "Square art", "Landscape art", "Portrait art"};
	LPRow car_arts[] = {LP_ROW_CAR_ART, LP_ROW_HOME_CAR_ART};
	for (int r = 0; r < 2; r++) {
		n = LayoutPanel_values(r ? LP_PAGE_HOME : LP_PAGE_GAMELISTS, car_arts[r], v, l);
		ints_are(v, n,
				 (int[]){CAROUSEL_ART_BOX3D, CAROUSEL_ART_BOX2D, CAROUSEL_ART_WHEEL, CAROUSEL_ART_MIX, CAROUSEL_ART_SQUARE,
						 CAROUSEL_ART_LANDSCAPE, CAROUSEL_ART_PORTRAIT},
				 7, "Art type");
		for (int i = 0; i < n; i++)
			assert(!strcmp(l[i], arts[i]));
	}
	LPRow backdrops[] = {LP_ROW_BACKDROP, LP_ROW_HOME_BACKDROP};
	for (int r = 0; r < 2; r++) {
		n = LayoutPanel_values(r ? LP_PAGE_HOME : LP_PAGE_GAMELISTS, backdrops[r], v, l);
		ints_are(v, n, (int[]){0, 1}, 2, "Backdrop");
		assert(!strcmp(l[0], "Off") && !strcmp(l[1], "On"));
	}
	assert(LayoutPanel_indexOf(LP_PAGE_GAMELISTS, LP_ROW_CAR_ART, CAROUSEL_ART_PORTRAIT) == 6);
	n = LayoutPanel_values(LP_PAGE_HOME, LP_ROW_LAYOUT, v, l);
	ints_are(v, n, (int[]){HOME_STYLE_LIST, HOME_STYLE_GRID, HOME_STYLE_CAROUSEL, HOME_STYLE_MINIMAL}, 4, "Home layouts");
	assert(!strcmp(l[0], "List") && !strcmp(l[3], "Minimal"));
	n = LayoutPanel_values(LP_PAGE_HOME, LP_ROW_HOME_ART, v, l);
	ints_are(v, n, (int[]){HOME_GRID_ART_SQUARE, HOME_GRID_ART_LANDSCAPE}, 2, "Home's Art type");
	assert(!strcmp(l[0], "Square") && !strcmp(l[1], "Landscape"));
	assert(LayoutPanel_indexOf(LP_PAGE_HOME, LP_ROW_HOME_ART, HOME_GRID_ART_LANDSCAPE) == 1);
	assert(LayoutPanel_indexOf(LP_PAGE_HOME, LP_ROW_HOME_ART, 7) == 0);
	n = LayoutPanel_values(LP_PAGE_GAMELISTS, LP_ROW_GRID_ART, v, l);
	ints_are(v, n, (int[]){HOME_GRID_ART_SQUARE, HOME_GRID_ART_LANDSCAPE}, 2, "the game lists' Grid Art type");
	assert(!strcmp(l[0], "Square") && !strcmp(l[1], "Landscape"));
	assert(LayoutPanel_indexOf(LP_PAGE_GAMELISTS, LP_ROW_GRID_ART, HOME_GRID_ART_LANDSCAPE) == 1);
	assert(LayoutPanel_indexOf(LP_PAGE_GAMELISTS, LP_ROW_GRID_ART, 7) == 0);
	n = LayoutPanel_values(LP_PAGE_HOME, LP_ROW_HOME_LIST_ART, v, l);
	ints_are(v, n,
			 (int[]){GAME_LIST_ART_SCREENSHOT, GAME_LIST_ART_MIX, GAME_LIST_ART_BOXART3D, GAME_LIST_ART_BOXART2D,
					 GAME_LIST_ART_WHEEL, GAME_LIST_ART_NONE},
			 6, "Home's List art");
	assert(!strcmp(l[0], "Screenshot") && !strcmp(l[1], "Mix") && !strcmp(l[2], "3D box art") &&
		   !strcmp(l[3], "2D box art") && !strcmp(l[4], "Wheel") && !strcmp(l[5], "None"));
	assert(LayoutPanel_indexOf(LP_PAGE_HOME, LP_ROW_HOME_LIST_ART, GAME_LIST_ART_NONE) == 5);
	assert(LayoutPanel_indexOf(LP_PAGE_HOME, LP_ROW_HOME_LIST_ART, 9) == 0);
	n = LayoutPanel_values(LP_PAGE_GAMELISTS, LP_ROW_LAYOUT, NULL, l);
	assert(n == 4 && !strcmp(l[2], "Carousel") && !strcmp(l[3], "Minimal"));

	assert(LayoutPanel_indexOf(LP_PAGE_HOME, LP_ROW_LAYOUT, HOME_STYLE_GRID) == 1);
	assert(LayoutPanel_indexOf(LP_PAGE_GAMELISTS, LP_ROW_LIST_ART, GAME_LIST_ART_BOXART3D) == 2);
	assert(LayoutPanel_indexOf(LP_PAGE_GAMELISTS, LP_ROW_LIST_ART, 99) == 0);
	assert(LayoutPanel_indexOf(LP_PAGE_TOOLS, LP_ROW_LAYOUT, MENU_STYLE_MINIMAL) == 3);

	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_ORIENT), "Orientation"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_LIST_ART), "List art"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_CAR_ART), "Art type"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_HOME_CAR_ART), "Art type"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_BACKDROP), "Backdrop"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_HOME_BACKDROP), "Backdrop"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_HOME_ART), "Art type"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_GRID_ART), "Art type"));
	assert(!strcmp(LayoutPanel_rowLabel(LP_ROW_HOME_LIST_ART), "List art"));

	assert(LayoutPanel_glyphStyle(LP_PAGE_HOME, HOME_STYLE_LIST) == MENU_STYLE_LIST);
	assert(LayoutPanel_glyphStyle(LP_PAGE_HOME, HOME_STYLE_GRID) == MENU_STYLE_GRID);
	assert(LayoutPanel_glyphStyle(LP_PAGE_HOME, HOME_STYLE_CAROUSEL) == MENU_STYLE_CAROUSEL);
	assert(LayoutPanel_glyphStyle(LP_PAGE_HOME, HOME_STYLE_MINIMAL) == MENU_STYLE_MINIMAL);
	assert(LayoutPanel_glyphStyle(LP_PAGE_GAMELISTS, MENU_STYLE_CAROUSEL) == MENU_STYLE_CAROUSEL);
}

int main(void) {
	test_cells();
	test_rows();
	test_has_orient();
	test_step();
	test_values();
	printf("test_layoutpanel_model: all passed\n");
	return 0;
}
