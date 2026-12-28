// Host-compiled unit test for spk_guard.c (no device toolchain).
// Build & run:
//   cc -I. spk_guard.c tests/test_spk_guard.c -o /tmp/test_spk_guard && /tmp/test_spk_guard
#include <assert.h>
#include <stdio.h>
#include "../spk_guard.h"

#define DAC 34 // a representative user "DAC Volume" level

// The guard with a 50 ms poll and a DAC, applied as audiomon.c does.
typedef struct {
	SpkGuard g;
	int dac;			// "DAC Volume"
	int user;			// the user's level
	int external;		// sink is Bluetooth/USB: the restore writes saved_dac
	int mute_fails;		// the write of 0 is refused
	int live_amp_on;	// amp switched on into a live DAC
	int muted_after_on; // DAC muted again once the amp was on
	long long t_amp_on;
} Sim;

static void sim_init(Sim* s, int user) {
	*s = (Sim){.dac = user, .user = user, .t_amp_on = -1};
	spk_guard_init(&s->g);
	assert(spk_guard_step(&s->g, 0, s->dac, -50) == SPK_GUARD_AMP_OFF);
}

static void sim_key(Sim* s, int level) {
	s->user = s->dac = level;
}

static void sim_poll(Sim* s, int pm, long long t) {
	switch (spk_guard_step(&s->g, pm, s->dac, t)) {
	case SPK_GUARD_DAC_MUTE:
		if (s->g.amp_on == 1)
			s->muted_after_on = 1;
		if (!s->mute_fails)
			s->dac = 0;
		break;
	case SPK_GUARD_AMP_ON:
		s->t_amp_on = t;
		if (s->dac > 0)
			s->live_amp_on = 1;
		break;
	case SPK_GUARD_DAC_RESTORE:
		s->dac = s->external ? s->g.saved_dac : s->user;
		break;
	default:
		break;
	}
}

// Codec on from 0 to t_off, keys[i] pressed at t_key + i * gap, polls every 50 ms
// starting at `phase`. Ends well after the sequence.
static void sim_run(Sim* s, int phase, const int* keys, int nkeys, int t_key, int gap, int t_off) {
	int k = 0;
	for (int t = 0; t < 2000; t++) {
		if (k < nkeys && t == t_key + k * gap)
			sim_key(s, keys[k++]);
		if (t % 50 == phase)
			sim_poll(s, t < t_off, t);
	}
	assert(k == nkeys);
}

#define ALWAYS_ON 100000

static void test_volume_change_in_window(void) {
	for (int phase = 0; phase < 50; phase += 7) {
		Sim s;

		// No key: as before, amp on 350 ms after the mute.
		sim_init(&s, DAC);
		sim_run(&s, phase, NULL, 0, 0, 0, ALWAYS_ON);
		assert(s.dac == DAC && s.g.amp_on == 1 && !s.live_amp_on);
		assert(s.t_amp_on == phase + 350);

		// Three quick steps up from 0 end on the last level.
		for (int gap = 60; gap <= 240; gap += 20) {
			sim_init(&s, 0);
			sim_run(&s, phase, (const int[]){9, 19, 28}, 3, 100, gap, ALWAYS_ON);
			assert(s.dac == 28 && s.g.amp_on == 1);
			assert(!s.live_amp_on && !s.muted_after_on);
		}

		for (int t = phase + 1; t < phase + 500; t += 9) {
			// One change anywhere in the window.
			sim_init(&s, DAC);
			sim_run(&s, phase, (const int[]){20}, 1, t, 0, ALWAYS_ON);
			assert(s.dac == 20 && s.g.amp_on == 1);
			assert(!s.live_amp_on && !s.muted_after_on);

			// Down to 0, or an OSD mute: stays silent, amp off.
			sim_init(&s, DAC);
			sim_run(&s, phase, (const int[]){0}, 1, t, 0, ALWAYS_ON);
			assert(s.dac == 0 && s.g.amp_on == 0);

			// A change, then the codec powers down inside the window.
			sim_init(&s, DAC);
			sim_run(&s, phase, (const int[]){20}, 1, t, 0, t + 60);
			assert(s.dac == 20 && s.g.amp_on == 0);
		}
	}
}

