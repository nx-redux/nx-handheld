#ifndef MA_SAVE_SETTLE_H
#define MA_SAVE_SETTLE_H
// Decides when the save RAM is written to the card during play: once the game
// changed it and then left it alone. Kept free of minarch globals so the host
// test (tests/test_save_settle.c) can cover it.
#include <stdbool.h>
#include <stdint.h>

// Longer than a game takes over one save. A game that uses its save RAM as scratch
// memory only reaches it when it sits still, e.g. in its own pause screen.
#define SAVE_SETTLE_MS 10000
// Twice the time between two checks (SAVE_FLUSH_CHECK_MS): in a longer gap the game
// did not run.
#define SAVE_SETTLE_GAP_MS 4000

typedef struct {
	bool started;	// the baseline is recorded
	bool changed;	// by the game, since the baseline
	bool failed;	// writing `hash` failed
	uint64_t hash;	// at the last check
	uint32_t since; // start of the wait, ms
} SaveSettle;		// zero-initialised = fresh

// Call with the save RAM's current hash. The first call records the baseline
// (the save as it was at launch). Returns true when the save should be written
// now: the game changed it since the baseline, it has then stayed the same for
// SAVE_SETTLE_MS, is not already on the card (on_card), and is not the content
// whose write failed. A save that changes and then returns to the baseline follows
// the same rule: it is due only when on_card is false. now_ms may wrap.
bool SaveSettle_due(SaveSettle* s, uint64_t hash, uint32_t now_ms, bool on_card);

// Call before SaveSettle_due with the time since the previous check. A frozen game
// may be halfway through a save, so time it did not run must not count as settled:
// a gap over SAVE_SETTLE_GAP_MS restarts the wait.
void SaveSettle_gap(SaveSettle* s, uint32_t gap_ms, uint32_t now_ms);

// A write of this content failed: do not ask again until the save changes.
void SaveSettle_failed(SaveSettle* s, uint64_t hash);

// The frontend, not the game, put this content in the save RAM (a loaded state):
// it is the new baseline, so nothing is due until the game changes it.
void SaveSettle_rebase(SaveSettle* s, uint64_t hash, uint32_t now_ms);
#endif
