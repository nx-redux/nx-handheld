#ifndef POS_STORE_H
#define POS_STORE_H

// Bounded MRU playback-position store persisted atomically as
// "<sec>|<abs_path>\n" lines. Pure libc + file_util.h (no SDL, no defines.h).

#define POS_STORE_MAX 200

typedef struct {
	int sec;
	char path[512];
} PosStoreEntry;

typedef struct {
	char file_path[512];
	PosStoreEntry entries[POS_STORE_MAX];
	int count;
} PosStore;

// Load entries from `file_path` (recording it for subsequent saves). Missing
// files leave an empty store; malformed lines, non-positive seconds, and
// non-absolute paths are skipped.
void PosStore_init(PosStore* s, const char* file_path);

// Saved position in seconds for `path`, or 0 when absent.
int PosStore_get(const PosStore* s, const char* path);

// Record `sec` (> 0) for `path` at index 0 (MRU), evicting the oldest entry
// when at POS_STORE_MAX, and save atomically to disk.
void PosStore_set(PosStore* s, const char* path, int sec);

// Remove `path` if present and save atomically to disk.
void PosStore_remove(PosStore* s, const char* path);

#endif // POS_STORE_H
