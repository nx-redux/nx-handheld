#include "defines.h"
#include "api.h"
#include "gfx_internal.h"
#include "audio_manager.h"
#include "utils.h"

#include <math.h>
#include <pthread.h>
#include <samplerate.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int qualityLevels[] = {
	3,
	4,
	2,
	1};

static struct SND_Context {
	int initialized;
	double frame_rate;

	int sample_rate_in;
	int sample_rate_out;

	SND_Frame* buffer;	// buf
	size_t frame_count; // buf_len

	int frame_in;	  // buf_w
	int frame_out;	  // buf_r
	int frame_filled; // max_buf_w

	int device_id; // SDL device id
} snd = {0};

#define BATCH_SIZE 100
#ifndef SAMPLES
#define SAMPLES 512 // default
#endif

static pthread_mutex_t audio_mutex = PTHREAD_MUTEX_INITIALIZER;

static void SND_audioCallback(void* userdata, uint8_t* stream, int len) {
	static bool pinned = false; // the SDL audio thread is minarch's helper: slow set under "big"
	if (!pinned) {
		pinned = true;
		PWR_pinHelperThread();
	}
	if (snd.frame_count == 0)
		return;
	if (!snd.initialized)
		LOG_error("Calling callback without audio device\n");

	int16_t* out = (int16_t*)stream;
	len /= (sizeof(int16_t) * 2);

	pthread_mutex_lock(&audio_mutex);
	while (snd.frame_out != snd.frame_in && len > 0) {
		*out++ = snd.buffer[snd.frame_out].left;
		*out++ = snd.buffer[snd.frame_out].right;
		snd.frame_out += 1;
		len -= 1;
		if (snd.frame_out >= snd.frame_count)
			snd.frame_out = 0;
	}
	pthread_mutex_unlock(&audio_mutex);

	if (len > 0)
		memset(out, 0, len * (sizeof(int16_t) * 2));
}
static void SND_resizeBuffer(void) {
	static int allocated_frames = 0; // size of snd.buffer in frames
	LOG_info("Resizing audio buffer for new frame count: %d\n", snd.frame_count);

	if (snd.frame_count == 0)
		return;

#if defined(USE_SDL2)
	SDL_LockAudioDevice(snd.device_id);
#else
	SDL_LockAudio();
#endif

	int buffer_bytes = snd.frame_count * sizeof(SND_Frame);
	pthread_mutex_lock(&audio_mutex);
	SND_Frame* resized = (SND_Frame*)realloc(snd.buffer, buffer_bytes);
	if (resized) {
		snd.buffer = resized;
		allocated_frames = snd.frame_count;
		memset(snd.buffer, 0, buffer_bytes);
	} else {
		// keep the old buffer and its size rather than dropping it (leak + NULL)
		LOG_error("Audio buffer resize to %d bytes failed\n", buffer_bytes);
		snd.frame_count = snd.buffer ? allocated_frames : 0;
	}
	snd.frame_in = 0;
	snd.frame_out = 0;
	pthread_mutex_unlock(&audio_mutex);

	LOG_info("Resized audio buffer to: %d bytes\n", buffer_bytes);

#if defined(USE_SDL2)
	SDL_UnlockAudioDevice(snd.device_id);
#else
	SDL_UnlockAudio();
#endif
}
static int soundQuality = 2;
static int resetSrcState = 0;
void SND_setQuality(int quality) {
	LOG_info("Set sound quality\n");
	soundQuality = qualityLevels[quality];
	resetSrcState = 1;
}
// Grows *buf to hold at least `count` elements of `size` bytes; returns 0 on
// allocation failure (the old buffer is kept).
static int grow_buffer(void** buf, int* cap, int count, size_t size) {
	if (count <= *cap)
		return 1;
	void* p = realloc(*buf, (size_t)count * size);
	if (!p)
		return 0;
	*buf = p;
	*cap = count;
	return 1;
}

