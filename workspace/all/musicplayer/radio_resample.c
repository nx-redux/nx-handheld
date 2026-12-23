// The ring of decoded stream audio and the resampling from the stream's rate to the
// device's. Playback owner (musicplayerd) only.
#include "radio_internal.h"
#include "audio_downmix.h"
#include "audio_manager.h"
#include "player.h"

int radio_ring_count_snapshot(void) {
	pthread_mutex_lock(&radio.audio_mutex);
	int count = radio.audio_ring_count;
	pthread_mutex_unlock(&radio.audio_mutex);
	return count;
}

void radio_start_playing_if_buffered(void) {
	if (radio_state_load() == RADIO_STATE_BUFFERING &&
		radio_ring_count_snapshot() > AUDIO_RING_SIZE * 2 / 3)
		radio_state_store(RADIO_STATE_PLAYING);
}

// Append device-rate samples to the ring (shared by all decode paths)
static void radio_ring_write(const int16_t* samples, int count) {
	pthread_mutex_lock(&radio.audio_mutex);
	for (int s = 0; s < count; s++) {
		if (radio.audio_ring_count < AUDIO_RING_SIZE) {
			radio.audio_ring[radio.audio_ring_write] = samples[s];
			radio.audio_ring_write = (radio.audio_ring_write + 1) % AUDIO_RING_SIZE;
			radio.audio_ring_count++;
		}
	}
	pthread_mutex_unlock(&radio.audio_mutex);
}

// Rebuild only the resampler (device stays open at its picked rate, so a
// mid-stream rate change never causes a device reopen gap)
void radio_update_stream_rate(int stream_rate) {
	radio.stream_rate = stream_rate;
	if (radio.resampler) {
		src_delete(radio.resampler);
		radio.resampler = NULL;
	}
	if (radio.device_rate != stream_rate && stream_rate > 0) {
		int error = 0;
		// Fixed FASTEST: live streams need predictable decode-thread CPU
		radio.resampler = src_new(SRC_SINC_FASTEST, AUDIO_CHANNELS, &error);
		radio.src_ratio = (double)radio.device_rate / (double)stream_rate;
	}
}

// First decoded frame: pick a sink-compatible device rate for the stream,
// open the device there, and set up stream->device resampling
bool radio_configure_rate(int stream_rate) {
	int requested_rate = AudioMgr_pickRate(stream_rate);
	pthread_mutex_lock(&radio.control_mutex);
	unsigned int generation = ++radio.config_generation;
	radio.pending_sample_rate = requested_rate;
	radio.pending_sample_rate_change = true;
	radio.pending_audio_resume = true;
	radio.applied_sample_rate = 0;
	pthread_cond_broadcast(&radio.control_cond);
	while (!radio.should_stop && radio.applied_generation < generation)
		pthread_cond_wait(&radio.control_cond, &radio.control_mutex);
	bool applied = !radio.should_stop && radio.applied_generation >= generation && radio.applied_sample_rate > 0;
	int actual_rate = radio.applied_sample_rate;
	pthread_mutex_unlock(&radio.control_mutex);
	if (!applied)
		return false;

	// The decoder must not create a resampler until the control thread has
	// opened the device and reported the rate SDL actually obtained.
	radio.device_rate = actual_rate;
	radio_update_stream_rate(stream_rate);
	return true;
}

// Convert decoded stereo stream-rate frames to device rate and push to the
// ring. Runs on the decode thread; the SRC instance keeps filter state across
// calls for a continuous signal.
static void radio_push_stereo(const int16_t* samples, int frames) {
	const int channels = AUDIO_CHANNELS;

	// A sink hotplug can reopen the device at a different rate mid-stream
	// (e.g. speaker 48k -> BT 44.1k). Track it, rebuild the resampler, and
	// drop buffered old-rate samples so pitch stays correct.
	int out_rate = Player_getOutputSampleRate();
	if (out_rate > 0 && out_rate != radio.device_rate) {
		radio.device_rate = out_rate;
		radio_update_stream_rate(radio.stream_rate);
		pthread_mutex_lock(&radio.audio_mutex);
		radio.audio_ring_read = radio.audio_ring_write;
		radio.audio_ring_count = 0;
		pthread_mutex_unlock(&radio.audio_mutex);
	}

	if (!radio.resampler) {
		radio_ring_write(samples, frames * channels);
		return;
	}

	static float in_f[4096];
	static float out_f[16384];
	static int16_t out_s16[16384];
	int in_frames_cap = (int)(sizeof(in_f) / sizeof(float)) / channels;
	int out_frames_cap = (int)(sizeof(out_f) / sizeof(float)) / channels;

	int pos = 0;
	while (pos < frames) {
		int chunk = frames - pos;
		if (chunk > in_frames_cap)
			chunk = in_frames_cap;
		src_short_to_float_array(samples + pos * channels, in_f, chunk * channels);

		SRC_DATA d = {0};
		d.data_in = in_f;
		d.input_frames = chunk;
		d.data_out = out_f;
		d.output_frames = out_frames_cap;
		d.src_ratio = radio.src_ratio;
		d.end_of_input = 0;
		if (src_process(radio.resampler, &d) != 0)
			return; // drop this frame rather than feed garbage
		if (d.output_frames_gen > 0) {
			src_float_to_short_array(out_f, out_s16, (int)(d.output_frames_gen * channels));
			radio_ring_write(out_s16, (int)(d.output_frames_gen * channels));
		}
		if (d.input_frames_used <= 0)
			break; // converter stalled; avoid spinning
		pos += (int)d.input_frames_used;
	}
}

// The audio callback reads the ring as interleaved stereo, so mono decoder
// output is duplicated to both sides before it goes in (pushed as is it would
// play at twice the speed, an octave up)
void radio_push_samples(const int16_t* samples, int frames, int channels) {
	if (frames <= 0 || channels <= 0)
		return;
	if (channels == AUDIO_CHANNELS) {
		radio_push_stereo(samples, frames);
		return;
	}
	static int16_t stereo[2048 * AUDIO_CHANNELS];
	const int chunk_cap = (int)(sizeof(stereo) / sizeof(stereo[0])) / AUDIO_CHANNELS;
	for (int pos = 0; pos < frames; pos += chunk_cap) {
		int chunk = frames - pos < chunk_cap ? frames - pos : chunk_cap;
		AudioDownmix_toStereo(samples + pos * channels, channels, (size_t)chunk, stereo);
		radio_push_stereo(stereo, chunk);
	}
}
