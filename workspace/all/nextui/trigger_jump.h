// L2 / R2's letter jump (gamelist_input.c), SDL-free so it can be host-tested (common/tests/test_trigger_jump.c).
//
// L2 + R2 together is the system screenshot combo (screenshot.c reads the trigger axes itself), so a trigger
// can't jump on its press: the press might be the first half of the combo. Instead:
//   - a tap jumps on its release, unless the other trigger was pressed at any point while it was held;
//   - held alone for `delay` ms it jumps, then again every `interval` ms (the pad's own repeat timing);
//   - once the other trigger is pressed, nothing jumps (no pending tap, no more repeats) until both are released.
// A frame gap longer than TRIGGER_JUMP_STALE_MS (the list wasn't polled: a menu, another screen) drops the state
// without a jump: a release seen only after such a gap is not a tap on this list.
#ifndef TRIGGER_JUMP_H
#define TRIGGER_JUMP_H

#include <stdbool.h>

#define TRIGGER_JUMP_STALE_MS 250

typedef struct {
	int held;			   // the trigger this hold began with: -1 L2, +1 R2, 0 none
	bool spoiled;		   // the other trigger was pressed during the hold: no jump until both are released
	bool repeating;		   // the hold reached `delay`: it jumps on its timer, not on its release
	unsigned long down_at; // when the hold began
	unsigned long next_at; // the next repeat, while repeating
	unsigned long last_at; // the previous step (0: never stepped)
} TriggerJump;

// One frame: l2 / r2 are the triggers' pressed state now, or pressed since the last step (the caller feeds "pressed ||
// just pressed", so a press and release between two steps is a hold this step and a tap the next). Returns -1 (L2:
// previous letter), +1 (R2: next), else 0.
static inline int TriggerJump_step(TriggerJump* s, bool l2, bool r2, unsigned long now, unsigned long delay,
								   unsigned long interval) {
	if (s->last_at && now - s->last_at > TRIGGER_JUMP_STALE_MS)
		*s = (TriggerJump){0};
	s->last_at = now ? now : 1;

	if (!l2 && !r2) { // both up: a clean tap jumps now
		int jump = s->held && !s->spoiled && !s->repeating ? s->held : 0;
		unsigned long last = s->last_at;
		*s = (TriggerJump){0};
		s->last_at = last;
		return jump;
	}
	if (l2 && r2) { // the combo (or both at once): nothing until both are released
		if (!s->held)
			s->held = -1; // either one: a spoiled hold never jumps
		s->spoiled = true;
		return 0;
	}
	int key = l2 ? -1 : 1;
	if (!s->held) { // a new hold
		s->held = key;
		s->spoiled = false;
		s->repeating = false;
		s->down_at = now;
		return 0;
	}
	if (s->held != key)
		s->spoiled = true; // one trigger let go as the other went down: the other was pressed during the hold
	if (s->spoiled)
		return 0;
	if (!s->repeating) {
		if (now - s->down_at < delay)
			return 0;
		s->repeating = true;
		s->next_at = s->down_at + delay + interval;
		return key;
	}
	if (now < s->next_at)
		return 0;
	while (s->next_at <= now) // one jump however late the frame, the next on the timer's own beat
		s->next_at += interval;
	return key;
}

#endif
