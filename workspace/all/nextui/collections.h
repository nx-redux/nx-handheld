#ifndef COLLECTIONS_H
#define COLLECTIONS_H

#include "types.h"
#include <stdbool.h>

// Changing the collections (Collections/<name>.txt) from the options menu. root_sel is the root list's selected row and
// sel the shown list's, kept across the reload that follows a change.

// The row is a collection that can be renamed or deleted (never in Simple mode).
bool Collections_isRow(Entry* entry);
void Collections_rename(Entry* entry, int root_sel);
void Collections_delete(Entry* entry, int root_sel);
// Ask which collection (or a new one) and add the game file to it.
void Collections_addGame(const char* rom_path, int root_sel, int sel);
// Drop a deleted game (its path from the card's root) from every collection.
void Collections_removeGame(const char* old_rel);

#endif // COLLECTIONS_H
