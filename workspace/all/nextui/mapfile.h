#ifndef MAPFILE_H
#define MAPFILE_H

#include <stdbool.h>

// Edits to the card's line files: map.txt (<file name>\t<shown name>) and the collections' lists. Each rewrites the file
// atomically, so a full card or a power cut leaves the old one.

// Replace (or with replacement NULL, drop) the lines equal to key, or with map_key those whose text before the tab is
// key; append_if_absent adds the replacement when none matched. 1 rewritten, 0 nothing to change, -1 failed.
int MapFile_rewriteLines(const char* path, const char* key, bool map_key, const char* replacement, bool append_if_absent);
bool MapFile_setAlias(const char* map_path, const char* key, const char* value); // false: not written
void MapFile_dropKey(const char* map_path, const char* key);

#endif // MAPFILE_H
