#ifndef FILE_OPS_H
#define FILE_OPS_H

#include <stdbool.h>
#include <stddef.h>

// Rename a file to new_base + the ORIGINAL extension, in the same directory.
// If new_base itself ends with the original extension (case-insensitive), that
// suffix is stripped first (typing "photo.jpg" for a .jpg is not an error).
// Refuses: empty new_base, names containing '/', target already exists.
// On success writes the new full path to out_path. Returns false on any failure.
//
// On the "target already exists" refusal specifically, out_path is ALSO
// written with the path that already exists, so a caller that pre-clears
// out_path can distinguish that refusal from any other failure with a plain
// access(out_path, F_OK) check. Any other failure leaves out_path untouched or empty.
bool FileOps_renameFileKeepExt(const char* path, const char* new_base,
							   char* out_path, size_t out_sz);

// Rename a directory (no extension logic). Same refusals and already-exists
// out_path contract as FileOps_renameFileKeepExt.
bool FileOps_renameDir(const char* path, const char* new_name,
					   char* out_path, size_t out_sz);

// Delete one file. Returns false on failure.
bool FileOps_deleteFile(const char* path);

// Recursively delete a file or directory tree (lstat-based, never follows
// symlinks, depth-bounded). Best-effort continues removing siblings on error.
// - FileOps_deleteTree returns false when `path` does not exist (UI delete).
// - FileOps_removeTree treats a missing `path` (ENOENT) as true (`rm -rf`).
bool FileOps_deleteTree(const char* path);
bool FileOps_removeTree(const char* path);

#endif // FILE_OPS_H
