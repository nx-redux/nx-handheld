// Host test for audiomon_quiet.h
#include <assert.h>
#include <stdio.h>
#include "audiomon_quiet.h"

int main(void) {
	// unplugged by hand, never slept: the speaker plays at once
	Quiet q = {0};
	quiet_tick(&q, 1000, 40000); // slept before audiomon started: not a wake
	quiet_tick(&q, 2000, 40001);
	assert(!quiet_begin(&q, 2100) && !q.active);

	// lost right after a deep sleep: quiet, until the wait is over
	quiet_tick(&q, 3000, 81000);
	assert(quiet_begin(&q, 3100) && q.active);
	assert(!quiet_expired(&q, 3100 + QUIET_WAIT_MS - 1));
	assert(quiet_expired(&q, 3100 + QUIET_WAIT_MS));

	// slept again while waiting: the wait starts over
	quiet_tick(&q, 5000, 120000);
	assert(!quiet_expired(&q, 5000 + QUIET_WAIT_MS - 1));
	q.active = false; // the headset came back
	assert(!quiet_expired(&q, 99999));

	// unplugged by hand some time after waking
	quiet_tick(&q, 20000, 120001);
	assert(!quiet_begin(&q, 5000 + QUIET_WAKE_WINDOW_MS + 1) && !q.active);
	printf("test_audiomon_quiet: OK\n");
	return 0;
}
