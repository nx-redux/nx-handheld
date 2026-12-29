#ifndef ARCHIVE_UTIL_H
#define ARCHIVE_UTIL_H

// Safe execv/execvp runners and pure SLT parser for 7zzs.aarch64 (and Info-ZIP
// unzip in host tests via NX_EXTRAS_UNZIP=unzip). No SDL, no shell interpolation.

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Callback for Archive_parse7zSlt / Archive_list7zEntries. Return false to stop early.
typedef bool (*ArchiveEntryFn)(const char* path, long long size, bool is_dir, void* ctx);

// Pure parser for `7zzs l -ba -slt` output (blocks separated by blank lines,
// carrying Path = ..., Size = ..., Attributes = ...). Header-only so pure host
// unit tests need not link proc_spawn.c. Returns true when at least one entry
// was seen (or callback stopped early).
static inline bool Archive_parse7zSlt(FILE* listing, ArchiveEntryFn fn, void* ctx) {
	if (!listing || !fn)
		return false;
	char line[1024];
	char entry_path[512] = "";
	long long entry_size = -1;
	bool is_dir = false;
	bool have_entry = false;
	bool any = false;

	while (fgets(line, sizeof(line), listing)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (!line[0]) {
			if (have_entry) {
				any = true;
				bool cont = fn(entry_path, entry_size, is_dir, ctx);
				entry_path[0] = '\0';
				entry_size = -1;
				is_dir = false;
				have_entry = false;
				if (!cont)
					return true;
			}
			continue;
		}
		if (strncmp(line, "Path = ", 7) == 0) {
			snprintf(entry_path, sizeof(entry_path), "%s", line + 7);
			have_entry = entry_path[0] != '\0';
		} else if (strncmp(line, "Size = ", 7) == 0) {
			char* end = NULL;
			long long v = strtoll(line + 7, &end, 10);
			if (end != line + 7 && v >= 0)
				entry_size = v;
		} else if (strncmp(line, "Attributes = ", 13) == 0) {
			if (strchr(line + 13, 'D') != NULL)
				is_dir = true;
		} else if (strncmp(line, "Folder = +", 10) == 0) {
			is_dir = true;
		}
	}
	if (have_entry) {
		any = true;
		(void)fn(entry_path, entry_size, is_dir, ctx);
	}
	return any;
}

// Resolves $SYSTEM_PATH/shared/bin/7zzs.aarch64 ->
// $SDCARD_PATH/.system/shared/bin/7zzs.aarch64 ->
// /mnt/SDCARD/.system/shared/bin/7zzs.aarch64.
void Archive_7zPath(char* out, size_t out_size);

// True when `tool_bin` names 7zzs (false -> Info-ZIP unzip fallback).
bool Archive_is7zTool(const char* tool_bin);

// Spawns `7zzs l -ba -slt -sccUTF-8 -- <archive>` and streams stdout into Archive_parse7zSlt.
// False when 7zzs failed or was killed, as it is by a callback that stops early: go by the callback's own result then.
bool Archive_list7zEntries(const char* bin_7z, const char* archive_path, ArchiveEntryFn fn, void* ctx);

// Total uncompressed bytes across all entries in a 7z archive, or -1 on error / empty listing.
long long Archive_sum7zUnpackedSize(const char* bin_7z, const char* archive_path);

// Integrity test: `7zzs t -- <archive>` or `unzip -tq <archive>`.
bool Archive_test(const char* tool_bin, const char* archive_path);

// Write one entry path per line to `list_out_path` (7zzs SLT parsed in C, or
// `unzip -Z1` stdout redirected). Returns true iff command succeeded and file
// is non-empty.
bool Archive_writePathList(const char* tool_bin, const char* archive_path, const char* list_out_path);

// Flat extract (`7zzs e` / `unzip -j`) into `destdir`. `entry_or_glob` may be
// NULL (extract all). When `literal_entry` is true, 7zzs passes `-spd` and
// requires exit 0; when false, archive wildcards are enabled and 7zzs exit 0/1
// or unzip exit 0/1/11 are accepted. A file already in `destdir` is replaced,
// or left as it is when `keep_existing` is true (not a failure).
bool Archive_extractFlat(const char* tool_bin, const char* archive_path, const char* destdir,
						 const char* entry_or_glob, bool literal_entry, bool keep_existing);

#endif // ARCHIVE_UTIL_H
