// The SDL audio device: its callback with the speaker filter and limiter, opening,
// closing and reopening it as the sink or rate changes, and the player core's start
// and shutdown around it.
#include "player_internal.h"
#include "api.h"
#include "audio_manager.h"
#include "radio.h"
#include "settings.h"
#include <SDL2/SDL.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MUSIC_PCM_NAME "nx_music"

// Soft limiter for built-in speaker to prevent amplifier clipping
// Linear below threshold, asymptotically compressed above
static inline int16_t speaker_soft_limit(int16_t sample, float threshold) {
	float headroom = 1.0f - threshold;

	float x = sample * (1.0f / 32768.0f);
	float abs_x = fabsf(x);
	if (abs_x <= threshold)
		return sample;

	float sign = (x >= 0.0f) ? 1.0f : -1.0f;
	float over = abs_x - threshold;
	// Asymptotic curve: smoothly approaches 1.0 but never reaches it
	float compressed = threshold + headroom * over / (over + headroom);

	return (int16_t)(sign * compressed * 32767.0f);
}

// High-pass biquad filter for built-in speaker to remove sub-bass
// that the tiny speaker can't reproduce (just wastes amp headroom)
typedef struct {
	float w1, w2; // Direct Form II Transposed state
} BiquadState;

static struct {
	float b0, b1, b2, a1, a2;
} speaker_hpf_coeffs;
static BiquadState speaker_hpf_state[AUDIO_CHANNELS];
static int speaker_hpf_last_hz = 0;		   // tracks setting changes for coefficient recalc
static volatile int speaker_hpf_reset = 0; // set on device open; consumed solely by audio_callback

static void speaker_hpf_init(int sample_rate, float cutoff_hz) {
	// 2nd-order Butterworth high-pass
	const float fc = cutoff_hz;
	const float Q = 0.7071f; // Butterworth
	float omega = 2.0f * M_PI * fc / (float)sample_rate;
	float sin_w = sinf(omega);
	float cos_w = cosf(omega);
	float alpha = sin_w / (2.0f * Q);

	float a0 = 1.0f + alpha;
	speaker_hpf_coeffs.b0 = ((1.0f + cos_w) / 2.0f) / a0;
	speaker_hpf_coeffs.b1 = (-(1.0f + cos_w)) / a0;
	speaker_hpf_coeffs.b2 = ((1.0f + cos_w) / 2.0f) / a0;
	speaker_hpf_coeffs.a1 = (-2.0f * cos_w) / a0;
	speaker_hpf_coeffs.a2 = (1.0f - alpha) / a0;

	for (int i = 0; i < AUDIO_CHANNELS; i++) {
		speaker_hpf_state[i].w1 = 0.0f;
		speaker_hpf_state[i].w2 = 0.0f;
	}
}

static inline int16_t speaker_hpf_process(int16_t sample, int channel) {
	BiquadState* s = &speaker_hpf_state[channel];
	float x = (float)sample;

	// Direct Form II Transposed
	float y = speaker_hpf_coeffs.b0 * x + s->w1;
	s->w1 = speaker_hpf_coeffs.b1 * x - speaker_hpf_coeffs.a1 * y + s->w2;
	s->w2 = speaker_hpf_coeffs.b2 * x - speaker_hpf_coeffs.a2 * y;

	if (y > 32767.0f)
		y = 32767.0f;
	if (y < -32768.0f)
		y = -32768.0f;

	return (int16_t)y;
}

static int current_buffer_frames = 0; // Buffer size the device was opened with (0 = not open yet)

#define MUSIC_AUDIO_OWNER_FILE "/tmp/trimui_music/audio-open"

static bool get_process_start_time(pid_t pid, unsigned long long* start_time) {
	char path[64];
	snprintf(path, sizeof(path), "/proc/%ld/stat", (long)pid);
	FILE* file = fopen(path, "r");
	if (!file)
		return false;
	char line[512];
	bool found = false;
	if (fgets(line, sizeof(line), file)) {
		char* fields = strrchr(line, ')');
		if (fields) {
			char* save = NULL;
			char* field = strtok_r(fields + 1, " ", &save);
			for (int number = 3; field && number <= 22; number++) {
				if (number == 22) {
					char* end = NULL;
					unsigned long long value = strtoull(field, &end, 10);
					if (end != field && *end == '\0') {
						*start_time = value;
						found = true;
					}
					break;
				}
				field = strtok_r(NULL, " ", &save);
			}
		}
	}
	fclose(file);
	return found;
}

