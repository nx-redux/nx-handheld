#ifndef OPTIONSMENU_H
#define OPTIONSMENU_H

#include "types.h"
#include <stdbool.h>

// The options menu (MENU): its rows for the selected entry and page, and what each does.

// Open it for the shown list's selected row (NULL: an empty page, the page's own rows only). False when it has no rows.
bool OptionsMenu_openForRow(Entry* entry);
// The same for Home's focused `entry` (NULL: nothing focused, "Pick a game"). The menu then acts on a copy of it, not
// on the pins list's row.
void OptionsMenu_openForHome(Entry* entry);
// Run the row picked (a MENU_ID_* of menu_items_model.h). May block on a modal.
void OptionsMenu_run(int id);
// It closed without a pick: drops the copy of Home's entry.
void OptionsMenu_closed(void);

#endif // OPTIONSMENU_H