ResampledFrames resample_audio(const SND_Frame* input_frames,
							   int input_frame_count, int input_sample_rate,
							   int output_sample_rate, double ratio) {
	int error;
	static double previous_ratio = 1.0;
	static SRC_STATE* src_state = NULL;
	// Reused across calls (one batch per call, many batches per frame)
	static float* input_buffer = NULL;
	static int input_cap = 0;
	static float* output_buffer = NULL;
	static int output_cap = 0;
	static SND_Frame* output_frames = NULL;
	static int frames_cap = 0;

	// on failure the batch is dropped (a moment of silence): exiting here
	// would kill the game without saving
	ResampledFrames resampled = {NULL, 0};
	double final_ratio = ((double)output_sample_rate / input_sample_rate) * ratio;

	if (!src_state || resetSrcState) {
		resetSrcState = 0;
		// A quality change replaces the converter: free the old one
		if (src_state)
			src_delete(src_state);
		src_state = src_new(soundQuality, 2, &error);
		if (src_state == NULL) {
			fprintf(stderr, "Error initializing SRC state: %s\n",
					src_strerror(error));
			return resampled; // tried again with the next batch
		}
		// the new converter starts at its default ratio: set ours again
		previous_ratio = 0.0;
	}

	if (previous_ratio != final_ratio) {
		if (src_set_ratio(src_state, final_ratio) != 0) {
			fprintf(stderr, "Error setting resampling ratio: %s\n",
					src_strerror(src_error(src_state)));
			return resampled;
		}
		previous_ratio = final_ratio;
	}

	int max_output_frames = (int)(input_frame_count * final_ratio + 1);

	if (!grow_buffer((void**)&input_buffer, &input_cap, input_frame_count * 2, sizeof(float)) ||
		!grow_buffer((void**)&output_buffer, &output_cap, max_output_frames * 2, sizeof(float)) ||
		!grow_buffer((void**)&output_frames, &frames_cap, max_output_frames, sizeof(SND_Frame))) {
		fprintf(stderr, "Error allocating buffers\n");
		return resampled;
	}

	for (int i = 0; i < input_frame_count; i++) {
		input_buffer[2 * i] = input_frames[i].left / 32768.0f;
		input_buffer[2 * i + 1] = input_frames[i].right / 32768.0f;
	}

	SRC_DATA src_data = {
		.data_in = input_buffer,
		.data_out = output_buffer,
		.input_frames = input_frame_count,
		.output_frames = max_output_frames,
		.src_ratio = final_ratio,
		.end_of_input = 0};

	if (src_process(src_state, &src_data) != 0) {
		fprintf(stderr, "Error resampling: %s\n",
				src_strerror(src_error(src_state)));
		return resampled;
	}

	int output_frame_count = src_data.output_frames_gen;

	for (int i = 0; i < output_frame_count; i++) {
		float left = output_buffer[2 * i];
		float right = output_buffer[2 * i + 1];

		left = fmaxf(-1.0f, fminf(1.0f, left));
		right = fmaxf(-1.0f, fminf(1.0f, right));

		output_frames[i].left = (int16_t)(left * 32767.0f);
		output_frames[i].right = (int16_t)(right * 32767.0f);
	}

	resampled.frames = output_frames;
	resampled.frame_count = output_frame_count;

	return resampled;
}

#define ROLLING_AVERAGE_WINDOW_SIZE 120
static float adjustment_history[ROLLING_AVERAGE_WINDOW_SIZE] = {0.0f};
static int adjustment_index = 0;
static float remaining_space_history[ROLLING_AVERAGE_WINDOW_SIZE] = {0.0f};
static int remaining_space_index = 0;

