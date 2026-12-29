// Host test for card_space.h (the space an install of many small files needs).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../card_space.h"

#define KB 1024ULL

static bool formats_as(uint64_t bytes, const char* want) {
	char buf[32];
	card_space_format(bytes, buf, sizeof(buf));
	return strcmp(buf, want) == 0;
}

int main(void) {
	uint64_t cluster = 0;
	assert(card_cluster_bytes("/tmp", &cluster) && cluster > 0);
	assert(!card_cluster_bytes("/nonexistent/card", &cluster));
	assert(!card_cluster_bytes(NULL, &cluster));

	assert(card_need_bytes(0, 0, 0, 4 * KB) == CARD_SPACE_MARGIN_MB * CARD_SPACE_MB);
	assert(card_need_bytes(10, 5, 0, 4 * KB) == (15 + CARD_SPACE_MARGIN_MB) * CARD_SPACE_MB);
	// files count once per cluster, and past 4 GB (26,000 files at 256 KB)
	assert(card_need_bytes(0, 0, 26000, 256 * KB) == CARD_SPACE_MARGIN_MB * CARD_SPACE_MB + 6815744000ULL);

	assert(formats_as(0, "0 MB"));
	assert(formats_as(1, "1 MB"));
	assert(formats_as(999 * CARD_SPACE_MB, "999 MB"));
	assert(formats_as(1000 * CARD_SPACE_MB, "1.0 GB"));
	assert(formats_as(1024 * CARD_SPACE_MB, "1.0 GB"));
	assert(formats_as(1025 * CARD_SPACE_MB, "1.1 GB")); // up, never down

	printf("test_card_space: all tests passed\n");
	return 0;
}
