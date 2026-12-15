// TriggerJump (nextui/trigger_jump.h): L2 / R2's letter jump, kept clear of the L2 + R2 screenshot combo.
#include "../../nextui/trigger_jump.h"
#include <stdio.h>
#include <string.h>

#define DELAY 300
#define INTERVAL 100
#define FRAME 16

static int fails = 0;

static void check(bool ok, const char* what) {
	printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		fails++;
}

// Steps one frame at a time from `from` up to (not including) `to` with the given pad state; returns the frames'
// summed jumps and counts them into *n (when given).
static int run(TriggerJump* s, bool l2, bool r2, unsigned long from, unsigned long to, int* n) {
	int sum = 0;
	for (unsigned long t = from; t < to; t += FRAME) {
		int j = TriggerJump_step(s, l2, r2, t, DELAY, INTERVAL);
		sum += j;
		if (j && n)
			(*n)++;
	}
	return sum;
}

int main(void) {
	TriggerJump s;
	int n;

	// tap L2 alone: nothing on the press, one jump back on the release
	memset(&s, 0, sizeof(s));
	n = 0;
	check(run(&s, false, false, 1000, 1032, &n) == 0, "idle: no jump");
	check(run(&s, true, false, 1032, 1112, &n) == 0 && n == 0, "L2 held 80 ms: no jump yet");
	check(TriggerJump_step(&s, false, false, 1112, DELAY, INTERVAL) == -1, "L2 released: one jump back");
	check(TriggerJump_step(&s, false, false, 1128, DELAY, INTERVAL) == 0, "after the release: no more");

	// tap R2 alone: one jump forward
	memset(&s, 0, sizeof(s));
	run(&s, false, true, 1000, 1064, NULL);
	check(TriggerJump_step(&s, false, false, 1064, DELAY, INTERVAL) == 1, "R2 tap: one jump forward");

	// L2 then R2 within 300 ms (the screenshot combo): no jump at all, whatever is released first
	memset(&s, 0, sizeof(s));
	n = 0;
	run(&s, true, false, 1000, 1150, &n);
	run(&s, true, true, 1150, 1400, &n);
	run(&s, false, true, 1400, 1450, &n); // L2 up first
	run(&s, false, false, 1450, 1500, &n);
	check(n == 0, "L2 then R2 within 300 ms: no jump");
	memset(&s, 0, sizeof(s));
	n = 0;
	run(&s, true, false, 1000, 1150, &n);
	run(&s, true, true, 1150, 1400, &n);
	run(&s, true, false, 1400, 1800, &n); // R2 up first, L2 held on past the delay
	run(&s, false, false, 1800, 1850, &n);
	check(n == 0, "L2 then R2, R2 released first and L2 held on: no jump until both are released");
	// both up: the next tap works again
	run(&s, true, false, 1850, 1900, &n);
	check(TriggerJump_step(&s, false, false, 1900, DELAY, INTERVAL) == -1, "after the combo: a tap jumps again");

	// L2 held alone 450 ms: a jump at 300 ms, then the repeat at 400 ms; none on the release
	memset(&s, 0, sizeof(s));
	n = 0;
	int first = -1;
	for (unsigned long t = 1000; t < 1450; t += 10) {
		int j = TriggerJump_step(&s, true, false, t, DELAY, INTERVAL);
		if (j) {
			check(j == -1, "held L2 jumps back");
			if (first < 0)
				first = (int)(t - 1000);
			n++;
		}
	}
	check(first == 300, "held L2: the first jump at 300 ms");
	check(n == 2, "held L2 450 ms: jumps at 300 and 400 ms");
	check(TriggerJump_step(&s, false, false, 1450, DELAY, INTERVAL) == 0, "held L2 released: no extra jump");

	// L2 held 400 ms, then R2: no further jumps after R2, nor on the releases
	memset(&s, 0, sizeof(s));
	n = 0;
	for (unsigned long t = 1000; t < 1400; t += 10)
		if (TriggerJump_step(&s, true, false, t, DELAY, INTERVAL))
			n++;
	check(n == 1, "L2 held 400 ms: one jump (300 ms) before R2");
	n = 0;
	run(&s, true, true, 1400, 1900, &n);
	run(&s, true, false, 1900, 2300, &n);
	run(&s, false, false, 2300, 2350, &n);
	check(n == 0, "after R2: no further jumps");

	// a gap in the polling (a menu over the list) drops a hold: its release after the gap is no tap
	memset(&s, 0, sizeof(s));
	run(&s, true, false, 1000, 1050, NULL);
	check(TriggerJump_step(&s, false, false, 2000, DELAY, INTERVAL) == 0, "release seen after a gap: no jump");
	run(&s, true, false, 2016, 2050, NULL);
	check(TriggerJump_step(&s, false, false, 2050, DELAY, INTERVAL) == -1, "the next tap after the gap jumps");

	// a long frame while repeating: one jump, the timer kept on its beat
	memset(&s, 0, sizeof(s));
	n = 0;
	run(&s, false, true, 1000, 1310, &n); // the 300 ms jump (at 1304)
	check(n == 1, "held R2: first jump");
	check(TriggerJump_step(&s, false, true, 1520, DELAY, INTERVAL) == 1, "a 210 ms late frame: one jump");
	check(TriggerJump_step(&s, false, true, 1530, DELAY, INTERVAL) == 0, "no catch-up burst");
	check(TriggerJump_step(&s, false, true, 1600, DELAY, INTERVAL) == 1, "the next on the 100 ms beat");

	// a press and release inside one step (an idle 100 ms frame): the caller feeds "pressed || just pressed", so the
	// step sees a hold; the next step (both up) jumps once
	memset(&s, 0, sizeof(s));
	run(&s, false, false, 1000, 1100, NULL);
	bool is_pressed = false, just_pressed = true; // R2 went down and up since the last poll
	check(TriggerJump_step(&s, false, is_pressed || just_pressed, 1100, DELAY, INTERVAL) == 0,
		  "press and release within one step: no jump on that step");
	check(TriggerJump_step(&s, false, false, 1200, DELAY, INTERVAL) == 1,
		  "press and release within one step: one jump on the next step");
	check(TriggerJump_step(&s, false, false, 1300, DELAY, INTERVAL) == 0,
		  "press and release within one step: no second jump");

	if (fails) {
		printf("test_trigger_jump: %d FAILED\n", fails);
		return 1;
	}
	printf("test_trigger_jump: ok\n");
	return 0;
}
