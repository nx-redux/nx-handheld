#include "power_key.h"

PowerKeyAction PowerKey_step(PowerKeyState* state, PowerKeyEvent event, int64_t now_ms) {
	if (event == POWER_KEY_DOWN) {
		state->held = now_ms >= state->ignore_until;
		state->pressed_at = now_ms;
		return POWER_ACTION_NONE;
	}
	if (!state->held)
		return POWER_ACTION_NONE;
	if (now_ms - state->pressed_at >= POWER_KEY_HOLD_MS) {
		state->held = false;
		return POWER_ACTION_HOLD;
	}
	if (event == POWER_KEY_UP) {
		state->held = false;
		return POWER_ACTION_TAP;
	}
	return POWER_ACTION_NONE;
}
