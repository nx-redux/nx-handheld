// Host-compiled unit test for audiomon_route.h: the route after a sink
// disconnects.
// Build & run (from workspace/all/audiomon):
//   cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I. tests/test_audiomon_route.c -o /tmp/t && /tmp/t
#include <assert.h>
#include <stdio.h>

#include "../audiomon_route.h"

static void test_unrouted_sink_leaves_route(void) {
	// BT disconnects while USB plays: USB stays
	assert(audiomon_route_after_disconnect(ROUTED_USB, ROUTED_BLUETOOTH, false, true) == ROUTED_USB);
	// USB unplugged while BT plays: BT stays
	assert(audiomon_route_after_disconnect(ROUTED_BLUETOOTH, ROUTED_USB, true, false) == ROUTED_BLUETOOTH);
	// Nothing external routed: the speaker stays
	assert(audiomon_route_after_disconnect(ROUTED_DEFAULT, ROUTED_USB, false, false) == ROUTED_DEFAULT);
	assert(audiomon_route_after_disconnect(ROUTED_DEFAULT, ROUTED_BLUETOOTH, false, false) == ROUTED_DEFAULT);
}

static void test_routed_sink_falls_back_to_other(void) {
	assert(audiomon_route_after_disconnect(ROUTED_USB, ROUTED_USB, true, false) == ROUTED_BLUETOOTH);
	assert(audiomon_route_after_disconnect(ROUTED_BLUETOOTH, ROUTED_BLUETOOTH, false, true) == ROUTED_USB);
}

static void test_routed_sink_falls_back_to_speaker(void) {
	assert(audiomon_route_after_disconnect(ROUTED_USB, ROUTED_USB, false, false) == ROUTED_DEFAULT);
	assert(audiomon_route_after_disconnect(ROUTED_BLUETOOTH, ROUTED_BLUETOOTH, false, false) == ROUTED_DEFAULT);
}

int main(void) {
	test_unrouted_sink_leaves_route();
	test_routed_sink_falls_back_to_other();
	test_routed_sink_falls_back_to_speaker();
	printf("test_audiomon_route: all tests passed\n");
	return 0;
}