static void test_remute_while_muting(void) {
	// The re-mute saves the new level and leaves the timer alone.
	SpkGuard g;
	spk_guard_init(&g);
	assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF);
	assert(spk_guard_step(&g, 1, DAC, 100) == SPK_GUARD_DAC_MUTE);
	assert(spk_guard_step(&g, 1, 20, 100 + 300) == SPK_GUARD_DAC_MUTE);
	assert(g.saved_dac == 20 && g.t_mute_ms == 100 && g.phase == SPK_PHASE_MUTING);
	// Settle reached with a live DAC: mute first, amp on at the next poll.
	assert(spk_guard_step(&g, 1, 25, 100 + 350) == SPK_GUARD_DAC_MUTE);
	assert(spk_guard_step(&g, 1, 0, 100 + 400) == SPK_GUARD_AMP_ON);
	// The amp is on: a new level is audible at once, not muted again.
	assert(spk_guard_step(&g, 1, 30, 100 + 450) == SPK_GUARD_NONE);
	assert(spk_guard_step(&g, 1, 30, 100 + 550) == SPK_GUARD_DAC_RESTORE);

	// On Bluetooth/USB the restore uses the level saved by the re-mute.
	Sim s;
	sim_init(&s, DAC);
	s.external = 1;
	sim_run(&s, 0, (const int[]){20}, 1, 120, 0, ALWAYS_ON);
	assert(s.dac == 20 && s.g.amp_on == 1);
}

static void test_mute_write_fails(void) {
	// The DAC never reads 0: the amp still comes on, when the limit is reached.
	Sim s;
	sim_init(&s, DAC);
	s.mute_fails = 1;
	sim_run(&s, 0, NULL, 0, 0, 0, ALWAYS_ON);
	assert(s.g.amp_on == 1 && s.dac == DAC);
	assert(s.t_amp_on == SPK_GUARD_SETTLE_MS + SPK_GUARD_REMUTE_MS);
}

