// audiomon_quiet.h — keeps the speaker quiet while a USB headset comes back after deep sleep.
//
// The tg5040 kernel powers the USB port 5 s after waking. Until then the headset looks unplugged, and games played on the
// speaker. Times in ms. Host test: tests/test_audiomon_quiet.c
#ifndef AUDIOMON_QUIET_H
#define AUDIOMON_QUIET_H

#include <stdbool.h>

#define QUIET_WAKE_WINDOW_MS 3000 // lost this soon after waking: because of the sleep
#define QUIET_WAIT_MS 6500		  // it needs about 5.4 s

typedef struct {
	bool active;
	bool started; // slept is known
	bool woke;	  // woke_at is known
	long long slept;
	long long woke_at;
	long long until;
} Quiet;

// Call on every pass of the main loop. slept = total time in deep sleep (CLOCK_BOOTTIME - CLOCK_MONOTONIC)
static inline void quiet_tick(Quiet* q, long long now, long long slept) {
	if (q->started && slept - q->slept > 500) {
		q->woke = true;
		q->woke_at = now;
		if (q->active)
			q->until = now + QUIET_WAIT_MS; // slept again while waiting
	}
	q->started = true;
	q->slept = slept;
}

// The headset is gone. True: keep the speaker quiet for now.
static inline bool quiet_begin(Quiet* q, long long now) {
	if (!q->woke || now - q->woke_at > QUIET_WAKE_WINDOW_MS)
		return false;
	q->active = true;
	q->until = now + QUIET_WAIT_MS;
	return true;
}

static inline bool quiet_expired(const Quiet* q, long long now) {
	return q->active && now >= q->until;
}

#endif
