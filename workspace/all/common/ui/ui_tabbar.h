#ifndef UI_TABBAR_H
#define UI_TABBAR_H

#include "sdl.h"
#include "ui_list.h"

#define UI_TABBAR_MAX_TABS 8

// A segmented tab strip under the page title: a rounded THEME_COLOR2 strip that hugs its tabs, the active one on an
// inset accent capsule (its label in the on-accent colour, the others gray). The strip starts on the list pill's edge,
// 6 dp under the title's letters (never below layout->list_y), 3/4 of a list row tall. Draw only: the caller owns the
// switch (LEFT / RIGHT or L1 / R1). Returns the y under the strip, for ListView.list_y_override. At most
// UI_TABBAR_MAX_TABS tabs are drawn.
int UI_renderTabBar(SDL_Surface* screen, const ListLayout* layout, const char* const* labels, int tab_count,
					int active_tab);

#endif // UI_TABBAR_H