static float calculateBufferAdjustment(float remaining_space, float targetbuffer_over, float targetbuffer_under) {
	// for the debug window only
	remaining_space_history[remaining_space_index] = remaining_space;
	remaining_space_index = (remaining_space_index + 1) % ROLLING_AVERAGE_WINDOW_SIZE;
	float avgspace = 0.0f;
	for (int i = 0; i < ROLLING_AVERAGE_WINDOW_SIZE; ++i) {
		avgspace += remaining_space_history[i];
	}
	avgspace /= ROLLING_AVERAGE_WINDOW_SIZE;
	perf.avg_buffer_free = avgspace;

	float midpoint = (targetbuffer_over + targetbuffer_under) / 2.0f;
	perf.buffer_target = midpoint;

	float normalizedDistance;
	if (remaining_space < midpoint) {
		normalizedDistance = (midpoint - remaining_space) / (midpoint - targetbuffer_over);
	} else {
		normalizedDistance = (remaining_space - midpoint) / (targetbuffer_under - midpoint);
	}
	// tiny near the middle of the buffer (0.1%), so the pitch stays steady; the cube makes it grow to 1% only close to
	// the limits
	float adjustment = 0.001f + (0.01f - 0.001f) * pow(normalizedDistance, 3);

	if (remaining_space < midpoint) {
		adjustment = -adjustment;
	}

	adjustment_history[adjustment_index] = adjustment;
	adjustment_index = (adjustment_index + 1) % ROLLING_AVERAGE_WINDOW_SIZE;

	// Calculate the rolling average
	float rolling_average = 0.0f;
	for (int i = 0; i < ROLLING_AVERAGE_WINDOW_SIZE; ++i) {
		rolling_average += adjustment_history[i];
	}
	rolling_average /= ROLLING_AVERAGE_WINDOW_SIZE;
	return rolling_average;
}

// Free frames in the output ring. Call with audio_mutex held.
static int ringFreeLocked(void) {
	if (snd.frame_in >= snd.frame_out)
		return snd.frame_count - (snd.frame_in - snd.frame_out);
	return snd.frame_out - snd.frame_in;
}

// Publishes the ring's fill level, and holds playback until the ring has filled a little, so no underruns occur.
static void updateRingFill(float remaining_space) {
	perf.buffer_free = remaining_space;
	if (perf.buffer_free < snd.frame_count * 0.6f) {
		SND_pauseAudio(false);
	} else if (perf.buffer_free > snd.frame_count * 0.99f) { // if for some reason buffer drops below threshold again, pause it (like psx core can stop sending audio in between scenes or after fast forward etc)
		SND_pauseAudio(true);
	}
	perf.buffer_ms = ((snd.frame_count - remaining_space) / snd.sample_rate_out) * 1000.0f;
}

// Resamples `frames` at `ratio` into the output ring; returns how many resampled frames fitted.
static int pushResampled(const SND_Frame* frames, int framecount, double ratio) {
	int consumed = 0;
	int total_consumed_frames = 0;

	while (framecount > 0) {
		int amount = MIN(BATCH_SIZE, framecount);

		ResampledFrames resampled = resample_audio(
			frames + consumed, amount, snd.sample_rate_in, snd.sample_rate_out, ratio);
		consumed += amount;
		framecount -= amount;

		int written_frames = 0;
		pthread_mutex_lock(&audio_mutex);
		for (int i = 0; snd.buffer && snd.frame_count > 0 && i < resampled.frame_count; i++) {
			// full (one slot stays free)
			if ((snd.frame_in + 1) % snd.frame_count == snd.frame_out)
				break;
			snd.buffer[snd.frame_in] = resampled.frames[i];
			snd.frame_in = (snd.frame_in + 1) % snd.frame_count;
			written_frames++;
		}
		pthread_mutex_unlock(&audio_mutex);

		total_consumed_frames += written_frames;
	}

	return total_consumed_frames;
}

