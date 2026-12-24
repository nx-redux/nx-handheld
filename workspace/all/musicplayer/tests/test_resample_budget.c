// Host unit test for Player_resampleInputBudget (player.h). For every source
// rate / output rate / playback speed the player supports, a decoded chunk must
// resample into the 72000-frame output buffer with room left for what
// libsamplerate can add on top of it, so the resampler always takes the whole
// chunk: what is decoded is what gets resampled and played.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "player.h"

// Mirrors of player_resample_thread.c's stream thread sizes.
#define CHUNK_FRAMES 24000
#define OUT_CAP (CHUNK_FRAMES * 3)

// libsamplerate SINC_BEST_QUALITY when upsampling: coeff_half_len 340239 over
// index_inc 2381 = 143 source frames held back by the filter, plus one frame of
// rounding on each side.
#define SINC_BEST_TAIL 145

static const int source_rates[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000};
static const int output_rates[] = {44100, 48000};
static const double speeds[] = {0.5, 0.75, 1.0, 1.25, 1.5, 2.0};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

// The most output frames one resampler call can emit for this much input.
static double worst_output(size_t input_frames, double ratio) {
	return ceil(((double)input_frames + SINC_BEST_TAIL) * ratio);
}

static void test_chunk_always_fits(void) {
	for (size_t s = 0; s < COUNT(source_rates); s++)
		for (size_t o = 0; o < COUNT(output_rates); o++)
			for (size_t v = 0; v < COUNT(speeds); v++) {
				double ratio = (double)output_rates[o] / source_rates[s] / speeds[v];
				size_t chunk = Player_resampleInputBudget(CHUNK_FRAMES, OUT_CAP, ratio, 0);
				assert(chunk >= 1 && chunk <= CHUNK_FRAMES);
				assert(worst_output(chunk, ratio) <= OUT_CAP);
				// No needless shrinking: where a full chunk fits, it is used.
				if (worst_output(CHUNK_FRAMES, ratio) <= OUT_CAP)
					assert(chunk == CHUNK_FRAMES);
			}
}

// Shrunk chunks must still fill most of the output buffer, or decoding falls
// behind playback.
static void test_chunk_not_too_small(void) {
	for (size_t s = 0; s < COUNT(source_rates); s++)
		for (size_t o = 0; o < COUNT(output_rates); o++)
			for (size_t v = 0; v < COUNT(speeds); v++) {
				double ratio = (double)output_rates[o] / source_rates[s] / speeds[v];
				size_t chunk = Player_resampleInputBudget(CHUNK_FRAMES, OUT_CAP, ratio, 0);
				if (chunk < CHUNK_FRAMES)
					assert(chunk * ratio >= OUT_CAP * 0.9);
			}
}

// Frames the resampler held back last call are counted against the next chunk.
static void test_leftover_reduces_chunk(void) {
	double ratio = 48000.0 / 8000.0 / 0.5; // 12, the steepest supported ratio
	size_t none = Player_resampleInputBudget(CHUNK_FRAMES, OUT_CAP, ratio, 0);
	size_t some = Player_resampleInputBudget(CHUNK_FRAMES, OUT_CAP, ratio, 1000);
	assert(some == none - 1000);
	assert(worst_output(some + 1000, ratio) <= OUT_CAP);
	// A leftover larger than the buffer can take still lets one frame through,
	// because an empty read means end of file to the decode thread.
	assert(Player_resampleInputBudget(CHUNK_FRAMES, OUT_CAP, ratio, OUT_CAP) == 1);
}

static void test_downsampling_uses_full_chunk(void) {
	assert(Player_resampleInputBudget(CHUNK_FRAMES, OUT_CAP, 44100.0 / 96000.0 / 2.0, 0) == CHUNK_FRAMES);
}

int main(void) {
	test_chunk_always_fits();
	test_chunk_not_too_small();
	test_leftover_reduces_chunk();
	test_downsampling_uses_full_chunk();
	printf("test_resample_budget: OK\n");
	return 0;
}