static void publish_audio_owner(void) {
	unsigned long long start_time;
	if (!get_process_start_time(getpid(), &start_time))
		return;
	mkdir("/tmp/trimui_music", 0755);
	int fd = open(MUSIC_AUDIO_OWNER_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	char owner[64];
	int length = snprintf(owner, sizeof(owner), "%ld %llu\n", (long)getpid(), start_time);
	(void)write(fd, owner, (size_t)length);
	close(fd);
}

static void clear_audio_owner(void) {
	unlink(MUSIC_AUDIO_OWNER_FILE);
}

static void rescale_audio_position(int old_rate, int new_rate) {
	if (old_rate > 0 && new_rate > 0 && old_rate != new_rate && audio_position_samples != 0)
		audio_position_samples = (int64_t)((double)audio_position_samples * new_rate / old_rate);
}

// Device-open rate: always sink-compatible (AudioMgr_pickRate reads the
// audiomon-published state). The user setting only controls whether we
// chase the track's source rate (useful on USB DACs) or stay at 48 kHz.
static int get_target_sample_rate(int source_rate) {
	int desired = 48000;
	if (Settings_getRateModeFollowSource() && source_rate > 0)
		desired = source_rate;
	return AudioMgr_pickRate(desired);
}

// Forward declaration for audio device change callback (from AudioMgr)
static void on_audio_device_changed(int sink_type);

// Take player.mutex from the audio callback. A failed lock makes the callback
// emit a whole period of silence without consuming the stream, an audible
// stutter. Every other holder keeps the mutex for microseconds, but it
// is taken hundreds of times a second (decode thread, service snapshots), so a
// bare trylock collides every 13-30 s on a Brick. Wait briefly instead. The
// wait must stay bounded: pause/stop/close hold player.mutex while calling
// SDL_PauseAudioDevice/SDL_CloseAudioDevice, which wait for this callback to
// return, so an unbounded lock here would deadlock them.
#define AUDIO_CALLBACK_LOCK_WAIT_NS 2000000
static int lock_for_callback(pthread_mutex_t* mutex) {
	if (pthread_mutex_trylock(mutex) == 0)
		return 0;
	struct timespec deadline;
	clock_gettime(CLOCK_REALTIME, &deadline);
	deadline.tv_nsec += AUDIO_CALLBACK_LOCK_WAIT_NS;
	if (deadline.tv_nsec >= 1000000000L) {
		deadline.tv_sec++;
		deadline.tv_nsec -= 1000000000L;
	}
	return pthread_mutex_timedlock(mutex, &deadline);
}

// Audio callback - SDL pulls audio data from here
static void audio_callback(void* userdata, Uint8* stream, int len) {
	PlayerContext* ctx = (PlayerContext*)userdata;
	int samples_needed = len / (sizeof(int16_t) * AUDIO_CHANNELS);
	int16_t* out = (int16_t*)stream;
	// Volume is shared with UI/service writers; take a short lock-protected copy
	// before the radio branch, which otherwise bypasses the callback lock.
	if (lock_for_callback(&ctx->mutex) != 0) {
		memset(stream, 0, len);
		return;
	}
	float volume = ctx->volume;
	int callback_rate = current_sample_rate;
	pthread_mutex_unlock(&ctx->mutex);

	// Check if radio is active - handle radio audio separately
	if (Radio_isActive()) {
		RadioState state = Radio_getState();
		// Get audio from radio module for both PLAYING and BUFFERING states
		// This ensures we drain remaining buffer during rebuffer instead of abrupt silence
		if (state == RADIO_STATE_PLAYING || state == RADIO_STATE_BUFFERING) {
			// Get audio from radio module
			int samples_got = Radio_getAudioSamples(out, samples_needed * AUDIO_CHANNELS);

			// If we got less than needed, fill rest with silence
			if (samples_got < samples_needed * AUDIO_CHANNELS) {
				memset(&out[samples_got], 0, (samples_needed * AUDIO_CHANNELS - samples_got) * sizeof(int16_t));
			}

			// Apply software volume
			if (volume < 0.99f || volume > 1.01f) {
				for (int i = 0; i < samples_needed * AUDIO_CHANNELS; i++) {
					out[i] = (int16_t)(out[i] * volume);
				}
			}

			// Speaker processing: high-pass filter + soft limiter
			if (!AudioMgr_isBluetoothActive() && !AudioMgr_isUSBDACActive()) {
				int bass_hz = Settings_getBassFilterHz();
				float limiter_thresh = Settings_getSoftLimiterThreshold();
				if (__sync_lock_test_and_set(&speaker_hpf_reset, 0) || bass_hz != speaker_hpf_last_hz) {
					if (bass_hz > 0)
						speaker_hpf_init(callback_rate, (float)bass_hz);
					speaker_hpf_last_hz = bass_hz;
				}
				for (int i = 0; i < samples_needed * AUDIO_CHANNELS; i++) {
					if (bass_hz > 0)
						out[i] = speaker_hpf_process(out[i], i % AUDIO_CHANNELS);
					if (limiter_thresh > 0.0f)
						out[i] = speaker_soft_limit(out[i], limiter_thresh);
				}
			}
		} else {
			// CONNECTING or other states - output silence
			memset(stream, 0, len);
		}

		return;
	}

	if (lock_for_callback(&ctx->mutex) != 0) {
		memset(stream, 0, len);
		return;
	}

	if (ctx->state != PLAYER_STATE_PLAYING) {
		memset(stream, 0, len);
		pthread_mutex_unlock(&ctx->mutex);
		return;
	}

	// ============ STREAMING MODE ============
	if (ctx->use_streaming) {
		// Read from circular buffer
		size_t samples_read = circular_buffer_read(&ctx->stream_buffer, out, samples_needed);

		// If not enough data, fill rest with silence
		if (samples_read < (size_t)samples_needed) {
			memset(&out[samples_read * AUDIO_CHANNELS], 0,
				   (samples_needed - samples_read) * sizeof(int16_t) * AUDIO_CHANNELS);
		}

		// Apply software volume
		if (volume < 0.99f || volume > 1.01f) {
			for (size_t i = 0; i < samples_read * AUDIO_CHANNELS; i++) {
				out[i] = (int16_t)(out[i] * volume);
			}
		}

		// Speaker processing: high-pass filter + soft limiter
		if (!AudioMgr_isBluetoothActive() && !AudioMgr_isUSBDACActive()) {
			int bass_hz = Settings_getBassFilterHz();
			float limiter_thresh = Settings_getSoftLimiterThreshold();
			if (__sync_lock_test_and_set(&speaker_hpf_reset, 0) || bass_hz != speaker_hpf_last_hz) {
				if (bass_hz > 0)
					speaker_hpf_init(callback_rate, (float)bass_hz);
				speaker_hpf_last_hz = bass_hz;
			}
			for (size_t i = 0; i < samples_read * AUDIO_CHANNELS; i++) {
				if (bass_hz > 0)
					out[i] = speaker_hpf_process(out[i], i % AUDIO_CHANNELS);
				if (limiter_thresh > 0.0f)
					out[i] = speaker_soft_limit(out[i], limiter_thresh);
			}
		}

		// Copy to visualization buffer (non-blocking)
		if (samples_read > 0 && pthread_mutex_trylock(&ctx->vis_mutex) == 0) {
			int vis_samples = samples_read * AUDIO_CHANNELS;
			if (vis_samples > 2048)
				vis_samples = 2048;
			memcpy(ctx->vis_buffer, out, vis_samples * sizeof(int16_t));
			ctx->vis_buffer_pos = vis_samples;
			pthread_mutex_unlock(&ctx->vis_mutex);
		}

		// Update position. Accumulate speed-weighted (source-time) samples so a
		// mid-track speed change only affects samples played AT that speed:
		// scaling the total by the current speed would jump the display (3:00 to
		// 6:00 on a 1.0x→2.0x change).
		float spd = ctx->playback_speed > 0.0f ? ctx->playback_speed : 1.0f;
		audio_position_samples += (int64_t)(samples_read * spd);
		ctx->position_ms = (audio_position_samples * 1000) / callback_rate;

		// Check if track ended (decoder reached EOF or frame count)
		if (ctx->stream_eof &&
			circular_buffer_available(&ctx->stream_buffer) == 0) {
			if (ctx->repeat) {
				// Seek back to beginning (release: publish target before flag)
				ctx->seek_target_frame = 0;
				ctx->stream_seeking = true;
				audio_position_samples = 0;
				ctx->position_ms = 0;
			} else {
				ctx->state = PLAYER_STATE_STOPPED;
				audio_position_samples = 0;
				ctx->position_ms = 0;
			}
		}

		pthread_mutex_unlock(&ctx->mutex);
		return;
	}

	// No audio loaded - output silence
	memset(stream, 0, len);
	pthread_mutex_unlock(&ctx->mutex);
}

int Player_coreInit(void) {
	if (player_core_initialized)
		return 0;

	memset(&player, 0, sizeof(PlayerContext));
	pthread_mutex_init(&player.mutex, NULL);
	pthread_mutex_init(&player.vis_mutex, NULL);
	player.volume = 1.0f;
	player.playback_speed = 1.0f;
	player.state = PLAYER_STATE_STOPPED;

	if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
		LOG_error("Failed to init SDL audio: %s\n", SDL_GetError());
		pthread_mutex_destroy(&player.mutex);
		pthread_mutex_destroy(&player.vis_mutex);
		return -1;
	}

	AudioMgr_init();
	AudioMgr_setCallback(on_audio_device_changed);
	player_core_initialized = true;
	return 0;
}

