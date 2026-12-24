#ifndef PAD_TAP_H
#define PAD_TAP_H

#include <stdbool.h>
#include <stdint.h>

// Pure core of pad.c's PAD_tappedBtn (no SDL, host-tested by tests/test_select_combo.c): a button released at
// `released_at` after its press at `pressed_at` was a tap when it was let go within `max_ms` and took no part in a
// combo while it was held (a volume press under the brightness modifier, LEFT / RIGHT under SELECT). Tick counts
// wrap: the difference is taken unsigned.
static inline bool PadTap_isTap(uint32_t pressed_at, uint32_t released_at, bool combo_used, uint32_t max_ms) {
	return !combo_used && released_at - pressed_at < max_ms;
}

#endif // PAD_TAP_H
