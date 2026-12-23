// The decode thread: reads the open decoder, resamples to the device rate and fills
// the ring buffer.
#include "player_internal.h"
#include "api.h"
#include "settings.h"
#include <samplerate.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Decode chunk size (~0.5 seconds at 48kHz)
#define DECODE_CHUNK_FRAMES 24000

void discard_stream_resources(void) {
	stream_decoder_close(&player.stream_decoder);
	if (player.stream_buffer.buffer)
		circular_buffer_free(&player.stream_buffer);
	if (player.resampler) {
		src_delete((SRC_STATE*)player.resampler);
		player.resampler = NULL;
	}
	if (player.resample_leftover) {
		free(player.resample_leftover);
		player.resample_leftover = NULL;
	}
	player.resample_leftover_count = 0;
	player.resample_leftover_capacity = 0;
}

// ============ STREAMING RESAMPLER ============

// Persistent scratch for resample_chunk, grown to the largest size seen, so the
// decode hot path doesn't malloc/free a few KB every chunk. Only the single
// stream decode thread calls resample_chunk, so no locking is needed. Freed in
// Player_quit.
float* rs_float_in = NULL;
size_t rs_float_in_cap = 0; // capacity in floats
float* rs_float_out = NULL;
size_t rs_float_out_cap = 0;

// Output frames per source frame. Dividing by speed: >1.0 speed means lower
// ratio = fewer output samples = faster playback.
static double resample_ratio(int src_rate, int dst_rate, float speed) {
	if (speed < 0.5f)
		speed = 1.0f; // Safety fallback
	return ((double)dst_rate / (double)src_rate) / (double)speed;
}

// Resample a chunk of audio (for streaming)
// Returns number of output frames
// Tracks unconsumed input frames in player.resample_leftover for next call
static size_t resample_chunk(int16_t* input, size_t input_frames,
							 int src_rate, int dst_rate, float speed,
							 int16_t* output, size_t max_output_frames,
							 SRC_STATE* src_state, bool is_last) {
	if (speed < 0.5f)
		speed = 1.0f; // Safety fallback

	if (src_rate == dst_rate && speed == 1.0f) {
		// No resampling needed, just copy
		size_t to_copy = (input_frames < max_output_frames) ? input_frames : max_output_frames;
		memcpy(output, input, to_copy * sizeof(int16_t) * AUDIO_CHANNELS);
		return to_copy;
	}

	double ratio = resample_ratio(src_rate, dst_rate, speed);

	// Calculate total input frames (leftover from previous call + new input)
	size_t leftover_count = player.resample_leftover_count;
	size_t total_input_frames = leftover_count + input_frames;

	// Grow the persistent scratch buffers if needed (reused across chunks).
	size_t need_in = total_input_frames * AUDIO_CHANNELS;
	size_t need_out = max_output_frames * AUDIO_CHANNELS;
	if (need_in > rs_float_in_cap) {
		float* nb = realloc(rs_float_in, need_in * sizeof(float));
		if (!nb)
			return 0;
		rs_float_in = nb;
		rs_float_in_cap = need_in;
	}
	if (need_out > rs_float_out_cap) {
		float* nb = realloc(rs_float_out, need_out * sizeof(float));
		if (!nb)
			return 0;
		rs_float_out = nb;
		rs_float_out_cap = need_out;
	}
	float* float_in = rs_float_in;
	float* float_out = rs_float_out;

	// Convert leftover frames to float first
	size_t float_idx = 0;
	if (leftover_count > 0 && player.resample_leftover) {
		for (size_t i = 0; i < leftover_count * AUDIO_CHANNELS; i++) {
			float_in[float_idx++] = player.resample_leftover[i] / 32768.0f;
		}
	}

	// Convert new input frames to float
	for (size_t i = 0; i < input_frames * AUDIO_CHANNELS; i++) {
		float_in[float_idx++] = input[i] / 32768.0f;
	}

	// Setup conversion
	SRC_DATA src_data;
	src_data.data_in = float_in;
	src_data.data_out = float_out;
	src_data.input_frames = total_input_frames;
	src_data.output_frames = max_output_frames;
	src_data.src_ratio = ratio;
	src_data.end_of_input = is_last ? 1 : 0;

	int error = src_process(src_state, &src_data);
	if (error) {
		LOG_error("Resample chunk failed: %s\n", src_strerror(error));
		return 0;
	}

	// Convert output back to int16
	size_t output_frames = src_data.output_frames_gen;
	for (size_t i = 0; i < output_frames * AUDIO_CHANNELS; i++) {
		float sample = float_out[i] * 32767.0f;
		if (sample > 32767.0f)
			sample = 32767.0f;
		if (sample < -32768.0f)
			sample = -32768.0f;
		output[i] = (int16_t)sample;
	}

	// Store unconsumed input frames for next call
	size_t frames_used = src_data.input_frames_used;
	size_t unconsumed = total_input_frames - frames_used;

	if (unconsumed > 0 && !is_last) {
		// Ensure leftover buffer has enough capacity
		if (unconsumed > player.resample_leftover_capacity) {
			int16_t* new_buf = realloc(player.resample_leftover,
									   unconsumed * AUDIO_CHANNELS * sizeof(int16_t));
			if (new_buf) {
				player.resample_leftover = new_buf;
				player.resample_leftover_capacity = unconsumed;
			} else {
				// Can't store leftovers, they'll be lost (but at least don't crash)
				unconsumed = player.resample_leftover_capacity;
			}
		}

		// Convert unconsumed float samples back to int16 and store
		// The unconsumed frames are at the end of float_in
		size_t start_idx = frames_used * AUDIO_CHANNELS;
		for (size_t i = 0; i < unconsumed * AUDIO_CHANNELS; i++) {
			float sample = float_in[start_idx + i] * 32768.0f;
			if (sample > 32767.0f)
				sample = 32767.0f;
			if (sample < -32768.0f)
				sample = -32768.0f;
			player.resample_leftover[i] = (int16_t)sample;
		}
		player.resample_leftover_count = unconsumed;
	} else {
		player.resample_leftover_count = 0;
	}

	return output_frames;
}

