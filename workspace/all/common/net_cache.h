#ifndef __NET_CACHE_H__
#define __NET_CACHE_H__

#include <stdbool.h>
#include "wget_fetch.h"

// Ensure the cache directory exists (0 on success or already-present, -1 else).
int NetCache_ensureDir(const char* dir);

#define NET_CACHE_CANCELLED -2

// Called on the caller's thread while the download runs (the page with its
// progress). Returns once job->done, or after setting job->cancel.
typedef void (*NetCacheWait)(WgetDownloadJob* job, void* ctx);

// Read-through cache. If cache_path already holds a non-empty file and !force,
// returns 0 without touching the network. Otherwise downloads url to
// <cache_path>.tmp on a worker thread while wait runs, joins it and atomically
// renames the file into cache_path.
// Returns 0 on success, -1 on failure, NET_CACHE_CANCELLED when wait set
// job->cancel (cache_path left unchanged on both).
int NetCache_ensure(const char* url, const char* cache_path, bool force, NetCacheWait wait, void* ctx);

#endif // __NET_CACHE_H__