size_t SND_batchSamples(const SND_Frame* frames, size_t frame_count) {
	double ratio = 1.0;

	if (snd.frame_count <= 0) {
		snd.frame_count = 4096; // audio not set up yet
	}

	pthread_mutex_lock(&audio_mutex);
	if (snd.frame_in < 0 || snd.frame_in >= snd.frame_count) {
		snd.frame_in = 0;
	}

	if (snd.frame_out < 0 || snd.frame_out >= snd.frame_count) {
		snd.frame_out = 0;
	}

	float remaining_space = ringFreeLocked();
	pthread_mutex_unlock(&audio_mutex);
	updateRingFill(remaining_space);

	// do some checks
	double measured_fps = GFX_getMeasuredFps();
	if (measured_fps <= 0.0 || !isfinite(measured_fps)) {
		measured_fps = 0.01;
	}
	if (!isfinite(snd.frame_rate) || snd.frame_rate <= 0.0f) {
		snd.frame_rate = 60.0f;
	}

	float bufferadjustment = calculateBufferAdjustment(remaining_space, snd.frame_count * 0.2, snd.frame_count * 0.8);

	if (!isfinite(bufferadjustment)) {
		bufferadjustment = 0.0f;
	}

	float safe_ratio = (float)(snd.frame_rate / measured_fps);
	if (!isfinite(safe_ratio)) {
		safe_ratio = 1.0f;
	}

	ratio = safe_ratio + bufferadjustment;

	if (!isfinite(ratio)) {
		ratio = 1.0;
	}

	// limit ratio so it wont go crazy for some reason
	if (ratio > 1.5)
		ratio = 1.5;
	else if (ratio < 0.5)
		ratio = 0.5;

	perf.ratio = ratio;

	return pushResampled(frames, (int)frame_count, ratio);
}

enum {
	SND_FF_ON_TIME,
	SND_FF_LATE,
	SND_FF_VERY_LATE
};

float SND_bufferOccupancy(void) {
	if (snd.frame_count <= 0)
		return 0.0f;
	pthread_mutex_lock(&audio_mutex);
	int used = snd.frame_in - snd.frame_out;
	if (used < 0)
		used += snd.frame_count;
	pthread_mutex_unlock(&audio_mutex);
	return (float)used / snd.frame_count;
}
size_t SND_batchSamples_fixed_rate(const SND_Frame* frames, size_t frame_count) {
	static int current_mode = SND_FF_ON_TIME;
	double ratio = 1.0;

	pthread_mutex_lock(&audio_mutex);
	float remaining_space = ringFreeLocked();
	pthread_mutex_unlock(&audio_mutex);
	updateRingFill(remaining_space);

	float occupancy = (float)(snd.frame_count - perf.buffer_free) / snd.frame_count;
	switch (current_mode) {
	case SND_FF_ON_TIME:
		if (occupancy > 0.65) {
			current_mode = SND_FF_LATE;
		}
		break;
	case SND_FF_LATE:
		if (occupancy > 0.85) {
			current_mode = SND_FF_VERY_LATE;
		} else if (occupancy < 0.25) {
			current_mode = SND_FF_ON_TIME;
		}
		break;
	case SND_FF_VERY_LATE:
		if (occupancy < 0.50) {
			current_mode = SND_FF_LATE;
		}
		break;
	}

	switch (current_mode) {
	case SND_FF_ON_TIME:
		ratio = 1.0;
		break;
	case SND_FF_LATE:
		ratio = 0.995;
		break;
	case SND_FF_VERY_LATE:
		// just drop the audio if its too late cause its never gonna catch up in fast forward
		return 0;
	default:
		ratio = 1.0;
	}
	perf.ratio = ratio;

	return pushResampled(frames, (int)frame_count, ratio);
}


