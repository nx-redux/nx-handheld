#include "radio_internal.h"
#include "radio_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MUSIC_UI_BUILD
#include "album_art.h"
#include "player.h"
#include <SDL2/SDL.h>
#endif // !MUSIC_UI_BUILD

// Default radio stations
static RadioStation default_stations[] = {
	{"Hitz FM", "https://stream.rcs.revma.com/488kt4sbv4uvv", "Pop", "More the Hitz, One the Time"},
};

RadioContext radio = {0};

#ifndef MUSIC_UI_BUILD
// Guards radio.metadata: written by the stream thread, read by the UI
// thread via Radio_getMetadata()
pthread_mutex_t meta_mutex = PTHREAD_MUTEX_INITIALIZER;

RadioState radio_state_load(void) {
	return __atomic_load_n(&radio.state, __ATOMIC_ACQUIRE);
}

void radio_state_store(RadioState state) {
	__atomic_store_n(&radio.state, state, __ATOMIC_RELEASE);
}
#endif // !MUSIC_UI_BUILD

static bool radio_initialized = false;

int Radio_init(void) {
	if (radio_initialized)
		return 0; // Already initialized

	memset(&radio, 0, sizeof(RadioContext));

#ifndef MUSIC_UI_BUILD
	radio.socket_fd = -1;
	radio_state_store(RADIO_STATE_STOPPED);

	pthread_mutex_init(&radio.audio_mutex, NULL);
	pthread_mutex_init(&radio.hls_mutex, NULL);
	pthread_mutex_init(&radio.control_mutex, NULL);
	pthread_cond_init(&radio.control_cond, NULL);
	radio_net_cancel_init(&radio.stream_cancel);
	radio_net_cancel_init(&radio.prefetch_cancel);
	radio_initialized = true;

	// Allocate buffers
	radio.stream_buffer_size = RADIO_BUFFER_SIZE;
	radio.stream_buffer = malloc(radio.stream_buffer_size);
	radio.audio_ring = malloc(AUDIO_RING_SIZE * sizeof(int16_t));

	radio.hls_prefetch_segment = -1;
	radio.hls_prefetch_ready = false;

	if (!radio.stream_buffer || !radio.audio_ring) {
		LOG_error("Radio_init: Failed to allocate buffers\n");
		free(radio.stream_buffer);
		free(radio.audio_ring);
		pthread_mutex_destroy(&radio.audio_mutex);
		pthread_mutex_destroy(&radio.hls_mutex);
		pthread_mutex_destroy(&radio.control_mutex);
		pthread_cond_destroy(&radio.control_cond);
		pthread_mutex_destroy(&radio.stream_cancel.lock);
		pthread_mutex_destroy(&radio.prefetch_cancel.lock);
		radio_initialized = false;
		return -1;
	}
#else
	radio_initialized = true;
#endif

	// Load default stations
	radio.station_count = sizeof(default_stations) / sizeof(default_stations[0]);
	memcpy(radio.stations, default_stations, sizeof(default_stations));

	// Try to load custom stations
	Radio_loadStations();

	// Online catalog module (radio-browser.info)
	RadioCatalog_init();

#ifndef MUSIC_UI_BUILD
	// Initialize album art module
	album_art_init();
#endif

	return 0;
}

void Radio_quit(void) {
	if (!radio_initialized)
		return;
#ifndef MUSIC_UI_BUILD
	Radio_stop();
#endif

	// Cleanup online catalog module
	RadioCatalog_cleanup();

#ifndef MUSIC_UI_BUILD
	// Cleanup album art module
	album_art_cleanup();

	pthread_mutex_destroy(&radio.audio_mutex);
	pthread_mutex_destroy(&radio.hls_mutex);
	pthread_mutex_destroy(&radio.control_mutex);
	pthread_cond_destroy(&radio.control_cond);
	pthread_mutex_destroy(&radio.stream_cancel.lock);
	pthread_mutex_destroy(&radio.prefetch_cancel.lock);

	if (radio.stream_buffer) {
		free(radio.stream_buffer);
		radio.stream_buffer = NULL;
	}
	if (radio.audio_ring) {
		free(radio.audio_ring);
		radio.audio_ring = NULL;
	}
#endif

	radio_initialized = false;
}

