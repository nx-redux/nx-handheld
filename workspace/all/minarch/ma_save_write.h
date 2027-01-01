#ifndef MA_SAVE_WRITE_H
#define MA_SAVE_WRITE_H
// Writing, checking and loading save files, kept free of minarch globals so the
// host tests (tests/test_save_write.c) can cover them.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Saves, RTC data and states are staged to a sibling .tmp, fsynced and renamed
// over the old file, so a full card, a power cut or a kill mid-write keeps the
// previous save instead of leaving it empty or cut short. Returns 1 on success.
int SaveWrite_file(const char* path, const void* data, size_t size, int compressed);

// Whether the file at path is an rzip file that unpacks to exactly data.
bool SaveWrite_verifyRzip(const char* path, const void* data, size_t size);

// Loads up to size bytes of the save at path, compressed or raw. Returns the
// bytes read, or -1. *damaged: the file holds data that could not be read in
// full (a file shorter than size is normal).
int64_t SaveWrite_load(const char* path, void* data, size_t size, bool* damaged);

// Copies the file at path to <root>/<tag>/<file name>, over an older copy.
bool SaveWrite_keepCopy(const char* path, const char* root, const char* tag);

// Moves the file at path there instead (the same card), over an older one. moved, of
// size bytes, gets its new path, for moving it back.
bool SaveWrite_moveAside(const char* path, const char* root, const char* tag, char* moved, size_t size);
#endif
