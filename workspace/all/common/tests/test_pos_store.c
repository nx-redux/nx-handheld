// Host test for pos_store.{c,h} (MRU ordering, POS_STORE_MAX cap, malformed lines, persistence).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../pos_store.h"

#define DIR_ "/tmp/nx_fx_pos_store"
#define CFG DIR_ "/positions.cfg"

int main(void) {
	assert(system("rm -rf " DIR_ " && mkdir -p " DIR_) == 0);

	// Malformed / invalid lines skipped on init
	FILE* f = fopen(CFG, "w");
	assert(f);
	fputs("garbage\nx|/no/number\n0|/zero.mp4\n-3|/neg.mp4\n45|relative.mp4\n120|/ok/movie.mp4\n", f);
	fclose(f);

	PosStore s;
	PosStore_init(&s, CFG);
	assert(s.count == 1);
	assert(PosStore_get(&s, "/ok/movie.mp4") == 120);
	assert(PosStore_get(&s, "/zero.mp4") == 0);

	// An empty path or no position is refused
	PosStore_set(&s, "", 50);
	PosStore_set(&s, NULL, 10);
	PosStore_set(&s, "/c.avi", 0);
	assert(s.count == 1);
	assert(PosStore_get(&s, NULL) == 0 && PosStore_get(&s, "") == 0);

	// MRU update & persistence across reload
	PosStore_set(&s, "/a.mp4", 10);
	PosStore_set(&s, "/b.mp4", 20);
	PosStore_set(&s, "/a.mp4", 35);
	assert(strcmp(s.entries[0].path, "/a.mp4") == 0 && s.entries[0].sec == 35);

	PosStore s2;
	PosStore_init(&s2, CFG);
	assert(PosStore_get(&s2, "/a.mp4") == 35);
	assert(PosStore_get(&s2, "/b.mp4") == 20);
	assert(PosStore_get(&s2, "/ok/movie.mp4") == 120);

	// Remove
	PosStore_remove(&s2, "/b.mp4");
	assert(PosStore_get(&s2, "/b.mp4") == 0);

	// Cap eviction at POS_STORE_MAX
	PosStore s3;
	PosStore_init(&s3, DIR_ "/cap.cfg");
	char p[64];
	for (int i = 1; i <= POS_STORE_MAX + 5; i++) {
		snprintf(p, sizeof(p), "/v/%d.mp4", i);
		PosStore_set(&s3, p, i);
	}
	assert(s3.count == POS_STORE_MAX);
	assert(PosStore_get(&s3, "/v/1.mp4") == 0);
	assert(PosStore_get(&s3, "/v/5.mp4") == 0);
	assert(PosStore_get(&s3, "/v/6.mp4") == 6);
	assert(PosStore_get(&s3, "/v/205.mp4") == 205);

	assert(system("rm -rf " DIR_) == 0);
	printf("test_pos_store: OK\n");
	return 0;
}