#ifndef MUSIC_UI_BUILD
// Worker thread: do the blocking connect phase (off the UI thread) then run the
// streaming loop. This is what makes station selection non-blocking — Radio_play
// returns immediately in CONNECTING state and every network stall stays here.
static void* radio_stream_thread_func(void* arg) {
	(void)arg;
	radio_net_cancel_bind(&radio.stream_cancel);

	if (radio.stream_type == STREAM_TYPE_HLS) {
		if (hls_connect() != 0) {
			radio_state_store(RADIO_STATE_ERROR);
			return NULL;
		}
	} else {
		if (direct_connect() != 0) {
			radio_state_store(RADIO_STATE_ERROR);
			return NULL;
		}
	}

	if (radio.should_stop)
		return NULL;

	// The first decoded frame requests device open/resume through Radio_update;
	// the stream thread never performs Player/SDL operations directly.

	// Tail-call into the streaming loop for the connected stream type
	if (radio.stream_type == STREAM_TYPE_HLS)
		return hls_stream_thread_func(NULL);
	return stream_thread_func(NULL);
}

/* Seed the station name from the saved station list so the UI has a
 * name before (or without) an ICY icy-name header; the header, when
 * present, still overrides it later. Caller holds meta_mutex. */
static void radio_seed_station_name(const char* url) {
	RadioStation* stations = NULL;
	int count = Radio_getStations(&stations);
	for (int i = 0; i < count; i++) {
		if (strcmp(stations[i].url, url) == 0) {
			strncpy(radio.metadata.station_name, stations[i].name, sizeof(radio.metadata.station_name) - 1);
			return;
		}
	}
}

int Radio_prepare(const char* url) {
	if (!url || !url[0] || strlen(url) >= RADIO_MAX_URL)
		return -1;
	Radio_stop();
	strncpy(radio.current_url, url, sizeof(radio.current_url) - 1);
	radio.current_url[sizeof(radio.current_url) - 1] = '\0';
	radio.error_msg[0] = '\0';
	pthread_mutex_lock(&meta_mutex);
	memset(&radio.metadata, 0, sizeof(radio.metadata));
	radio_seed_station_name(url);
	pthread_mutex_unlock(&meta_mutex);
	return 0;
}

int Radio_play(const char* url) {
	Radio_stop();

	// Reset audio device to 48000 Hz for radio playback
	Player_resetSampleRate();

	strncpy(radio.current_url, url, RADIO_MAX_URL - 1);
	radio.current_url[RADIO_MAX_URL - 1] = '\0';
	radio_state_store(RADIO_STATE_CONNECTING);
	radio.error_msg[0] = '\0';

	// Reset buffers
	radio.stream_buffer_pos = 0;
	pthread_mutex_lock(&radio.audio_mutex);
	radio.audio_ring_write = 0;
	radio.audio_ring_read = 0;
	radio.audio_ring_count = 0;
	pthread_mutex_unlock(&radio.audio_mutex);

	pthread_mutex_lock(&meta_mutex);
	memset(&radio.metadata, 0, sizeof(RadioMetadata));
	radio_seed_station_name(url);
	pthread_mutex_unlock(&meta_mutex);

	// Reset HLS state
	radio.ts_pid_detected = false;
	radio.ts_aac_pid = -1;
	memset(&radio.hls, 0, sizeof(HLSContext));

	radio.stream_type = radio_hls_is_url(url) ? STREAM_TYPE_HLS : STREAM_TYPE_DIRECT;

	// Connect + stream on a worker thread so the UI never blocks on network I/O
	// (URL resolve, redirects, HLS playlist fetch, TLS handshake). The UI shows
	// CONNECTING until the thread reaches BUFFERING/PLAYING or ERROR. A large
	// stack is required — mbedTLS and getaddrinfo use a lot.
	pthread_mutex_lock(&radio.control_mutex);
	radio.should_stop = false;
	radio.pending_sample_rate_change = false;
	radio.pending_audio_resume = false;
	radio.applied_sample_rate = 0;
	radio.applied_generation = radio.config_generation;
	pthread_mutex_unlock(&radio.control_mutex);
	radio.thread_running = true;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 1024 * 1024);
	if (pthread_create(&radio.stream_thread, &attr, radio_stream_thread_func, NULL) != 0) {
		pthread_attr_destroy(&attr);
		radio.thread_running = false;
		radio_state_store(RADIO_STATE_ERROR);
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Thread creation failed");
		return -1;
	}
	pthread_attr_destroy(&attr);

	return 0;
}