int main(void) {
	test_volume_change_in_window();
	test_remute_while_muting();
	test_mute_write_fails();

	// --- initial: force the amp muted, don't touch the DAC ---
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF);
		assert(g.amp_on == 0);
		// Idle, codec off: nothing.
		assert(spk_guard_step(&g, 0, DAC, 50) == SPK_GUARD_NONE);
		assert(spk_guard_step(&g, 0, DAC, 5000) == SPK_GUARD_NONE);
	}

	// --- full cycle: DAC_MUTE -> AMP_ON@>=350 -> DAC_RESTORE@>=+150 -> AMP_OFF -
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF); // baseline
		// Stream opens, codec powers up (real volume): mute the DAC first.
		assert(spk_guard_step(&g, 1, DAC, 100) == SPK_GUARD_DAC_MUTE);
		// DAC now reads 0 (we muted it) — must not be mistaken for the user's 0.
		assert(spk_guard_step(&g, 1, 0, 100 + 349) == SPK_GUARD_NONE);
		// Settle reached: enable the amp into the muted DAC.
		assert(spk_guard_step(&g, 1, 0, 100 + 350) == SPK_GUARD_AMP_ON);
		assert(g.amp_on == 1);
		// Amp not yet settled: still muted.
		assert(spk_guard_step(&g, 1, 0, 100 + 350 + 149) == SPK_GUARD_NONE);
		// Amp settled: restore the saved volume in one write.
		assert(spk_guard_step(&g, 1, 0, 100 + 350 + 150) == SPK_GUARD_DAC_RESTORE);
		// Active: DAC now at the user level again, nothing to do.
		assert(spk_guard_step(&g, 1, DAC, 100 + 900) == SPK_GUARD_NONE);
		assert(spk_guard_step(&g, 1, DAC, 100 + 1500) == SPK_GUARD_NONE);
		// Stream closes: codec powers down -> force the amp off.
		assert(spk_guard_step(&g, 0, DAC, 100 + 1600) == SPK_GUARD_AMP_OFF);
		assert(g.amp_on == 0);
		assert(spk_guard_step(&g, 0, DAC, 100 + 1650) == SPK_GUARD_NONE);
	}

	// --- boot-prime blip (pm on 100 ms, off): DAC_MUTE then DAC_RESTORE only ---
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF);
		assert(spk_guard_step(&g, 1, DAC, 1000) == SPK_GUARD_DAC_MUTE);
		assert(spk_guard_step(&g, 1, 0, 1050) == SPK_GUARD_NONE); // 50 ms in
		// Powers down before the settle: restore the DAC, never enabled the amp.
		assert(spk_guard_step(&g, 0, 0, 1100) == SPK_GUARD_DAC_RESTORE);
		assert(g.amp_on == 0); // amp stayed off the whole time
		assert(spk_guard_step(&g, 0, DAC, 1150) == SPK_GUARD_NONE);
	}

	// --- power-down during AMP_ON_WAIT: AMP_OFF then DAC_RESTORE both emitted --
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF);
		assert(spk_guard_step(&g, 1, DAC, 100) == SPK_GUARD_DAC_MUTE);
		assert(spk_guard_step(&g, 1, 0, 100 + 350) == SPK_GUARD_AMP_ON);
		// Codec drops before the unmute window: amp off first (DAC still muted).
		assert(spk_guard_step(&g, 0, 0, 100 + 400) == SPK_GUARD_AMP_OFF);
		// Next poll: restore the DAC so it is never left muted.
		assert(spk_guard_step(&g, 0, 0, 100 + 450) == SPK_GUARD_DAC_RESTORE);
		assert(spk_guard_step(&g, 0, DAC, 100 + 500) == SPK_GUARD_NONE);
	}

	// --- volume 0 at power-up: nothing until dac>0, then the full sequence ---
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, 0, 0) == SPK_GUARD_AMP_OFF);
		// Codec powers up but the user's volume is 0: stay muted (hiss kill).
		assert(spk_guard_step(&g, 1, 0, 100) == SPK_GUARD_NONE);
		assert(spk_guard_step(&g, 1, 0, 100 + 500) == SPK_GUARD_NONE);
		// User raises the volume mid-stream: run the silent enable sequence.
		assert(spk_guard_step(&g, 1, DAC, 2000) == SPK_GUARD_DAC_MUTE);
		assert(spk_guard_step(&g, 1, 0, 2000 + 350) == SPK_GUARD_AMP_ON);
		assert(spk_guard_step(&g, 1, 0, 2000 + 500) == SPK_GUARD_DAC_RESTORE);
		assert(spk_guard_step(&g, 1, DAC, 2000 + 700) == SPK_GUARD_NONE);
	}

	// --- volume set to 0 while ACTIVE: AMP_OFF, then dac>0 re-runs the sequence -
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF);
		assert(spk_guard_step(&g, 1, DAC, 100) == SPK_GUARD_DAC_MUTE);
		assert(spk_guard_step(&g, 1, 0, 100 + 350) == SPK_GUARD_AMP_ON);
		assert(spk_guard_step(&g, 1, 0, 100 + 500) == SPK_GUARD_DAC_RESTORE);
		assert(spk_guard_step(&g, 1, DAC, 100 + 700) == SPK_GUARD_NONE); // ACTIVE
		// User drops volume to 0: mute the amp to kill the hiss.
		assert(spk_guard_step(&g, 1, 0, 100 + 800) == SPK_GUARD_AMP_OFF);
		assert(spk_guard_step(&g, 1, 0, 100 + 850) == SPK_GUARD_NONE); // idle, muted
		// User raises it again: full silent enable sequence once more.
		assert(spk_guard_step(&g, 1, DAC, 100 + 900) == SPK_GUARD_DAC_MUTE);
		assert(spk_guard_step(&g, 1, 0, 100 + 900 + 350) == SPK_GUARD_AMP_ON);
		assert(spk_guard_step(&g, 1, 0, 100 + 900 + 500) == SPK_GUARD_DAC_RESTORE);
	}

	// --- read errors (-1) hold state ---
	{
		SpkGuard g;
		spk_guard_init(&g);
		// pm error before any valid read: no forced state.
		assert(spk_guard_step(&g, -1, DAC, 0) == SPK_GUARD_NONE);
		assert(spk_guard_step(&g, 0, DAC, 10) == SPK_GUARD_AMP_OFF);
		assert(spk_guard_step(&g, 1, DAC, 100) == SPK_GUARD_DAC_MUTE);
		// pm error mid power-up must not advance/reset the settle timer.
		assert(spk_guard_step(&g, -1, 0, 200) == SPK_GUARD_NONE);
		assert(spk_guard_step(&g, 1, 0, 100 + 350) == SPK_GUARD_AMP_ON);
		assert(spk_guard_step(&g, 1, 0, 100 + 500) == SPK_GUARD_DAC_RESTORE);
		// A DAC read error while ACTIVE must not be treated as volume 0.
		assert(spk_guard_step(&g, 1, -1, 100 + 700) == SPK_GUARD_NONE);
		assert(spk_guard_step(&g, 1, DAC, 100 + 800) == SPK_GUARD_NONE);
	}

	// --- repeated cycles: one full quartet per power cycle ---
	{
		SpkGuard g;
		spk_guard_init(&g);
		assert(spk_guard_step(&g, 0, DAC, 0) == SPK_GUARD_AMP_OFF);
		long long t = 0;
		for (int cycle = 0; cycle < 3; cycle++) {
			t += 1000;
			assert(spk_guard_step(&g, 1, DAC, t) == SPK_GUARD_DAC_MUTE);
			assert(spk_guard_step(&g, 1, 0, t + 200) == SPK_GUARD_NONE);
			assert(spk_guard_step(&g, 1, 0, t + 350) == SPK_GUARD_AMP_ON);
			assert(spk_guard_step(&g, 1, 0, t + 450) == SPK_GUARD_NONE);
			assert(spk_guard_step(&g, 1, 0, t + 500) == SPK_GUARD_DAC_RESTORE);
			assert(spk_guard_step(&g, 1, DAC, t + 600) == SPK_GUARD_NONE);
			t += 800;
			assert(spk_guard_step(&g, 0, DAC, t) == SPK_GUARD_AMP_OFF);
			assert(spk_guard_step(&g, 0, DAC, t + 50) == SPK_GUARD_NONE);
		}
	}

	printf("test_spk_guard: all tests passed\n");
	return 0;
}
