// Host-compiled unit test for power_key.c: tap and hold of the power button.
#include <assert.h>
#include <stdio.h>

#include "../power_key.h"

int main(void) {
	PowerKeyState k = {0};

	// a tap, seen over several polls: acts on release, once
	assert(PowerKey_step(&k, POWER_KEY_DOWN, 5000) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_NONE, 5100) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_NONE, 5999) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_UP, 5999) == POWER_ACTION_TAP);
	assert(PowerKey_step(&k, POWER_KEY_NONE, 9000) == POWER_ACTION_NONE);

	// a hold acts while still down; its later release is not a tap
	assert(PowerKey_step(&k, POWER_KEY_DOWN, 10000) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_NONE, 11000) == POWER_ACTION_HOLD);
	assert(PowerKey_step(&k, POWER_KEY_NONE, 12000) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_UP, 12100) == POWER_ACTION_NONE);

	// a hold whose press and release are only read afterwards is still a hold
	assert(PowerKey_step(&k, POWER_KEY_DOWN, 20000) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_UP, 21500) == POWER_ACTION_HOLD);

	// a release with no press seen (pressed before playback, or to wake)
	k = (PowerKeyState){0};
	assert(PowerKey_step(&k, POWER_KEY_UP, 30000) == POWER_ACTION_NONE);

	// the wake press is ignored to its end, however long; the next one counts
	k = (PowerKeyState){.ignore_until = 41000};
	assert(PowerKey_step(&k, POWER_KEY_DOWN, 40900) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_NONE, 42500) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_UP, 42600) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_DOWN, 43000) == POWER_ACTION_NONE);
	assert(PowerKey_step(&k, POWER_KEY_UP, 43200) == POWER_ACTION_TAP);

	printf("test_power_key: OK\n");
	return 0;
}
