#ifndef LAYOUTS_WORDS_H
#define LAYOUTS_WORDS_H

// The Layouts rows' values and their words, in the order shown: Settings > Layouts (settings.c) and the in-menu Layout
// panel (nextui/layoutpanel_model.c) offer the same choices. Static tables for those two files to include; the values
// are not const because SettingItem.values takes int*.

#include "config.h" // MENU_STYLE_*, HOME_STYLE_*, GAME_LIST_ART_*, BACKDROP_ART_* (menustyle_model.h)

// The Home tab's layout: List, Grid, Carousel, then Home's own Minimal (the stored values stay as they are)
static const char* home_style_labels[] = {"List", "Grid", "Carousel", "Minimal"};
static int home_style_values[] = {HOME_STYLE_LIST, HOME_STYLE_GRID, HOME_STYLE_CAROUSEL, HOME_STYLE_MINIMAL};
// The other tabs' layout (MENUSTYLE_MAIN_COUNT)
static const char* menu_style_labels[] = {"List", "Grid", "Carousel", "Minimal"};
static int menu_style_values[] = {MENU_STYLE_LIST, MENU_STYLE_GRID, MENU_STYLE_CAROUSEL, MENU_STYLE_MINIMAL};
// The game lists' layout: those and Backdrop (MENUSTYLE_GAMELIST_COUNT)
static const char* game_list_style_labels[] = {"List", "Grid", "Carousel", "Backdrop", "Minimal"};
static int game_list_style_values[] = {MENU_STYLE_LIST, MENU_STYLE_GRID, MENU_STYLE_CAROUSEL, MENU_STYLE_BACKDROP,
									   MENU_STYLE_MINIMAL};
// A tab's Carousel orientation
static const char* orient_labels[] = {"Horizontal", "Vertical"};
static int orient_values[] = {MENU_ORIENT_HORIZONTAL, MENU_ORIENT_VERTICAL};
// The game lists' Carousel / Backdrop orientation: three values over the stored orientation and vertical alignment
// (MenuStyle_orient3)
static const char* orient3_labels[] = {"Horizontal", "Vertical left", "Vertical right"};
static int orient3_values[] = {MENU_ORIENT3_HORIZONTAL, MENU_ORIENT3_VLEFT, MENU_ORIENT3_VRIGHT};
// A game list's art
static const char* list_art_labels[] = {"Screenshot", "Mix", "3D box art", "2D box art", "Wheel", "None"};
static int list_art_values[] = {GAME_LIST_ART_SCREENSHOT, GAME_LIST_ART_MIX, GAME_LIST_ART_BOXART3D,
								GAME_LIST_ART_BOXART2D, GAME_LIST_ART_WHEEL, GAME_LIST_ART_NONE};
// Backdrop's art
static const char* backdrop_art_labels[] = {"3D box art", "2D box art", "Wheel"};
static int backdrop_art_values[] = {BACKDROP_ART_BOXART3D, BACKDROP_ART_BOXART2D, BACKDROP_ART_WHEEL};
// Home Grid's art type
static const char* home_art_labels[] = {"Square", "Landscape"};
static int home_art_values[] = {HOME_GRID_ART_SQUARE, HOME_GRID_ART_LANDSCAPE};

#endif // LAYOUTS_WORDS_H
