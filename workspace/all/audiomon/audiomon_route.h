// audiomon_route.h — audiomon's route decision on a sink disconnect.
//
// No D-Bus/udev/ALSA includes, so it builds and runs on the host (see
// tests/test_audiomon_route.c).
#ifndef AUDIOMON_ROUTE_H
#define AUDIOMON_ROUTE_H

#include <stdbool.h>

enum AudiomonRoute {
	ROUTED_DEFAULT,
	ROUTED_BLUETOOTH,
	ROUTED_USB
};

// Route to use once `gone` has disconnected. Losing a sink that is not routed
// must leave the live one playing; losing the routed one falls back to the
// other external sink while it is still present, else to the speaker.
static inline enum AudiomonRoute audiomon_route_after_disconnect(enum AudiomonRoute current, enum AudiomonRoute gone,
																 bool bt_present, bool usb_present) {
	if (current != gone)
		return current;
	if (gone == ROUTED_BLUETOOTH && usb_present)
		return ROUTED_USB;
	if (gone == ROUTED_USB && bt_present)
		return ROUTED_BLUETOOTH;
	return ROUTED_DEFAULT;
}

#endif
