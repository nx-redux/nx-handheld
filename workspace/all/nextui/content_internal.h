#ifndef CONTENT_INTERNAL_H
#define CONTENT_INTERNAL_H

// What content.c, content_arcade.c and content_cache.c share. Not for any other module.

#include <dirent.h>

#include "arcade_names.h"
#include "types.h"

// content.c
int direntIsDir(const char* parent_path, const struct dirent* dp);
int hasRoms(char* dir_name);

// content_arcade.c
// A search-index row named from an arcade table, kept until the folder scan
// ends so clones sharing a title can be labelled like the game list does.
typedef struct {
	const char* title;	   // table-owned
	const char* qualifier; // table-owned, may be NULL
	Entry* entry;
} ArcadeIndexRow;

ArcadeNames* arcadeTable(const char* rom_path);
const char* arcadeName(const char* rom_path);
bool arcadeLabelRun(Directory* self, Hash* map, int start, int end);
void labelArcadeIndexRows(ArcadeIndexRow* rows, int count, const char* tag);

// content_cache.c
Array* getRoms(void);

#endif