// Create the stream resampler at the configured quality. Returns NULL on
// failure (callers then drop the chunk).
static void* create_resampler(void) {
	static const int src_quality_map[] = {SRC_SINC_FASTEST, SRC_SINC_MEDIUM_QUALITY, SRC_SINC_BEST_QUALITY};
	int error;
	SRC_STATE* state = src_new(src_quality_map[Settings_getResamplerQuality()], AUDIO_CHANNELS, &error);
	if (!state)
		LOG_error("Failed to create resampler: %s\n", src_strerror(error));
	return state;
}

// ============ STREAMING DECODE THREAD ============

// The ring is only guaranteed half empty when a chunk is decoded, and a chunk
// can resample to more than that, so wait for the audio callback to make room
// rather than drop the rest. Stop waiting when the stream stops, or when a seek
// is pending (it clears the ring anyway).
static void stream_write_all(int16_t* data, size_t frames) {
	while (true) {
		size_t written = circular_buffer_write(&player.stream_buffer, data, frames);
		data += written * AUDIO_CHANNELS;
		frames -= written;
		if (frames == 0)
			return;
		pthread_mutex_lock(&player.mutex);
		bool keep_waiting = player.stream_running && !player.stream_seeking;
		pthread_mutex_unlock(&player.mutex);
		if (!keep_waiting)
			return;
		usleep(5000); // 5ms
	}
}

