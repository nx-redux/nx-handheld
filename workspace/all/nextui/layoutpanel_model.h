#ifndef LAYOUTPANEL_MODEL_H
#define LAYOUTPANEL_MODEL_H

// The in-menu Layout panel's content: which layout cells a page offers and, for the chosen layout, which value rows
// follow, each row's values in the Settings > Layouts order with the same words. Pure (config.h's enums only, no SDL,
// no settings file): host-tested by common/tests/test_layoutpanel_model.c. layoutpanel.c reads and writes the settings.

#include "config.h" // MENU_STYLE_*, HOME_STYLE_*, HOME_GRID_ART_*, GAME_LIST_ART_*, CAROUSEL_ART_* (menustyle_model.h)

// The page the panel was opened on: Home, a game list (the Games tab, a console's or a collection's games, Search,
// Recents, a plain folder), or a main-menu tab's root (or that tab's list pushed over another tab).
typedef enum { LP_PAGE_HOME,
			   LP_PAGE_GAMELISTS,
			   LP_PAGE_CONSOLES,
			   LP_PAGE_COLLECTIONS,
			   LP_PAGE_TOOLS } LPPage;

// The panel's rows: the layout cells, then the chosen layout's value rows.
typedef enum { LP_ROW_LAYOUT,
			   LP_ROW_ORIENT,
			   LP_ROW_LIST_ART,
			   LP_ROW_CAR_ART,
			   LP_ROW_BACKDROP,
			   LP_ROW_HOME_ART,
			   LP_ROW_HOME_LIST_ART,
			   LP_ROW_HOME_CAR_ART,
			   LP_ROW_HOME_BACKDROP,
			   LP_ROW_GRID_ART } LPRow;

#define LP_MAX_CELLS 4
#define LP_MAX_ROWS 4
#define LP_MAX_VALUES 7

// The page's layout cells, in order, as the page's stored style values (Home: HOME_STYLE_*, else MENU_STYLE_*): List,
// Grid, Carousel, Minimal on every page. styles_out holds LP_MAX_CELLS. Returns the count.
int LayoutPanel_layouts(LPPage page, int* styles_out);

// Whether the page's Carousel turns (has an Orientation): Consoles, the game lists and Home; Collections and Tools never
// stand on end.
bool LayoutPanel_hasOrient(LPPage page);

// The rows for the page in `style` (a value LayoutPanel_layouts gives), LAYOUT first: ORIENT under the Carousel of a
// page that turns (LayoutPanel_hasOrient); then
// CAR_ART and BACKDROP under the game lists' Carousel, HOME_CAR_ART and HOME_BACKDROP under Home's; LIST_ART under
// List on game lists; GRID_ART under the game lists' Grid, HOME_ART under Home's; HOME_LIST_ART under Home's List.
// rows_out holds LP_MAX_ROWS. Returns the count.
int LayoutPanel_rows(LPPage page, int style, LPRow* rows_out);

// `value` stepped by dir (-1 / +1) among count values, wrapping both ways. A value out of range starts from 0.
int LayoutPanel_step(int value, int count, int dir);

// The row's values (the stored values: LAYOUT the page's styles, ORIENT on game lists and Home the three
// MENU_ORIENT3_*, on Consoles MENU_ORIENT_*, the arts GAME_LIST_ART_* / CAROUSEL_ART_* / HOME_GRID_ART_*, the
// Backdrops 0 Off and 1 On) and their words, in the Settings order, into values_out / labels_out (LP_MAX_VALUES each;
// either may be NULL). Returns the count.
int LayoutPanel_values(LPPage page, LPRow row, int* values_out, const char** labels_out);

// The index of `value` among the row's values; 0 when it is not one (it reads as the first).
int LayoutPanel_indexOf(LPPage page, LPRow row, int value);

// The row's label: "Layout", "Orientation", "List art", "Art type", "Backdrop".
const char* LayoutPanel_rowLabel(LPRow row);

// The glyph to draw for a page's style value: its MENU_STYLE_* (Home's HOME_STYLE_* mapped).
int LayoutPanel_glyphStyle(LPPage page, int style);

#endif