static int open_audio_device(int requested_rate) {
	if (!player_core_initialized)
		return -1;

	int target_rate = requested_rate > 0 ? requested_rate : get_target_sample_rate(0);
	int fallback_rate = requested_rate > 0 ? get_target_sample_rate(0) : 0;
	/* SDL2 ALSA treats its first argument as an enumerated device name, not
	 * an ALSA PCM alias. Route this process through nx_music via AUDIODEV and
	 * ask SDL for its default device so ALSA resolves the PCM normally. */
	if (SDL_setenv("AUDIODEV", MUSIC_PCM_NAME, 1) != 0)
		LOG_error("Failed to select music ALSA PCM: %s\n", SDL_GetError());
	SDL_AudioSpec want, have;
	SDL_zero(want);
	want.freq = target_rate;
	want.format = AUDIO_S16SYS;
	want.channels = AUDIO_CHANNELS;
	want.samples = Settings_getBufferFrames();
	want.callback = audio_callback;
	want.userdata = &player;

	pthread_mutex_lock(&player.mutex);
	if (player.audio_device > 0) {
		player.audio_initialized = true;
		pthread_mutex_unlock(&player.mutex);
		return 0;
	}

	SDL_AudioDeviceID audio_device = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (audio_device == 0 && requested_rate > 0 && fallback_rate != target_rate) {
		// Preserve the previous fallback when a source-following rate is not
		// accepted by the newly selected sink.
		want.freq = fallback_rate;
		audio_device = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	}
	if (audio_device == 0) {
		LOG_error("Failed to open audio device: %s\n", SDL_GetError());
		player.audio_initialized = false;
		device_resume_on_open = false;
		pthread_mutex_unlock(&player.mutex);
		return -1;
	}

	int old_rate = current_sample_rate;
	player.audio_device = audio_device;
	player.audio_initialized = true;
	current_sample_rate = have.freq;
	current_buffer_frames = have.samples;
	rescale_audio_position(old_rate, current_sample_rate);
	// Defer HPF coefficient/state reset to audio_callback so only one thread mutates speaker_hpf_*
	__sync_lock_test_and_set(&speaker_hpf_reset, 1);

	publish_audio_owner();
	pthread_mutex_unlock(&player.mutex);
	return 0;
}

