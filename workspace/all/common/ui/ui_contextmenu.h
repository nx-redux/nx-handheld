#ifndef UI_CONTEXTMENU_H
#define UI_CONTEXTMENU_H

#include "sdl.h" // IWYU pragma: keep
#include <stdbool.h>

#define CONTEXTMENU_MAX_ITEMS 24
#define CONTEXTMENU_MAX_TEXT 64

typedef struct {
	char label[CONTEXTMENU_MAX_TEXT];
	int id;		 // caller-defined identifier for the action (-1 for a header)
	bool header; // a group label: drawn upper case, never selected, its id never returned
} ContextMenuItem;

typedef enum {
	CONTEXTMENU_NONE,
	CONTEXTMENU_SELECTED,
	CONTEXTMENU_CANCEL,
} ContextMenuAction;

typedef struct {
	ContextMenuAction action;
	int id; // the selected item's id (-1 if cancelled)
} ContextMenuResult;

// Open the context menu with a list of items.
// items array is copied internally. Every item's header must be set (false for an action row): zero-initialise an
// array that is filled by hand, or fill it with ContextMenu_addItem / ContextMenu_addHeader.
// One column (as wide as 3/4 of the screen) while the rows fit the device's rows_one_column (UILayout_profile);
// past that a menu with headers splits into two columns at a header, each as wide as its widest row. UP / DOWN move
// within a column (wrapping within it) skipping headers, LEFT / RIGHT to the other column's nearest row.
void ContextMenu_open(ContextMenuItem* items, int count);

// Append a group label (header, id -1) to an items array of max entries (capped at CONTEXTMENU_MAX_ITEMS); a full
// array drops it.
void ContextMenu_addHeader(ContextMenuItem* items, int* idx, int max, const char* label);

// Process input. Call after PAD_poll().
ContextMenuResult ContextMenu_handleInput(void);

// Render the context menu overlay on top of the current screen.
void ContextMenu_render(SDL_Surface* screen);

// Close the context menu.

// Returns true if the context menu is currently open (or was just closed this frame).
bool ContextMenu_isOpen(void);


#endif // UI_CONTEXTMENU_H
