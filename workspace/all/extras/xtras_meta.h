#ifndef XTRAS_META_H
#define XTRAS_META_H
#include <stdbool.h>
#include <stdint.h>

// Pure parts of the Xtras catalog (xtras_catalog.c): meta.txt parsing, catalog ordering and the
// install-script progress hint. No SDL: host-testable.

#define META_STR 256

typedef struct {
	char id[64]; // catalog folder name
	char name[META_STR];
	char category[16]; // "GAME" | "TOOL"
	char desc[1024];
	char repo[128];		   // GitHub owner/name whose releases drive the update check ("" = untracked)
	char version[64];	   // our catalog version string (internal entries)
	bool version_internal; // true = update via our version=, false = upstream repo tag
	char latest[64];	   // latest upstream release tag, from the <id>.latest cache ("" = unknown)
	int size_mb;
	int files;			// optional: about how many files an install unpacks (0 = not given)
	int update_files;	// optional: the same for an update that unpacks fewer (0 = as files)
	char installed[64]; // "" = not installed, else the installed release tag
	char done_msg[128]; // optional: install-success subtitle override, for
						// entries whose payload doesn't land in the default
						// category folder (e.g. an emulator pak in Emus/<plat>/, not
						// Tools/, so "Find it in Tools." would mislead)
	char platforms[64]; // meta.txt "platforms=" verbatim ("" = compatible everywhere)
	bool compatible;	// computed in catalog_load via xtras_platform_compatible
	// optional: what an uninstall keeps and removes, for entries where
	// "Saves and ROMs are kept" is not the whole story
	char uninstall_msg[128];
} AddonEntry;

// meta.txt: flat key=value, unknown keys ignored. Fills e (callers zero it first); true when the
// entry has both a name and a category.
bool xtras_meta_parse(const char* path, AddonEntry* e);

// Free space an install (or an update of an installed entry) needs on a card with this cluster size.
// size_mb counts twice: the download or a temporary copy is on the card beside the installed files.
uint64_t xtras_need_bytes(const AddonEntry* e, uint64_t cluster_bytes);

// qsort order of the catalog: by category (GAME before TOOL), then case-insensitive name.
int xtras_entry_cmp(const void* a, const void* b);

// "@NN status text" progress hint from an install/uninstall script line: see xtras_meta.c.
bool xtras_parse_hint(const char* line, int* pct, const char** status_text, const char** stripped);

#endif
