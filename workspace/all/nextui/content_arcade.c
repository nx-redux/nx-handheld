// Arcade titles for ROMs named by their set (arcade_names.h): the tables, a ROM's title and the labels that tell apart
// the rows sharing one.

#include "content_internal.h"

#include "defines.h"
#include "utils.h"
#include <stdbool.h>
#include "arcade_names.h"

// Arcade titles for ROMs with no map.txt alias (see arcade_names.h), keyed by
// the Roms folder's emulator tag. Each table is loaded on first use and kept
// for the process lifetime; a tag without a table is cached too, so other
// consoles cost one failed fopen per boot.
#define ARCADE_TABLES_MAX 64
static struct {
	char tag[MAX_PATH];
	ArcadeNames* names;
} arcade_tables[ARCADE_TABLES_MAX];
static int arcade_table_count = 0;

ArcadeNames* arcadeTable(const char* rom_path) {
	if (!prefixMatch(ROMS_PATH, rom_path) || rom_path[strlen(ROMS_PATH)] != '/')
		return NULL;
	char tag[MAX_PATH];
	getEmuName(rom_path, tag);

	ArcadeNames* names = NULL;
	int i;
	for (i = 0; i < arcade_table_count; i++) {
		if (exactMatch(arcade_tables[i].tag, tag)) {
			names = arcade_tables[i].names;
			break;
		}
	}
	if (i == arcade_table_count) {
		char table_path[MAX_PATH];
		snprintf(table_path, sizeof(table_path), "%s/arcade/%s.txt", RES_PATH, ArcadeNames_tableTag(tag));
		if (arcade_table_count == ARCADE_TABLES_MAX)
			return NULL; // more emulator tags than any card has; skip rather than evict
		names = ArcadeNames_load(table_path);
		snprintf(arcade_tables[arcade_table_count].tag, MAX_PATH, "%s", tag);
		arcade_tables[arcade_table_count].names = names;
		arcade_table_count++;
	}
	return names;
}

const char* arcadeName(const char* rom_path) {
	return ArcadeNames_get(arcadeTable(rom_path), baseName(rom_path));
}

// True when an entry's display name is its arcade table title, setting
// *qualifier to the table qualifier (e.g. "(Japan 940520)", NULL if none).
// False when map.txt names it or the name is not the table's (a Rename
// recorded in Recents, a non-arcade file).
static bool arcadeQualifier(Hash* map, const Entry* entry, const char** qualifier) {
	if (entry->type != ENTRY_ROM)
		return false;
	const char* filename = baseName(entry->path);
	if (map && Hash_get(map, filename))
		return false;
	ArcadeNames* names = arcadeTable(entry->path);
	const char* title = ArcadeNames_get(names, filename);
	if (!title || !exactMatch(title, entry->name))
		return false;
	*qualifier = ArcadeNames_getQualifier(names, filename);
	return true;
}

// The scratch arrays ArcadeNames_disambiguate fills for n rows sharing a title: labels[k] points into one block of
// n MAX_PATH buffers.
typedef struct {
	const char** qualifiers;
	const char** filenames;
	char** labels;
	char* bufs;
} ArcadeLabels;

static void ArcadeLabels_free(ArcadeLabels* l) {
	free(l->bufs);
	free(l->labels);
	free(l->filenames);
	free(l->qualifiers);
}

// False (with nothing left to free) when out of memory.
static bool ArcadeLabels_alloc(ArcadeLabels* l, int n) {
	l->qualifiers = calloc(n, sizeof(char*));
	l->filenames = calloc(n, sizeof(char*));
	l->labels = calloc(n, sizeof(char*));
	l->bufs = calloc(n, MAX_PATH);
	if (!l->qualifiers || !l->filenames || !l->labels || !l->bufs) {
		ArcadeLabels_free(l);
		return false;
	}
	for (int k = 0; k < n; k++)
		l->labels[k] = l->bufs + k * MAX_PATH;
	return true;
}

// Label each row of a same-folder run of arcade clones sharing one title by
// region or DAT qualifier: "Alien vs. Predator (Japan)" rather than "avspj";
// a lone unqualified parent set keeps the bare title, and clones the
// qualifiers cannot tell apart get "<title> (<stem>)". Returns false, touching
// nothing, when any row is not table-named.
bool arcadeLabelRun(Directory* self, Hash* map, int start, int end) {
	int n = end - start;
	ArcadeLabels l;
	if (!ArcadeLabels_alloc(&l, n))
		return false;
	bool ok = true;
	for (int k = 0; ok && k < n; k++) {
		Entry* e = self->entries->items[start + k];
		l.filenames[k] = baseName(e->path);
		ok = arcadeQualifier(map, e, &l.qualifiers[k]);
	}
	if (ok)
		ok = ArcadeNames_disambiguate(l.qualifiers, l.filenames, n, l.labels, MAX_PATH);
	for (int k = 0; ok && k < n; k++) {
		Entry* e = self->entries->items[start + k];
		char buf[MAX_PATH];
		if (l.labels[k][0])
			snprintf(buf, sizeof(buf), "%s %s", e->name, l.labels[k]);
		else
			snprintf(buf, sizeof(buf), "%s", e->name); // the unqualified parent set
		free(e->unique);
		e->unique = strdup(buf);
	}
	ArcadeLabels_free(&l);
	return ok;
}

static int compareArcadeIndexRow(const void* a, const void* b) {
	return strcmp(((const ArcadeIndexRow*)a)->title, ((const ArcadeIndexRow*)b)->title);
}

// Rename each run of rows sharing an arcade title to
// "<title> <label> (<tag>)" (ArcadeNames_disambiguate), matching the labels
// Directory_index gives the same rows in the folder view.
void labelArcadeIndexRows(ArcadeIndexRow* rows, int count, const char* tag) {
	qsort(rows, count, sizeof(ArcadeIndexRow), compareArcadeIndexRow);
	for (int i = 0; i < count;) {
		int j = i + 1;
		while (j < count && exactMatch(rows[i].title, rows[j].title))
			j++;
		int n = j - i;
		ArcadeLabels l;
		if (n > 1 && ArcadeLabels_alloc(&l, n)) {
			for (int k = 0; k < n; k++) {
				l.qualifiers[k] = rows[i + k].qualifier;
				l.filenames[k] = baseName(rows[i + k].entry->path);
			}
			if (ArcadeNames_disambiguate(l.qualifiers, l.filenames, n, l.labels, MAX_PATH)) {
				for (int k = 0; k < n; k++) {
					if (!l.labels[k][0])
						continue; // the unqualified parent set keeps "<title> (<tag>)"
					Entry* e = rows[i + k].entry;
					char name[MAX_PATH];
					snprintf(name, sizeof(name), "%s %s (%s)", rows[i + k].title, l.labels[k], tag);
					free(e->name);
					e->name = strdup(name);
				}
			}
			ArcadeLabels_free(&l);
		}
		i = j;
	}
}