void Radio_stop(void) {
	if (!radio_initialized)
		return;
	pthread_mutex_lock(&radio.control_mutex);
	radio.should_stop = true;
	radio.pending_sample_rate_change = false;
	radio.pending_audio_resume = false;
	radio.config_generation++;
	radio.applied_generation = radio.config_generation;
	pthread_cond_broadcast(&radio.control_cond);
	pthread_mutex_unlock(&radio.control_mutex);

	// Wake the stream and prefetch threads out of a connect or blocked read
	// on whichever socket each is using
	radio_net_cancel(&radio.stream_cancel);
	radio_net_cancel(&radio.prefetch_cancel);

	if (radio.thread_running) {
		pthread_join(radio.stream_thread, NULL);
		radio.thread_running = false;
	}

	// Wait for prefetch thread to finish
	if (hls_prefetch_thread_active) {
		pthread_join(hls_prefetch_thread, NULL);
		hls_prefetch_thread_active = false;
	}
	radio.hls_prefetch_ready = false;
	radio.hls_prefetch_segment = -1;
	free(radio.hls_segment_buf);
	free(radio.hls_prefetch_buf);
	radio.hls_segment_buf = NULL;
	radio.hls_prefetch_buf = NULL;
	radio.hls_segment_size = 0;
	radio.hls_prefetch_size = 0;

	// Cleanup SSL if active
	if (radio.use_ssl) {
		ssl_cleanup();
		radio.use_ssl = false;
	} else {
		radio_net_close(radio.socket_fd);
	}
	radio.socket_fd = -1;
	radio_net_cancel_reset(&radio.stream_cancel);
	radio_net_cancel_reset(&radio.prefetch_cancel);

	if (radio.mp3_initialized) {
		// Low-level drmp3dec doesn't need uninit
		radio.mp3_initialized = false;
		radio.mp3_sample_rate = 0;
	}

	if (radio.aac_initialized) {
		aacDecoder_Close(radio.aac_decoder);
		radio.aac_decoder = NULL;
		radio.aac_initialized = false;
		radio.aac_inbuf_size = 0;
		radio.aac_sample_rate = 0;
	}

	// Tear down the stream->device resampler
	if (radio.resampler) {
		src_delete(radio.resampler);
		radio.resampler = NULL;
	}
	radio.stream_rate = 0;
	radio.device_rate = 0;

	// Reset HLS state
	radio.stream_type = STREAM_TYPE_DIRECT;
	radio.ts_pid_detected = false;
	radio.ts_aac_pid = -1;

	// Clear album art
	album_art_clear();

	radio_state_store(RADIO_STATE_STOPPED);

	// Pause audio device when radio stops
	Player_pauseAudio();
}

RadioState Radio_getState(void) {
	return radio_state_load();
}

const char* Radio_getCurrentUrl(void) {
	return radio.current_url;
}

int Radio_findCurrentStationIndex(void) {
	const char* current_url = Radio_getCurrentUrl();
	if (!current_url || current_url[0] == '\0')
		return -1;

	RadioStation* stations;
	int station_count = Radio_getStations(&stations);
	for (int i = 0; i < station_count; i++) {
		if (strcmp(stations[i].url, current_url) == 0) {
			return i;
		}
	}
	return -1;
}

