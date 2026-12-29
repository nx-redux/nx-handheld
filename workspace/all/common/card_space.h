#ifndef CARD_SPACE_H
#define CARD_SPACE_H

// Free space an install that unpacks many small files needs. Every file takes whole clusters, and a
// large exFAT card has clusters of 128 KB or more, so the file count can matter more than the data.
// Header-only, no SDL.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/statvfs.h>

#define CARD_SPACE_MB (1024ULL * 1024ULL)
#define CARD_SPACE_MARGIN_MB 16 // folder entries, lists, records

// The size of one cluster on the card that holds `path`.
static inline bool card_cluster_bytes(const char* path, uint64_t* out_bytes) {
	struct statvfs sv;
	if (!path || !out_bytes || statvfs(path, &sv) != 0 || sv.f_frsize == 0)
		return false;
	*out_bytes = (uint64_t)sv.f_frsize;
	return true;
}

// Never too low: rounding up costs a file less than one cluster.
// archive_mb: what is on the card beside the unpacked files (the download, a temporary copy).
static inline uint64_t card_need_bytes(uint64_t data_mb, uint64_t archive_mb, uint64_t files, uint64_t cluster_bytes) {
	return (data_mb + archive_mb + CARD_SPACE_MARGIN_MB) * CARD_SPACE_MB + files * cluster_bytes;
}

// "350 MB", "3.6 GB": rounded up, so a card with that much free passes the check.
static inline void card_space_format(uint64_t bytes, char* out, size_t n) {
	uint64_t mb = (bytes + CARD_SPACE_MB - 1) / CARD_SPACE_MB;
	if (mb < 1000) {
		snprintf(out, n, "%llu MB", (unsigned long long)mb);
		return;
	}
	uint64_t tenths = (mb * 10 + 1023) / 1024;
	snprintf(out, n, "%llu.%llu GB", (unsigned long long)(tenths / 10), (unsigned long long)(tenths % 10));
}

#endif // CARD_SPACE_H
