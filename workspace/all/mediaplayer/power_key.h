#ifndef __POWER_KEY_H__
#define __POWER_KEY_H__

#include <stdbool.h>
#include <stdint.h>

// Tells a tap of the power button from a hold. Pure: no input devices, no SDL
// (power_reader.c feeds it). Times are milliseconds of one monotonic clock.

#define POWER_KEY_HOLD_MS 1000

typedef enum {
	POWER_KEY_NONE, // no event, only time passing
	POWER_KEY_DOWN,
	POWER_KEY_UP,
} PowerKeyEvent;

typedef enum {
	POWER_ACTION_NONE,
	POWER_ACTION_TAP,  // let go before POWER_KEY_HOLD_MS
	POWER_ACTION_HOLD, // down for POWER_KEY_HOLD_MS; reported once per press
} PowerKeyAction;

typedef struct {
	bool held;
	int64_t pressed_at;
	int64_t ignore_until; // presses before this don't count (the one that woke the device)
} PowerKeyState;

PowerKeyAction PowerKey_step(PowerKeyState* state, PowerKeyEvent event, int64_t now_ms);

#endif