static void* stream_thread_func(void* arg) {
	(void)arg;

	// Allocate decode buffer
	int16_t* decode_buffer = malloc(DECODE_CHUNK_FRAMES * sizeof(int16_t) * AUDIO_CHANNELS);
	// Resample output buffer. Chunks decoded for resampling are shrunk to fit it.
	size_t resample_buffer_size = DECODE_CHUNK_FRAMES * 3;
	int16_t* resample_buffer = malloc(resample_buffer_size * sizeof(int16_t) * AUDIO_CHANNELS);

	if (!decode_buffer || !resample_buffer) {
		LOG_error("Stream thread: Failed to allocate buffers\n");
		free(decode_buffer);
		free(resample_buffer);
		return NULL;
	}

	while (true) {
		pthread_mutex_lock(&player.mutex);
		bool stream_running = player.stream_running;
		bool stream_seeking = player.stream_seeking;
		int64_t seek_target_frame = player.seek_target_frame;
		player.stream_seeking = false;
		pthread_mutex_unlock(&player.mutex);
		if (!stream_running)
			break;
		// Consume a seek request under the same mutex used by Player_seek.
		if (stream_seeking) {
			stream_decoder_seek(&player.stream_decoder, seek_target_frame);
			// Before the ring is emptied: the audio callback ends the track on
			// EOF with an empty ring
			pthread_mutex_lock(&player.mutex);
			player.stream_eof = false;
			pthread_mutex_unlock(&player.mutex);
			circular_buffer_clear(&player.stream_buffer);
			if (player.resampler) {
				src_reset((SRC_STATE*)player.resampler);
			}
			// Clear resampler leftover buffer to avoid playing stale samples
			player.resample_leftover_count = 0;
		}

		// Check if buffer needs more data (< 50% full)
		size_t available = circular_buffer_available(&player.stream_buffer);
		if (available < STREAM_BUFFER_FRAMES / 2) {
			// Use the already-open device rate (not a fresh
			// get_target_sample_rate() call) so this hot per-chunk
			// path doesn't re-read the sink-state file, and so the
			// resample target can never drift from the device that's
			// actually open for this track.
			pthread_mutex_lock(&player.mutex);
			int src_rate = player.stream_decoder.source_sample_rate;
			int dst_rate = current_sample_rate;
			float playback_speed = player.playback_speed;
			pthread_mutex_unlock(&player.mutex);
			bool resampling = !(src_rate == dst_rate && playback_speed == 1.0f);
			size_t chunk_frames = DECODE_CHUNK_FRAMES;
			if (resampling)
				chunk_frames = Player_resampleInputBudget(DECODE_CHUNK_FRAMES, resample_buffer_size,
														  resample_ratio(src_rate, dst_rate, playback_speed),
														  player.resample_leftover_count);

			size_t decoded = stream_decoder_read(&player.stream_decoder,
												 decode_buffer, chunk_frames);
			if (decoded == 0) {
				// Decoder has reached end of file. Sleep here too: without it
				// this loop busy-spins a core at 100% from EOF until the
				// buffer drains — and forever if playback simply ends.
				pthread_mutex_lock(&player.mutex);
				player.stream_eof = true;
				pthread_mutex_unlock(&player.mutex);
				usleep(5000); // 5ms
			} else {
				bool is_last = (player.stream_decoder.current_frame >= player.stream_decoder.total_frames);
				if (!resampling) {
					stream_write_all(decode_buffer, decoded);
				} else {
					// The resampler is created at load only when rates differ
					// then; a sink hotplug (reopen_audio_device changes
					// current_sample_rate) or a speed change can introduce
					// resampling mid-track — create it lazily here or every
					// chunk gets dropped (src_process on a NULL state fails).
					if (!player.resampler)
						player.resampler = create_resampler();

					// Resample
					size_t output_frames = resample_chunk(decode_buffer, decoded,
														  src_rate, dst_rate, playback_speed,
														  resample_buffer, resample_buffer_size,
														  (SRC_STATE*)player.resampler, is_last);
					stream_write_all(resample_buffer, output_frames);
				}
			}
		} else {
			// Buffer full enough, sleep briefly
			usleep(5000); // 5ms
		}
	}

	free(decode_buffer);
	free(resample_buffer);
	return NULL;
}

int start_stream_thread(void) {
	pthread_mutex_lock(&player.mutex);
	player.stream_running = true;
	pthread_mutex_unlock(&player.mutex);

	if (pthread_create(&player.stream_thread, NULL, stream_thread_func, NULL) == 0)
		return 0;

	pthread_mutex_lock(&player.mutex);
	player.stream_running = false;
	pthread_mutex_unlock(&player.mutex);
	return -1;
}

// Stop decode before closing the device. Queued decoded frames are discarded,
// then the decoder is repositioned to the last consumed source-time position
// before a later successful open starts it again.
void prepare_stream_for_device_close(void) {
	pthread_mutex_lock(&player.mutex);
	bool loaded = player.use_streaming;
	bool running = loaded && player.stream_running;
	int source_rate = loaded ? player.stream_decoder.source_sample_rate : 0;
	int output_rate = current_sample_rate;
	int64_t output_position = audio_position_samples;
	if (running)
		player.stream_running = false;
	pthread_mutex_unlock(&player.mutex);

	if (running)
		pthread_join(player.stream_thread, NULL);
	if (!loaded)
		return;

	int64_t source_frame = 0;
	if (source_rate > 0 && output_rate > 0)
		source_frame = (int64_t)((double)output_position * source_rate / output_rate);
	circular_buffer_clear(&player.stream_buffer);
	if (player.resampler)
		src_reset((SRC_STATE*)player.resampler);
	player.resample_leftover_count = 0;
	stream_decoder_seek(&player.stream_decoder, source_frame);
	pthread_mutex_lock(&player.mutex);
	player.stream_eof = false;
	player.stream_seeking = false;
	pthread_mutex_unlock(&player.mutex);
}