void SND_init(double sample_rate, double frame_rate) {
	LOG_info("SND_init\n");
	if (SDL_WasInit(SDL_INIT_AUDIO))
		LOG_error("SND_init: already initialized\n");
	perf.req_fps = frame_rate;
	SDL_InitSubSystem(SDL_INIT_AUDIO);

	GFX_resetFpsCounter();

#if defined(USE_SDL2)
	LOG_info("Available audio drivers:\n");
	for (int i = 0; i < SDL_GetNumAudioDrivers(); i++) {
		LOG_info("- %s\n", SDL_GetAudioDriver(i));
	}
	LOG_info("Current audio driver: %s\n", SDL_GetCurrentAudioDriver());

	LOG_info("Available audio devices:\n");
	for (int i = 0; i < SDL_GetNumAudioDevices(0); i++) {
		LOG_info("- %s\n", SDL_GetAudioDeviceName(i, 0));
	}
#endif

	// a core may push audio from its own thread (DCX's flycast) while the
	// main thread resets audio: swap the state under the lock it writes under
	pthread_mutex_lock(&audio_mutex);
	memset(&snd, 0, sizeof(struct SND_Context));
	pthread_mutex_unlock(&audio_mutex);
	snd.frame_rate = frame_rate;

	SDL_AudioSpec spec_in;
	SDL_AudioSpec spec_out;

	// Open at the sink's preferred rate (audiomon-published); minarch's own
	// libsamplerate path handles core->device conversion, so ALSA plug never
	// linear-resamples. The BT max-rate cap is applied at publish time.
	spec_in.freq = AudioMgr_pickRate(sample_rate);
	spec_in.format = AUDIO_S16;
	spec_in.channels = 2;
	spec_in.samples = SAMPLES;
	spec_in.callback = SND_audioCallback;

#if defined(USE_SDL2)
	snd.device_id = SDL_OpenAudioDevice(NULL, 0, &spec_in, &spec_out, SDL_AUDIO_ALLOW_ANY_CHANGE);
	if (snd.device_id <= 0) {
		LOG_info("SDL_OpenAudioDevice error: %s\n", SDL_GetError());
		if (SDL_OpenAudio(&spec_in, &spec_out) < 0) {
			LOG_info("SDL_OpenAudio error: %s\n", SDL_GetError());
			SDL_QuitSubSystem(SDL_INIT_AUDIO);
			return;
		}
	}
#else
	if (SDL_OpenAudio(&spec_in, &spec_out) < 0) {
		LOG_info("SDL_OpenAudio error: %s\n", SDL_GetError());
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
		return;
	}
	snd.device_id = 1;
#endif

	LOG_info("We now have audio device #%d\n", snd.device_id);

	snd.frame_count = ((float)spec_out.freq / SCREEN_FPS) * 8; // eight screen frames of output
	perf.buffer_size = snd.frame_count;
	snd.sample_rate_in = sample_rate;
	snd.sample_rate_out = spec_out.freq;
	perf.samplerate_in = snd.sample_rate_in;
	perf.samplerate_out = snd.sample_rate_out;

	SND_resizeBuffer();

	// start with audiodevice paused so buffer can fill a little, snd_batchsamples will unpause it
	SND_pauseAudio(true);
	LOG_info("sample rate: %i (req) %i (rec) [samples %i]\n", snd.sample_rate_in, snd.sample_rate_out, SAMPLES);
	snd.initialized = 1;
}

void SND_quit(void) {
	if (!snd.initialized) {
		LOG_warn("Skipping SND teardown, not initialized.\n");
		return;
	}

	SND_pauseAudio(true);

#if defined(USE_SDL2)
	SDL_CloseAudioDevice(snd.device_id);
#else
	SDL_CloseAudio();
#endif

	SDL_QuitSubSystem(SDL_INIT_AUDIO);
	if (SDL_WasInit(SDL_INIT_AUDIO))
		LOG_error("SND_quit: failed to quit audio!!\n");
	LOG_debug("SND_quit: quit audio!!\n");
	pthread_mutex_lock(&audio_mutex);
	snd.initialized = 0;
	if (snd.buffer) {
		free(snd.buffer);
		snd.buffer = NULL;
	}
	pthread_mutex_unlock(&audio_mutex);
}

// Weak reference: resolves to NULL if -lasound is not linked.
extern int snd_config_update_free_global(void) __attribute__((weak));

void SND_flushALSAConfig(void) {
	if (snd_config_update_free_global)
		snd_config_update_free_global();
}

void SND_resetAudio(double sample_rate, double frame_rate) {
	/* PLAT_overrideMute is a global codec mute used only for idle amplifier
	 * pop protection. Never apply it while the music owner has an open PCM;
	 * doing so silences the independent gameplay/music mix. */
	if (!AudioMgr_isMusicAudioOpen())
		PLAT_overrideMute(1);
	SND_quit();
	SND_flushALSAConfig();
	SND_init(sample_rate, frame_rate);
}

void SND_pauseAudio(bool paused) {
#if defined(USE_SDL2)
	SDL_PauseAudioDevice(snd.device_id, paused);
#else
	SDL_PauseAudio(paused);
#endif
}

void SND_reinitAfterSleep(void) {
	SND_resetAudio(snd.sample_rate_in, snd.frame_rate);
}
