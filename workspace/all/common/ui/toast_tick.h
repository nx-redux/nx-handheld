#ifndef TOAST_TICK_H
#define TOAST_TICK_H

#include <stdbool.h>
#include <stdint.h>

// Pure core of UI_tickToast (no SDL, host-tested): once `duration_ms` has passed
// since `toast_time`, a showing (non-empty) message is cleared and the screen
// marked dirty. True on that one tick.
static inline bool UI_toastTickAt(char* message, uint32_t toast_time, uint32_t now, uint32_t duration_ms,
								  bool* dirty) {
	if (message[0] == '\0' || now - toast_time < duration_ms)
		return false;
	message[0] = '\0';
	*dirty = true;
	return true;
}

#endif // TOAST_TICK_H