const RadioMetadata* Radio_getMetadata(void) {
	// Snapshot under the lock: the stream thread rewrites radio.metadata.
	// Only the UI thread calls this, so a static copy is safe to return.
	static RadioMetadata snapshot;
	pthread_mutex_lock(&meta_mutex);
	snapshot = radio.metadata;
	pthread_mutex_unlock(&meta_mutex);
	return &snapshot;
}

float Radio_getBufferLevel(void) {
	return (float)radio_ring_count_snapshot() / AUDIO_RING_SIZE;
}
#endif // !MUSIC_UI_BUILD

const char* Radio_getError(void) {
	return radio.error_msg;
}

#ifndef MUSIC_UI_BUILD
void Radio_update(void) {
	int requested_rate = 0;
	bool resume_audio = false;
	unsigned int generation = 0;
	pthread_mutex_lock(&radio.control_mutex);
	if (radio.pending_sample_rate_change) {
		requested_rate = radio.pending_sample_rate;
		resume_audio = radio.pending_audio_resume;
		generation = radio.config_generation;
		radio.pending_sample_rate_change = false;
		radio.pending_audio_resume = false;
	}
	if (requested_rate > 0 && !radio.should_stop && generation == radio.config_generation) {
		Player_setSampleRate(requested_rate);
		int actual_rate = Player_getOutputSampleRate();
		if (resume_audio && actual_rate > 0)
			Player_resumeAudio();
		radio.applied_sample_rate = actual_rate;
		radio.applied_generation = generation;
		pthread_cond_broadcast(&radio.control_cond);
	}
	pthread_mutex_unlock(&radio.control_mutex);

	// Check for buffer underrun while holding the same mutex used by the audio
	// callback and decoder ring writer.
	pthread_mutex_lock(&radio.audio_mutex);
	if (radio_state_load() == RADIO_STATE_PLAYING && radio.audio_ring_count < SAMPLE_RATE * 2 * 2)
		radio_state_store(RADIO_STATE_BUFFERING);
	pthread_mutex_unlock(&radio.audio_mutex);
}

int Radio_getAudioSamples(int16_t* buffer, int max_samples) {
	pthread_mutex_lock(&radio.audio_mutex);

	// Check for underrun and transition to buffering if needed
	// This provides faster response than waiting for Radio_update()
	// But continue to provide remaining audio to avoid abrupt silence
	if (radio_state_load() == RADIO_STATE_PLAYING && radio.audio_ring_count < SAMPLE_RATE * 2 * 2) {
		radio_state_store(RADIO_STATE_BUFFERING);
		// Don't return early - continue to drain remaining buffer smoothly
	}

	int samples_to_read = max_samples;
	if (samples_to_read > radio.audio_ring_count) {
		samples_to_read = radio.audio_ring_count;
	}

	for (int i = 0; i < samples_to_read; i++) {
		buffer[i] = radio.audio_ring[radio.audio_ring_read];
		radio.audio_ring_read = (radio.audio_ring_read + 1) % AUDIO_RING_SIZE;
	}
	radio.audio_ring_count -= samples_to_read;

	// Fill rest with silence
	for (int i = samples_to_read; i < max_samples; i++) {
		buffer[i] = 0;
	}

	pthread_mutex_unlock(&radio.audio_mutex);

	return samples_to_read;
}

bool Radio_isActive(void) {
	RadioState state = Radio_getState();
	return state != RADIO_STATE_STOPPED && state != RADIO_STATE_ERROR;
}
#endif // !MUSIC_UI_BUILD

#ifndef MUSIC_UI_BUILD
SDL_Surface* Radio_getArtwork(const RadioMetadata* metadata, unsigned int* revision) {
	SDL_Surface* artwork = album_art_get();
	if (revision)
		*revision = album_art_revision();
	if (!metadata || !album_art_matches(metadata->artist, metadata->title))
		return NULL;
	return artwork;
}
#endif // !MUSIC_UI_BUILD