static void close_audio_device(void) {
	pthread_mutex_lock(&player.mutex);
	SDL_AudioDeviceID audio_device = player.audio_device;
	player.audio_device = 0;
	player.audio_initialized = false;
	device_resume_on_open = false;
	if (audio_device > 0) {
		SDL_PauseAudioDevice(audio_device, 1);
		SDL_CloseAudioDevice(audio_device);
	}
	pthread_mutex_unlock(&player.mutex);
	clear_audio_owner();
}

static int open_and_restart_audio_device(int requested_rate) {
	// Player_closeAudioDevice() quits the audio subsystem to stop SDL's ALSA
	// hotplug thread while the PCM is closed. Re-init it here so every reopen
	// path (play after pause, wake from sleep, radio restart, sample-rate reset)
	// has a live subsystem before SDL_OpenAudioDevice.
	//
	// libasound parses .asoundrc once per process and never notices audiomon
	// rewriting it, so a sink that changed while no PCM was open (a USB DAC
	// plugged in at boot or while idle) would still resolve nx_music to the
	// speaker. Drop the cached config before opening from a closed state, with
	// the subsystem down so SDL's ALSA hotplug thread isn't reading it.
	pthread_mutex_lock(&player.mutex);
	bool device_closed = player.audio_device == 0;
	pthread_mutex_unlock(&player.mutex);
	if (device_closed) {
		if (SDL_WasInit(SDL_INIT_AUDIO))
			SDL_QuitSubSystem(SDL_INIT_AUDIO);
		SND_flushALSAConfig();
	}
	if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) {
		LOG_error("Failed to init SDL audio: %s\n", SDL_GetError());
		return -1;
	}
	int result = open_audio_device(requested_rate);
	if (result != 0)
		return result;

	pthread_mutex_lock(&player.mutex);
	bool restart_stream = player.use_streaming && !player.stream_running;
	pthread_mutex_unlock(&player.mutex);
	if (restart_stream) {
		if (start_stream_thread() != 0) {
			close_audio_device();
			return -1;
		}
		int prebuffer_timeout = 100; // 100 * 10ms = 1 second max
		while (circular_buffer_available(&player.stream_buffer) < STREAM_BUFFER_FRAMES / 6 &&
			   prebuffer_timeout-- > 0) {
			pthread_mutex_lock(&player.mutex);
			bool decode_finished = player.stream_eof;
			pthread_mutex_unlock(&player.mutex);
			if (decode_finished)
				break;
			usleep(10000);
		}
	}
	pthread_mutex_lock(&player.mutex);
	if (device_resume_on_open || player.state == PLAYER_STATE_PLAYING) {
		SDL_PauseAudioDevice(player.audio_device, 0);
		device_resume_on_open = false;
	}
	pthread_mutex_unlock(&player.mutex);
	return 0;
}

