/*
 * Host test for positions.c, the video player's wrapper over common/pos_store.c
 * (whose rules test_pos_store.c covers). Run by tests/run_tests.sh.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "../positions.h"

int main(void) {
	system("rm -rf /tmp/pos-test");

	// Empty store: no file on disk yet
	Positions_init();
	assert(Positions_get("/Videos/a.mp4") == 0);

	// Set + get roundtrip
	Positions_set("/Videos/a.mp4", 120);
	assert(Positions_get("/Videos/a.mp4") == 120);

	// Persistence across re-init
	Positions_set("/Videos/b.mkv", 45);
	Positions_init();
	assert(Positions_get("/Videos/a.mp4") == 120);
	assert(Positions_get("/Videos/b.mkv") == 45);

	// Remove persists
	Positions_remove("/Videos/a.mp4");
	assert(Positions_get("/Videos/a.mp4") == 0);
	Positions_init();
	assert(Positions_get("/Videos/a.mp4") == 0);

	printf("all tests passed\n");
	return 0;
}
