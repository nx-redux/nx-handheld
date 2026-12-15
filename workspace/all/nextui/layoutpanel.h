#ifndef LAYOUTPANEL_H
#define LAYOUTPANEL_H

// The in-menu Layout panel (MENU > THIS PAGE > Layout; spec 2026-12-15-redesign-p1-options-lists-design.md §7): a
// compact panel under the top bar at the right, on the modal grey over a 70% black fade, with a row of layout glyph
// cells for the page and the chosen layout's value rows (layoutpanel_model.h). UP / DOWN move between the cells and
// the rows, LEFT / RIGHT change the value at once (written through CFG_set*, the page re-laid out under the panel:
// GameList_layoutChanged), B, MENU or A close it. While it is open it takes every key (gamelist.c routes them here).

#include "sdl.h"
#include <stdbool.h>
#include <stdint.h>
#include "layoutpanel_model.h"

// Open the panel for `page`, the cell row selected (on the layout in use).
void LayoutPanel_open(LPPage page);
bool LayoutPanel_isOpen(void);
// This frame's keys; true when it took them (always while open). Sets *dirty when the panel or the page changed.
bool LayoutPanel_handleInput(bool* dirty);
// Draw the fade and the panel on LAYER_OVERLAY, over the page (after it, before any toast). Nothing when closed.
void LayoutPanel_render(SDL_Surface* screen);

// SELECT + LEFT / RIGHT on a page (gamelist.c): `page`'s layout one step back or on (dir -1 / +1, wrapping through
// LayoutPanel_layouts), saved and the page re-laid out at once as the panel's cell row does, with the new layout's name
// ("Grid") in a short notice.
void LayoutPanel_stepLayout(LPPage page, int dir);
// The notice's time: once it is over (1 s) it comes off LAYER_OVERLAY, with one more frame drawn. Call once a loop,
// before the frame is drawn.
void LayoutPanel_tickNotice(uint32_t now, bool* dirty);
// The notice as the toast, over the page, the options menu and the panel (after LayoutPanel_render), on each frame
// drawn while it shows. Nothing when none shows.
void LayoutPanel_renderNotice(SDL_Surface* screen);

#endif