void Player_closeAudioDevice(void) {
	if (!player_core_initialized)
		return;
	close_audio_device();
	prepare_stream_for_device_close();
	// Quit the audio subsystem while the PCM is closed so SDL's ALSA hotplug
	// thread (SDLHotplugALSA) stops re-enumerating devices every 5s. The next
	// open_and_restart_audio_device() re-inits before reopening.
	if (SDL_WasInit(SDL_INIT_AUDIO))
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

int Player_openAudioDevice(void) {
	return open_and_restart_audio_device(0);
}

int Player_reopenAudioDevice(void) {
	if (!player_core_initialized)
		return -1;
	pthread_mutex_lock(&player.mutex);
	bool should_reopen = player.state == PLAYER_STATE_PLAYING || player.audio_device > 0;
	bool resume_device = player.state == PLAYER_STATE_PLAYING ||
						 (player.audio_device > 0 && SDL_GetAudioDeviceStatus(player.audio_device) == SDL_AUDIO_PLAYING);
	int source_rate = player.use_streaming ? player.stream_decoder.source_sample_rate : 0;
	pthread_mutex_unlock(&player.mutex);
	if (!should_reopen)
		return 0;
	int requested_rate = get_target_sample_rate(source_rate);

	close_audio_device();
	prepare_stream_for_device_close();
	pthread_mutex_lock(&player.mutex);
	device_resume_on_open = resume_device;
	pthread_mutex_unlock(&player.mutex);
	int result = open_and_restart_audio_device(requested_rate); // flushes the ALSA config
	if (result != 0) {
		pthread_mutex_lock(&player.mutex);
		device_resume_on_open = false;
		pthread_mutex_unlock(&player.mutex);
	}
	return result;
}

// Reconfigure audio device with a new sample rate
static int reconfigure_audio_device(int new_sample_rate) {
	/* The sink's active rate is authoritative while another process may be
	 * mixing. A source-follow preference can select the target before this
	 * boundary, but cannot bypass the shared ALSA rate. */
	new_sample_rate = AudioMgr_pickRate(new_sample_rate);
	// A changed buffer-size setting also needs a reopen — on the speaker path
	// every track resolves to the same rate, so rate alone would never reopen.
	pthread_mutex_lock(&player.mutex);
	bool device_matches = new_sample_rate == current_sample_rate &&
						  Settings_getBufferFrames() == current_buffer_frames && player.audio_device > 0;
	bool resume_device = player.state == PLAYER_STATE_PLAYING ||
						 (player.audio_device > 0 && SDL_GetAudioDeviceStatus(player.audio_device) == SDL_AUDIO_PLAYING);
	pthread_mutex_unlock(&player.mutex);
	if (device_matches)
		return 0; // No change needed

	close_audio_device();
	prepare_stream_for_device_close();
	pthread_mutex_lock(&player.mutex);
	device_resume_on_open = resume_device;
	pthread_mutex_unlock(&player.mutex);
	int result = open_and_restart_audio_device(new_sample_rate);
	if (result != 0) {
		pthread_mutex_lock(&player.mutex);
		device_resume_on_open = false;
		pthread_mutex_unlock(&player.mutex);
		LOG_error("Failed to reopen audio device at %d Hz: %s\n", new_sample_rate, SDL_GetError());
	}
	return result;
}

// Reopen audio device (called when audio sink changes, e.g., Bluetooth connect/disconnect)
static void reopen_audio_device(void) {
	// Player_reopenAudioDevice closes only Music's device and preserves whether
	// it was running. It deliberately does not touch global mixer mute/volume.
	if (Player_reopenAudioDevice() != 0)
		LOG_error("Failed to reopen audio device after sink change\n");
}

// Callback from AudioMgr when audio sink changes — reopen SDL audio device
static void on_audio_device_changed(int sink_type) {
	(void)sink_type;
	pthread_mutex_lock(&player.mutex);
	bool should_reopen = player.state == PLAYER_STATE_PLAYING || player.audio_device > 0;
	pthread_mutex_unlock(&player.mutex);
	if (should_reopen)
		reopen_audio_device();
}

void Player_quit(void) {
	if (!player_core_initialized)
		return;

	// Shutdown audio manager (stops watcher, closes HID)
	AudioMgr_quit();

	Player_stop();

	Player_closeAudioDevice();

	if (player_core_initialized)
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
	clear_audio_owner();

	pthread_mutex_destroy(&player.mutex);
	pthread_mutex_destroy(&player.vis_mutex);

	// Free the persistent resample scratch (Player_stop joined the decode thread)
	free(rs_float_in);
	rs_float_in = NULL;
	rs_float_in_cap = 0;
	free(rs_float_out);
	rs_float_out = NULL;
	rs_float_out_cap = 0;

	player.audio_initialized = false;
	player_core_initialized = false;
	device_resume_on_open = false;
}
// Reset audio device to default sample rate (for radio use)
void Player_resetSampleRate(void) {
	reconfigure_audio_device(get_target_sample_rate(0));
}

// Set audio device to specific sample rate
void Player_setSampleRate(int sample_rate) {
	if (sample_rate > 0) {
		reconfigure_audio_device(sample_rate);
	}
}

void Player_resumeAudio(void) {
	if (!player_core_initialized)
		return;
	pthread_mutex_lock(&player.mutex);
	if (player.audio_device > 0) {
		SDL_PauseAudioDevice(player.audio_device, 0);
		device_resume_on_open = false;
	} else {
		device_resume_on_open = true;
	}
	pthread_mutex_unlock(&player.mutex);
}

void Player_pauseAudio(void) {
	if (!player_core_initialized)
		return;
	bool close_device = false;
	pthread_mutex_lock(&player.mutex);
	device_resume_on_open = false;
	if (player.audio_device > 0) {
		SDL_PauseAudioDevice(player.audio_device, 1);
		close_device = true;
	}
	pthread_mutex_unlock(&player.mutex);
	if (close_device)
		Player_closeAudioDevice();
}

// USB HID wrappers — AudioMgr owns the HID fd
USBHIDEvent Player_pollUSBHID(void) {
	AudioMgrHIDEvent e = AudioMgr_pollHID();
	// Enum values are identical by design, just different type names
	return (USBHIDEvent)e;
}
