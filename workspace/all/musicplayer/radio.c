#define _GNU_SOURCE // For strcasestr
#include "radio.h"
#include "radio_catalog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h> // strcasecmp
#include <unistd.h>
#include <sys/stat.h>

#include "defines.h"
#include "api.h"

#ifndef MUSIC_UI_BUILD
#include "radio_net.h"
#include "album_art.h"
#include "radio_hls.h"
#include "http_location.h"
#include "tag_meta.h"
#include "player.h"
#include "audio_downmix.h"
#include <pthread.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <time.h>

#include "audio_manager.h"
#include <samplerate.h>

// SDL for rendering
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>

// mbedTLS for HTTPS support
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"

// MP3 streaming decoder (implementation is in player.c)
#include "audio/dr_mp3.h"

// AAC decoder (FDK-AAC)
#include <src/aacdecoder_lib.h>

// Audio format types for radio streams
typedef enum {
	RADIO_FORMAT_UNKNOWN = 0,
	RADIO_FORMAT_MP3,
	RADIO_FORMAT_AAC
} RadioAudioFormat;

// Stream types
typedef enum {
	STREAM_TYPE_DIRECT = 0, // Direct MP3/AAC stream (Shoutcast/Icecast)
	STREAM_TYPE_HLS			// HLS (m3u8 playlist)
} StreamType;

#define SAMPLE_RATE 48000
#define AUDIO_CHANNELS 2
// Ring buffer for decoded audio
#define AUDIO_RING_SIZE (SAMPLE_RATE * 2 * 10) // 10 seconds of stereo audio
#endif										   // !MUSIC_UI_BUILD

#define RADIO_STATIONS_FILE SHARED_USERDATA_PATH "/music-player/radio/stations.txt"

// Default radio stations
static RadioStation default_stations[] = {
	{"Hitz FM", "https://stream.rcs.revma.com/488kt4sbv4uvv", "Pop", "More the Hitz, One the Time"},
};

// Radio context
typedef struct {
	char error_msg[256];
	RadioStation stations[RADIO_MAX_STATIONS];
	int station_count;
	bool has_user_stations;

#ifndef MUSIC_UI_BUILD
	RadioState state;

	// Connection
	int socket_fd;
	char current_url[RADIO_MAX_URL];
	char redirect_url[RADIO_MAX_URL]; // For handling HTTP redirects

	// SSL/TLS support
	bool use_ssl;
	mbedtls_net_context ssl_net;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config ssl_conf;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context ctr_drbg;
	bool ssl_initialized;

	// ICY metadata
	int icy_metaint;	  // Bytes between metadata
	int bytes_until_meta; // Countdown to next metadata
	// A metadata block can straddle a recv() boundary; accumulate it here so
	// it is parsed whole instead of being dropped (which desyncs framing).
	uint8_t icy_meta_buf[4080]; // ICY spec cap: 255 * 16
	int icy_meta_len;			// total length of the in-progress block (0 = none)
	int icy_meta_got;			// bytes accumulated so far
	RadioMetadata metadata;

	// Stream buffer (raw network data)
	uint8_t* stream_buffer;
	int stream_buffer_size;
	int stream_buffer_pos;

	// Audio ring buffer (decoded PCM)
	int16_t* audio_ring;
	int audio_ring_write;
	int audio_ring_read;
	int audio_ring_count;
	pthread_mutex_t audio_mutex;

	// Audio format detection
	RadioAudioFormat audio_format;

	// MP3 decoder (low-level for streaming)
	drmp3dec mp3_decoder;
	bool mp3_initialized;
	int mp3_sample_rate;

	// AAC decoder (FDK-AAC)
	HANDLE_AACDECODER aac_decoder;
	bool aac_initialized;
	uint8_t aac_inbuf[768 * 2 * 2]; // Buffer for ADTS stream data
	int aac_inbuf_size;
	int aac_sample_rate;

	// HLS support
	StreamType stream_type;
	HLSContext hls;

	// HLS buffers, held only while an HLS station plays. The stream thread
	// owns the segment buffer, a running prefetch thread the prefetch buffer,
	// and a finished prefetch is taken by swapping the two
	uint8_t* hls_segment_buf; // Segment download buffer, demuxed in place
	int hls_segment_size;
	uint8_t* hls_prefetch_buf; // Prefetch buffer for next segment
	int hls_prefetch_size;
	int hls_prefetch_len;			  // Length of prefetched data
	bool hls_prefetch_whole;		  // The prefetched segment arrived complete
	int hls_prefetch_segment;		  // Which segment index is prefetched (-1 if none)
	volatile bool hls_prefetch_ready; // Is prefetch data ready to use?
	int hls_epoch;					  // Bumped whenever the live playlist is re-parsed;
									  // a prefetch tagged with a stale epoch is discarded
									  // (segment indices are renumbered on refresh)
	pthread_mutex_t hls_mutex;		  // Mutex for HLS prefetch and segments access

	// TS demuxer state
	int ts_aac_pid; // PID of AAC audio stream
	bool ts_pid_detected;

	// Threading
	pthread_t stream_thread;
	bool thread_running;
	bool should_stop;
	RadioNetCancel stream_cancel;
	RadioNetCancel prefetch_cancel;

	// Deferred audio configuration (the stream thread requests it; Radio_update
	// performs all Player/SDL operations and acknowledges the actual opened rate)
	bool pending_sample_rate_change;
	int pending_sample_rate;
	bool pending_audio_resume;
	unsigned int config_generation;
	unsigned int applied_generation;
	int applied_sample_rate;
	pthread_mutex_t control_mutex;
	pthread_cond_t control_cond;

	// Stream->device resampler (decode-thread side). The device opens at a
	// sink-compatible rate (AudioMgr_pickRate) and the ring always holds
	// device-rate samples, so ALSA plug never linear-resamples radio audio.
	SRC_STATE* resampler;
	double src_ratio;
	int stream_rate; // rate the decoder currently produces
	int device_rate; // rate the audio device is opened at
#endif				 // !MUSIC_UI_BUILD
} RadioContext;

static RadioContext radio = {0};
static time_t stations_mtime;
static off_t stations_size;
static bool stations_file_seen;

#ifndef MUSIC_UI_BUILD
// Guards radio.metadata: written by the stream thread, read by the UI
// thread via Radio_getMetadata()
static pthread_mutex_t meta_mutex = PTHREAD_MUTEX_INITIALIZER;

static RadioState radio_state_load(void) {
	return __atomic_load_n(&radio.state, __ATOMIC_ACQUIRE);
}

static void radio_state_store(RadioState state) {
	__atomic_store_n(&radio.state, state, __ATOMIC_RELEASE);
}

static int radio_ring_count_snapshot(void) {
	pthread_mutex_lock(&radio.audio_mutex);
	int count = radio.audio_ring_count;
	pthread_mutex_unlock(&radio.audio_mutex);
	return count;
}

static void radio_start_playing_if_buffered(void) {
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
static void radio_update_stream_rate(int stream_rate) {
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
static bool radio_configure_rate(int stream_rate) {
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
static void radio_push_samples(const int16_t* samples, int frames, int channels) {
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

// Initialize SSL/TLS (a failed HTTPS connect still falls back to plain HTTP
// in direct_connect)
static int ssl_init(const char* host) {
	if (radio_net_tls_setup(&radio.ssl_net, &radio.ssl, &radio.ssl_conf, &radio.entropy,
							&radio.ctr_drbg, "radio_client", host) != 0) {
		radio_net_tls_free(&radio.ssl_net, &radio.ssl, &radio.ssl_conf, &radio.entropy,
						   &radio.ctr_drbg, false);
		return -1;
	}
	radio.ssl_initialized = true;
	return 0;
}

// Cleanup SSL
static void ssl_cleanup(void) {
	if (radio.ssl_initialized) {
		radio_net_tls_free(&radio.ssl_net, &radio.ssl, &radio.ssl_conf, &radio.entropy,
						   &radio.ctr_drbg, true);
		radio.ssl_initialized = false;
	}
}

// Send wrapper (works with both HTTP and HTTPS)
static int radio_send(const void* buf, size_t len) {
	if (radio.use_ssl) {
		return mbedtls_ssl_write(&radio.ssl, buf, len);
	} else {
		return send(radio.socket_fd, buf, len, 0);
	}
}

// Receive wrapper (works with both HTTP and HTTPS)
static int radio_recv(void* buf, size_t len) {
	if (radio.use_ssl) {
		return mbedtls_ssl_read(&radio.ssl, buf, len);
	} else {
		return recv(radio.socket_fd, buf, len, 0);
	}
}

// Connect to stream server (supports HTTP and HTTPS)
static int connect_stream(const char* url) {
	char host[256], path[512];
	int port;
	bool is_https;
	int ret;

	if (radio_net_parse_url(url, host, 256, &port, path, 512, &is_https) != 0) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Invalid URL");
		return -1;
	}

	radio.use_ssl = is_https;

	if (is_https) {
		// Initialize SSL
		if (ssl_init(host) != 0) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL init failed");
			return -1;
		}

		// Bounded connect instead of mbedtls_net_connect, which has no
		// timeout; the fd is handed to mbedTLS
		radio.ssl_net.fd = radio_net_connect(host, port, 10);
		if (radio.ssl_net.fd < 0) {
			LOG_error("radio TCP connect failed/timed out host=%s\n", host);
			ssl_cleanup();
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Connection failed");
			return -1;
		}

		// Set socket for SSL
		mbedtls_ssl_set_bio(&radio.ssl, &radio.ssl_net,
							mbedtls_net_send, mbedtls_net_recv, NULL);

		// SSL handshake. The fd carries SO_RCVTIMEO, so a stalled peer fails
		// it with a receive error after ~10s; WANT_READ/WANT_WRITE only follow
		// a signal, and the deadline caps how long those retries go on.
		time_t handshake_deadline = time(NULL) + 15;
		while ((ret = mbedtls_ssl_handshake(&radio.ssl)) != 0) {
			// TLS 1.3: session ticket received means handshake is complete
			if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) {
				break;
			}
			if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
				LOG_error("mbedtls_ssl_handshake failed: -0x%04X host=%s\n", -ret, host);
				ssl_cleanup();
				snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL handshake failed (host=%s)", host);
				return -1;
			}
			if (time(NULL) >= handshake_deadline || radio.should_stop) {
				LOG_error("SSL handshake timeout host=%s\n", host);
				ssl_cleanup();
				snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL handshake timeout");
				return -1;
			}
			usleep(50000); // 50ms between retries
		}


		// Store socket fd for select() compatibility
		radio.socket_fd = radio.ssl_net.fd;
	} else {
		radio.socket_fd = radio_net_connect(host, port, 10);
		if (radio.socket_fd < 0) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Connection failed");
			return -1;
		}
	}

	// Send HTTP request with ICY headers
	char request[1024];
	snprintf(request, sizeof(request),
			 "GET %s HTTP/1.0\r\n"
			 "Host: %s\r\n"
			 "User-Agent: MusicPlayer/1.0\r\n"
			 "Accept: */*\r\n"
			 "Icy-MetaData: 1\r\n"
			 "Connection: close\r\n"
			 "\r\n",
			 path, host);

	if (radio_send(request, strlen(request)) < 0) {
		if (radio.use_ssl) {
			ssl_cleanup();
		} else {
			radio_net_close(radio.socket_fd);
		}
		radio.socket_fd = -1;
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Send failed");
		return -1;
	}

	return 0;
}

// Parse HTTP response headers
// Returns: 0 = success, 1 = redirect (check redirect_url), -1 = error
static int parse_headers(void) {
	// 8KB to match radio_net's header buffer — some stations send header blocks
	// larger than 4KB, and a too-small buffer exits before "\r\n\r\n", parsing
	// partial headers and then feeding the rest of the header bytes into the
	// audio decoder (startup garbage / misdetected format).
	char header_buf[8192];
	int header_pos = 0;
	char c;

	radio.redirect_url[0] = '\0';

	// Read headers until \r\n\r\n
	while (header_pos < sizeof(header_buf) - 1) {
		if (radio_recv(&c, 1) != 1) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Header read failed");
			return -1;
		}
		header_buf[header_pos++] = c;

		// Check for end of headers
		if (header_pos >= 4 &&
			header_buf[header_pos - 4] == '\r' && header_buf[header_pos - 3] == '\n' &&
			header_buf[header_pos - 2] == '\r' && header_buf[header_pos - 1] == '\n') {
			break;
		}
	}
	header_buf[header_pos] = '\0';


	// Check for HTTP or ICY response
	if (strncmp(header_buf, "HTTP/1.", 7) != 0 && strncmp(header_buf, "ICY", 3) != 0) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Invalid response");
		return -1;
	}

	// Check HTTP status code for redirects
	int http_status = 0;
	if (strncmp(header_buf, "HTTP/1.", 7) == 0) {
		// Parse status code (e.g., "HTTP/1.1 302 Found")
		char* status_start = header_buf + 9; // Skip "HTTP/1.X "
		http_status = atoi(status_start);

		// Check for redirect (301, 302, 303, 307, 308)
		if (http_status >= 300 && http_status < 400) {
			// Find Location header
			char* loc = strcasestr(header_buf, "\nLocation:");
			if (!loc)
				loc = strcasestr(header_buf, "\rlocation:");
			if (loc) {
				loc += 10; // Skip "Location:"
				while (*loc == ' ' || *loc == '\t')
					loc++; // Skip whitespace

				// Copy until end of line
				char* end = loc;
				while (*end && *end != '\r' && *end != '\n')
					end++;

				int len = end - loc;
				if (len > 0 && len < RADIO_MAX_URL) {
					strncpy(radio.redirect_url, loc, len);
					radio.redirect_url[len] = '\0';
					return 1; // Indicate redirect
				}
			}
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Redirect without Location");
			return -1;
		}

		// Check for error status
		if (http_status >= 400) {
			snprintf(radio.error_msg, sizeof(radio.error_msg), "HTTP error %d", http_status);
			return -1;
		}
	}

	// Parse ICY headers
	radio.icy_metaint = 0;
	pthread_mutex_lock(&meta_mutex);
	radio.metadata.bitrate = 0;
	radio.metadata.station_name[0] = '\0';
	radio.metadata.content_type[0] = '\0';

	char* line = strtok(header_buf, "\r\n");
	while (line) {
		if (strncasecmp(line, "icy-metaint:", 12) == 0) {
			radio.icy_metaint = atoi(line + 12);
		} else if (strncasecmp(line, "icy-br:", 7) == 0) {
			radio.metadata.bitrate = atoi(line + 7);
		} else if (strncasecmp(line, "icy-name:", 9) == 0) {
			// Trim leading space
			const char* name = line + 9;
			while (*name == ' ')
				name++;
			TagMeta_streamText(name, strlen(name), radio.metadata.station_name,
							   sizeof(radio.metadata.station_name));
		} else if (strncasecmp(line, "content-type:", 13) == 0) {
			strncpy(radio.metadata.content_type, line + 13, sizeof(radio.metadata.content_type) - 1);
		}
		line = strtok(NULL, "\r\n");
	}
	pthread_mutex_unlock(&meta_mutex);

	radio.bytes_until_meta = radio.icy_metaint;
	radio.icy_meta_len = 0;
	radio.icy_meta_got = 0;

	// Detect audio format from content type
	radio.audio_format = RADIO_FORMAT_MP3; // Default to MP3
	const char* ct = radio.metadata.content_type;
	if (ct[0]) {
		// Skip leading whitespace
		while (*ct == ' ')
			ct++;

		if (strcasestr(ct, "aac") != NULL ||
			strcasestr(ct, "mp4") != NULL ||
			strcasestr(ct, "m4a") != NULL) {
			radio.audio_format = RADIO_FORMAT_AAC;
		} else if (strcasestr(ct, "mpeg") != NULL ||
				   strcasestr(ct, "mp3") != NULL) {
			radio.audio_format = RADIO_FORMAT_MP3;
		} else if (strcasestr(ct, "ogg") != NULL || strcasestr(ct, "opus") != NULL ||
				   strcasestr(ct, "flac") != NULL) {
			// only MP3 and AAC decode; read as MP3 these buffer forever
			snprintf(radio.error_msg, sizeof(radio.error_msg), "Unsupported stream format");
			return -1;
		}
	}

	return 0;
}

// Parse ICY metadata block
static void parse_icy_metadata(const uint8_t* data, int len) {
	// Format: StreamTitle='Artist - Title';StreamUrl='...';
	char meta[4096];
	if (len >= sizeof(meta))
		len = sizeof(meta) - 1;
	memcpy(meta, data, len);
	meta[len] = '\0';

	// Find StreamTitle
	char* title_start = strstr(meta, "StreamTitle='");
	if (!title_start)
		return;
	title_start += 13;
	char* title_end = strchr(title_start, '\'');
	if (!title_end)
		return;
	*title_end = '\0';

	// Parse "Artist - Title" into locals, then publish under the lock so
	// the UI thread never sees a half-written pair
	char new_artist[256] = "";
	char new_title[256];
	TagMeta_streamText(title_start, strlen(title_start), new_title, sizeof(new_title));

	char* separator = strstr(new_title, " - ");
	if (separator) {
		*separator = '\0';
		strncpy(new_artist, new_title, sizeof(new_artist) - 1);
		new_artist[sizeof(new_artist) - 1] = '\0';
		memmove(new_title, separator + 3, strlen(separator + 3) + 1);
	}

	pthread_mutex_lock(&meta_mutex);
	int changed = strcmp(radio.metadata.artist, new_artist) != 0 ||
				  strcmp(radio.metadata.title, new_title) != 0;
	strcpy(radio.metadata.artist, new_artist);
	strcpy(radio.metadata.title, new_title);
	pthread_mutex_unlock(&meta_mutex);

	// Fetch album art if metadata changed
	if (changed)
		album_art_fetch(new_artist, new_title);
}

// ============== HLS SUPPORT ==============

// TS sync byte for container detection
#define TS_SYNC_BYTE 0x47


// Prefetch thread state
static pthread_t hls_prefetch_thread;
static volatile bool hls_prefetch_thread_active = false;

// Fetches a whole segment into *buf, doubling the buffer and fetching again
// while the segment does not fit (a cut segment would skip seconds of audio).
// *whole is false when only part of the segment could be had.
static int hls_fetch_segment(const char* url, uint8_t** buf, int* size, bool* whole) {
	for (;;) {
		RadioNetBody body;
		int len = radio_net_fetch_body(url, *buf, *size, &body);
		*whole = !body.truncated && !body.cut_short;
		if (len <= 0 || !body.truncated || radio.should_stop)
			return len;
		uint8_t* grown = *size < HLS_SEGMENT_BUF_MAX ? realloc(*buf, (size_t)*size * 2) : NULL;
		if (!grown) {
			LOG_error("[HLS] segment over %d bytes, its end is skipped: %s\n", *size - 1, url);
			return len;
		}
		*buf = grown;
		*size *= 2;
	}
}

// HLS segment prefetch worker thread
static void* hls_prefetch_thread_func(void* arg) {
	int seg_idx = (int)(intptr_t)arg;
	radio_net_cancel_bind(&radio.prefetch_cancel);

	// Validate segment index under mutex and capture the playlist epoch this
	// prefetch belongs to.
	pthread_mutex_lock(&radio.hls_mutex);
	if (seg_idx < 0 || seg_idx >= radio.hls.segment_count || radio.should_stop) {
		pthread_mutex_unlock(&radio.hls_mutex);
		return NULL;
	}
	int my_epoch = radio.hls_epoch;

	// Copy URL to local buffer to avoid use-after-free
	char local_url[HLS_MAX_URL_LEN];
	strncpy(local_url, radio.hls.segments[seg_idx].url, HLS_MAX_URL_LEN - 1);
	local_url[HLS_MAX_URL_LEN - 1] = '\0';
	pthread_mutex_unlock(&radio.hls_mutex);

	if (local_url[0] == '\0') {
		return NULL;
	}

	// Fetch segment into prefetch buffer (outside mutex - network I/O)
	uint8_t* buf = radio.hls_prefetch_buf;
	int size = radio.hls_prefetch_size;
	bool whole = false;
	int len = hls_fetch_segment(local_url, &buf, &size, &whole);

	// Only mark ready if the fetch succeeded, we're not stopping, AND the
	// playlist wasn't re-parsed while we fetched (a refresh renumbers segments,
	// so seg_idx would now point at a different URL).
	pthread_mutex_lock(&radio.hls_mutex);
	radio.hls_prefetch_buf = buf;
	radio.hls_prefetch_size = size;
	if (len > 0 && !radio.should_stop && radio.hls_epoch == my_epoch) {
		radio.hls_prefetch_len = len;
		radio.hls_prefetch_whole = whole;
		radio.hls_prefetch_segment = seg_idx;
		radio.hls_prefetch_ready = true;
	}
	pthread_mutex_unlock(&radio.hls_mutex);

	return NULL;
}

// Start prefetching a segment in the background
static void start_segment_prefetch(int segment_idx) {
	if (radio.should_stop)
		return;

	// Wait for previous prefetch thread to complete
	if (hls_prefetch_thread_active) {
		pthread_join(hls_prefetch_thread, NULL);
		hls_prefetch_thread_active = false;
	}

	// The joined thread may have just finished: keep its data if it is the
	// wanted segment, otherwise it is stale and the buffer is free again
	pthread_mutex_lock(&radio.hls_mutex);
	bool have = radio.hls_prefetch_ready && radio.hls_prefetch_segment == segment_idx;
	radio.hls_prefetch_ready = have;
	pthread_mutex_unlock(&radio.hls_mutex);
	if (have)
		return;

	// Validate segment index
	if (segment_idx < 0 || segment_idx >= radio.hls.segment_count) {
		return;
	}

	// Start prefetch thread
	if (pthread_create(&hls_prefetch_thread, NULL, hls_prefetch_thread_func,
					   (void*)(intptr_t)segment_idx) == 0) {
		hls_prefetch_thread_active = true;
	}
}

// Feeds one segment's ADTS bytes to the decoder and plays every whole frame.
// A frame cut by the segment end stays queued inside the decoder and is
// completed by the next segment's bytes. Returns false when stopping.
static bool hls_decode_aac(const uint8_t* data, int len) {
	int pos = 0;
	while (!radio.should_stop) {
		// Backpressure INSIDE the decode loop: the pre-fetch gate only
		// leaves ~1s of headroom, then a whole multi-second segment is
		// decoded at once and the overflow is silently dropped by
		// radio_ring_write. Pause here until the callback drains the ring.
		while (radio_ring_count_snapshot() > AUDIO_RING_SIZE * 9 / 10 && !radio.should_stop) {
			usleep(20000); // 20ms
		}
		if (radio.should_stop)
			break;

		UINT free_before = 0;
		aacDecoder_GetFreeBytes(radio.aac_decoder, &free_before);
		int filled = 0;
		if (pos < len) {
			UCHAR* inBuffer[] = {(UCHAR*)data + pos};
			UINT inBufferLength[] = {(UINT)(len - pos)};
			UINT bytesValid[] = {(UINT)(len - pos)};
			aacDecoder_Fill(radio.aac_decoder, inBuffer, inBufferLength, bytesValid);
			filled = (len - pos) - (int)bytesValid[0];
			pos += filled;
		}

		INT_PCM decode_buf[2048 * 2]; // HE-AAC can output 2048 frames stereo
		AAC_DECODER_ERROR err = aacDecoder_DecodeFrame(radio.aac_decoder, decode_buf, sizeof(decode_buf) / sizeof(INT_PCM), 0);

		if (IS_OUTPUT_VALID(err)) {
			CStreamInfo* info = aacDecoder_GetStreamInfo(radio.aac_decoder);

			// Update sample rate/channels on first successful decode
			if (info && radio.aac_sample_rate == 0 && info->sampleRate > 0) {
				radio.aac_sample_rate = info->sampleRate;
				// Open device at a sink-compatible rate; resample in-app
				if (!radio_configure_rate(info->sampleRate))
					return false;
			} else if (info && info->sampleRate > 0 && info->sampleRate != radio.aac_sample_rate) {
				// Station changed rate mid-stream — rebuild resampler only
				radio.aac_sample_rate = info->sampleRate;
				radio_update_stream_rate(info->sampleRate);
			}

			if (info && info->frameSize > 0)
				radio_push_samples(decode_buf, info->frameSize, info->numChannels);
		} else if (err == AAC_DEC_NOT_ENOUGH_BITS) {
			if (pos >= len)
				break;
			// Input left but none taken: the queued bytes (a bad header claiming
			// a frame larger than the decoder buffer) can never complete
			if (filled == 0)
				aacDecoder_SetParam(radio.aac_decoder, AAC_TPDEC_CLEAR_BUFFER, 1);
		} else {
			UINT free_after = 0;
			aacDecoder_GetFreeBytes(radio.aac_decoder, &free_after);
			// An error that took no input and freed nothing would repeat
			// forever: drop the queued bytes so decoding resyncs on new input
			if (filled == 0 && free_after <= free_before)
				aacDecoder_SetParam(radio.aac_decoder, AAC_TPDEC_CLEAR_BUFFER, 1);
		}
	}
	return !radio.should_stop;
}

// Consecutive failed playlist refreshes before a live HLS stream gives up.
#define HLS_MAX_REFRESH_FAILURES 5

// Sleeps in 100 ms steps so a stop request is not held up.
static void hls_wait_ms(int ms) {
	for (int t = 0; t < ms && !radio.should_stop; t += 100)
		usleep(100000);
}

// HLS streaming thread
static void* hls_stream_thread_func(void* arg) {
	(void)arg;

	// Freed again by Radio_stop once this thread and the prefetch are joined
	radio.hls_segment_buf = malloc(HLS_SEGMENT_BUF_SIZE);
	radio.hls_segment_size = HLS_SEGMENT_BUF_SIZE;
	radio.hls_prefetch_buf = malloc(HLS_SEGMENT_BUF_SIZE);
	radio.hls_prefetch_size = HLS_SEGMENT_BUF_SIZE;
	if (!radio.hls_segment_buf || !radio.hls_prefetch_buf) {
		radio_state_store(RADIO_STATE_ERROR);
		snprintf(radio.error_msg, sizeof(radio.error_msg), "HLS buffers not allocated");
		return NULL;
	}

	// Initialize FDK-AAC decoder (TT_MP4_ADTS for ADTS-framed AAC in HLS segments)
	radio.aac_decoder = aacDecoder_Open(TT_MP4_ADTS, 1);
	if (!radio.aac_decoder) {
		radio_state_store(RADIO_STATE_ERROR);
		snprintf(radio.error_msg, sizeof(radio.error_msg), "AAC decoder init failed");
		return NULL;
	}
	// decode_buf holds 2048 stereo frames: mix multichannel streams to stereo
	aacDecoder_SetParam(radio.aac_decoder, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);
	radio.aac_initialized = true;
	radio.aac_inbuf_size = 0;
	radio.aac_sample_rate = 0; // Will be set on first frame

	radio_state_store(RADIO_STATE_BUFFERING);

	int refresh_failures = 0;
	while (!radio.should_stop) {
		// Check if we need to refresh the playlist (live streams, or a finished
		// playlist longer than the segments kept at once)
		if ((radio.hls.is_live || radio.hls.has_more) && radio.hls.current_segment >= radio.hls.segment_count) {
			// Fetch updated playlist
			char* playlist = radio_hls_fetch_playlist(radio.current_url);
			if (!playlist && ++refresh_failures >= HLS_MAX_REFRESH_FAILURES) {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Failed to fetch playlist");
				radio_state_store(RADIO_STATE_ERROR);
				break;
			}
			if (playlist) {
				refresh_failures = 0;
				char base_url[HLS_MAX_URL_LEN];
				radio_hls_get_base_url(radio.current_url, base_url, HLS_MAX_URL_LEN);

				// Rewrite segments[] under the lock (the prefetch thread reads
				// it), bump the epoch so any in-flight prefetch is discarded,
				// and drop the current prefetch (its index is now stale).
				pthread_mutex_lock(&radio.hls_mutex);
				radio_hls_parse_playlist(&radio.hls, playlist, base_url);
				radio.hls_epoch++;
				radio.hls_prefetch_ready = false;
				radio.hls_prefetch_segment = -1;

				// Skip segments we've already played based on last_played_sequence
				// media_sequence is the sequence number of the first segment in the new playlist
				// We want to start at last_played_sequence + 1
				if (radio.hls.last_played_sequence >= 0) {
					int next_seq = radio.hls.last_played_sequence + 1;
					int start_idx = next_seq - radio.hls.media_sequence;
					if (start_idx < 0)
						start_idx = 0;
					if (start_idx > radio.hls.segment_count)
						start_idx = radio.hls.segment_count;
					radio.hls.current_segment = start_idx;
				} else {
					radio.hls.current_segment = radio_hls_live_start_index(&radio.hls);
				}
				pthread_mutex_unlock(&radio.hls_mutex);
				free(playlist);
			}

			// No new segment yet: the server adds one about every target
			// duration, so asking sooner only costs requests. After a failed
			// fetch, wait longer each time.
			if (radio.hls.current_segment >= radio.hls.segment_count) {
				int wait_ms = refresh_failures ? refresh_failures * 1000
											   : (int)(radio.hls.target_duration * 500.0f);
				hls_wait_ms(wait_ms < 100 ? 100 : wait_ms);
				continue;
			}
		}

		// Get next segment
		if (radio.hls.current_segment >= radio.hls.segment_count) {
			if (!radio.hls.is_live) {
				// End of stream
				break;
			}
			usleep(100000);
			continue;
		}

		// Wait if buffer is nearly full to prevent overflow
		// Use high threshold (90%) and short wait to minimize network fetch delays
		while (radio_ring_count_snapshot() > AUDIO_RING_SIZE * 9 / 10 && !radio.should_stop) {
			usleep(50000); // 50ms - short wait, check frequently
		}
		if (radio.should_stop)
			break;

		// Validate segment index
		if (radio.hls.current_segment < 0 || radio.hls.current_segment >= HLS_MAX_SEGMENTS) {
			LOG_error("[HLS] Invalid segment index: %d\n", radio.hls.current_segment);
			break;
		}

		const char* seg_url = radio.hls.segments[radio.hls.current_segment].url;
		const char* seg_title = radio.hls.segments[radio.hls.current_segment].title;
		const char* seg_artist = radio.hls.segments[radio.hls.current_segment].artist;

		// Save old metadata BEFORE any updates to detect changes for album art fetch
		char old_artist[256], old_title[256];
		pthread_mutex_lock(&meta_mutex);
		strncpy(old_artist, radio.metadata.artist, sizeof(old_artist) - 1);
		old_artist[sizeof(old_artist) - 1] = '\0';
		strncpy(old_title, radio.metadata.title, sizeof(old_title) - 1);
		old_title[sizeof(old_title) - 1] = '\0';

		// Update metadata from EXTINF if available (non-empty)
		if (seg_title && seg_title[0] != '\0') {
			strncpy(radio.metadata.title, seg_title, sizeof(radio.metadata.title) - 1);
		}
		if (seg_artist && seg_artist[0] != '\0' && strcmp(seg_artist, " ") != 0) {
			strncpy(radio.metadata.artist, seg_artist, sizeof(radio.metadata.artist) - 1);
		}
		pthread_mutex_unlock(&meta_mutex);

		// Validate URL
		if (!seg_url || seg_url[0] == '\0') {
			LOG_error("[HLS] Empty segment URL at index %d\n", radio.hls.current_segment);
			radio.hls.current_segment++;
			continue;
		}

		// Check if segment was already prefetched (protected by mutex)
		int seg_len;
		bool seg_whole = false;
		bool use_prefetch = false;
		pthread_mutex_lock(&radio.hls_mutex);
		if (radio.hls_prefetch_ready &&
			radio.hls_prefetch_segment == radio.hls.current_segment) {
			// Use prefetched data - instant, no network wait: take the
			// prefetch buffer and leave ours for the next prefetch
			uint8_t* buf = radio.hls_segment_buf;
			int size = radio.hls_segment_size;
			radio.hls_segment_buf = radio.hls_prefetch_buf;
			radio.hls_segment_size = radio.hls_prefetch_size;
			radio.hls_prefetch_buf = buf;
			radio.hls_prefetch_size = size;
			seg_len = radio.hls_prefetch_len;
			seg_whole = radio.hls_prefetch_whole;
			radio.hls_prefetch_ready = false;
			use_prefetch = true;
		}
		pthread_mutex_unlock(&radio.hls_mutex);

		if (!use_prefetch) {
			// Fallback: fetch synchronously (first segment or prefetch not ready)
			// Retry up to 3 times on failure with short delays
			int retry_count = 0;
			const int max_retries = 3;
			while (retry_count < max_retries) {
				seg_len = hls_fetch_segment(seg_url, &radio.hls_segment_buf, &radio.hls_segment_size,
											&seg_whole);
				if (seg_len > 0)
					break;
				retry_count++;
				if (retry_count < max_retries && !radio.should_stop) {
					usleep(100000 * retry_count); // 100ms, 200ms, 300ms delays
				}
			}
			if (seg_len <= 0) {
				LOG_error("[HLS] Failed to fetch segment after %d retries: %s\n", max_retries, seg_url);
				radio.hls.current_segment++;
				continue;
			}
		}

		// Start prefetching next segment in background while we process current one
		int next_seg = radio.hls.current_segment + 1;
		pthread_mutex_lock(&radio.hls_mutex);
		bool should_prefetch = next_seg < radio.hls.segment_count &&
							   !(radio.hls_prefetch_ready && radio.hls_prefetch_segment == next_seg);
		pthread_mutex_unlock(&radio.hls_mutex);
		if (should_prefetch) {
			start_segment_prefetch(next_seg);
		}

		uint8_t* segment_buf = radio.hls_segment_buf;

		// Calculate and update bitrate from segment size and duration
		float seg_duration = radio.hls.segments[radio.hls.current_segment].duration;
		if (seg_duration > 0) {
			int bitrate = (int)((seg_len * 8.0f) / (seg_duration * 1000.0f));
			if (bitrate > 0 && bitrate < 1000) { // Sanity check (0-1000 kbps)
				pthread_mutex_lock(&meta_mutex);
				radio.metadata.bitrate = bitrate;
				pthread_mutex_unlock(&meta_mutex);
			}
		}

		// Check for ID3 metadata at start of segment (common in HLS radio streams)
		char id3_artist[256] = "", id3_title[256] = "";
		int id3_skip = radio_hls_parse_id3_metadata(segment_buf, seg_len,
													id3_artist, sizeof(id3_artist),
													id3_title, sizeof(id3_title));
		if (id3_skip > 0) {
			// Update metadata if ID3 tags found
			pthread_mutex_lock(&meta_mutex);
			if (id3_artist[0])
				strncpy(radio.metadata.artist, id3_artist, sizeof(radio.metadata.artist) - 1);
			if (id3_title[0])
				strncpy(radio.metadata.title, id3_title, sizeof(radio.metadata.title) - 1);
			pthread_mutex_unlock(&meta_mutex);
			// Adjust buffer to skip ID3 tag
			seg_len -= id3_skip;
			memmove(segment_buf, segment_buf + id3_skip, seg_len);
		}

		// Fetch album art if metadata changed (from either EXTINF or ID3)
		char now_artist[256], now_title[256];
		pthread_mutex_lock(&meta_mutex);
		strncpy(now_artist, radio.metadata.artist, sizeof(now_artist) - 1);
		now_artist[sizeof(now_artist) - 1] = '\0';
		strncpy(now_title, radio.metadata.title, sizeof(now_title) - 1);
		now_title[sizeof(now_title) - 1] = '\0';
		pthread_mutex_unlock(&meta_mutex);
		if (strcmp(old_artist, now_artist) != 0 ||
			strcmp(old_title, now_title) != 0) {
			album_art_fetch(now_artist, now_title);
		}

		// Check if segment is MPEG-TS (starts with 0x47) or raw AAC (starts with 0xFF for ADTS)
		int aac_len = seg_len;
		if (seg_len > 0 && segment_buf[0] == TS_SYNC_BYTE) {
			// MPEG-TS container - demux the AAC in place. The bound is the whole
			// buffer, not seg_len: the demuxer stops 1 KB short of its bound, and
			// audio (at most 184 of every 188 bytes) never gets that close to it
			aac_len = radio_hls_demux_ts(segment_buf, seg_len, segment_buf, radio.hls_segment_size,
										 &radio.ts_aac_pid, &radio.ts_pid_detected);
		}

		// A frame left queued in the decoder only continues into the segment
		// right after it; drop it before a jump (expired or failed segments)
		int sequence = radio.hls.media_sequence + radio.hls.current_segment;
		if (radio.hls.last_played_sequence >= 0 && sequence != radio.hls.last_played_sequence + 1)
			aacDecoder_SetParam(radio.aac_decoder, AAC_TPDEC_CLEAR_BUFFER, 1);

		if (aac_len > 0 && !hls_decode_aac(segment_buf, aac_len))
			return NULL;
		// The end of a cut segment is half a frame the next segment cannot
		// complete
		if (!seg_whole || aac_len <= 0)
			aacDecoder_SetParam(radio.aac_decoder, AAC_TPDEC_CLEAR_BUFFER, 1);

		// Transition to PLAYING once the ring is ~2/3 full
		radio_start_playing_if_buffered();

		// Track the sequence number of the segment we just played (before incrementing)
		radio.hls.last_played_sequence = radio.hls.media_sequence + radio.hls.current_segment;

		radio.hls.current_segment++;
	}

	return NULL;
}

// Find MP3 sync word in buffer
// Returns offset to sync word, or -1 if not found
static int find_mp3_sync(const uint8_t* buf, int size) {
	for (int i = 0; i < size - 1; i++) {
		// MP3 sync: 0xFF followed by 0xE0-0xFF (11 bits set)
		if (buf[i] == 0xFF && (buf[i + 1] & 0xE0) == 0xE0) {
			return i;
		}
	}
	return -1;
}

// Streaming thread
static void* stream_thread_func(void* arg) {
	(void)arg; // Unused
	uint8_t recv_buf[8192];

	while (!radio.should_stop && radio.socket_fd >= 0) {
		bool has_data = false;

		// Verify SSL context is valid before use
		if (radio.use_ssl && !radio.ssl_initialized) {
			radio_state_store(RADIO_STATE_ERROR);
			snprintf(radio.error_msg, sizeof(radio.error_msg), "SSL context invalid");
			break;
		}

		// For SSL, check if there's pending data in the SSL buffer first
		if (radio.use_ssl && radio.ssl_initialized && mbedtls_ssl_get_bytes_avail(&radio.ssl) > 0) {
			has_data = true;
		}

		// If no pending SSL data, use select to wait for socket data
		if (!has_data) {
			fd_set read_fds;
			FD_ZERO(&read_fds);
			FD_SET(radio.socket_fd, &read_fds);

			struct timeval tv = {0, 100000}; // 100ms timeout
			int ret = select(radio.socket_fd + 1, &read_fds, NULL, NULL, &tv);

			if (ret < 0) {
				radio_state_store(RADIO_STATE_ERROR);
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Select error");
				break;
			}

			if (ret == 0)
				continue; // Timeout, check should_stop
			has_data = true;
		}

		// Receive data
		int bytes_read = radio_recv(recv_buf, sizeof(recv_buf));
		if (bytes_read <= 0) {
			// For SSL, check if it's a non-fatal error
			if (radio.use_ssl && (bytes_read == MBEDTLS_ERR_SSL_WANT_READ ||
								  bytes_read == MBEDTLS_ERR_SSL_WANT_WRITE ||
								  bytes_read == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)) {
				continue; // Retry
			}
			// No reconnection: the user retries
			radio_state_store(RADIO_STATE_ERROR);
			if (bytes_read == 0) {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Stream ended - server closed connection");
			} else {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Network error - connection lost");
			}
			break;
		}

		// Process received data
		int i = 0;
		while (i < bytes_read && !radio.should_stop) {
			// Collecting a metadata block (possibly across recv boundaries):
			// take what's here, parse only once the whole block has arrived.
			if (radio.icy_meta_len > 0) {
				int need = radio.icy_meta_len - radio.icy_meta_got;
				int avail = bytes_read - i;
				int take = avail < need ? avail : need;
				memcpy(radio.icy_meta_buf + radio.icy_meta_got, &recv_buf[i], take);
				radio.icy_meta_got += take;
				i += take;
				if (radio.icy_meta_got == radio.icy_meta_len) {
					parse_icy_metadata(radio.icy_meta_buf, radio.icy_meta_len);
					radio.icy_meta_len = 0;
					radio.icy_meta_got = 0;
					radio.bytes_until_meta = radio.icy_metaint;
				}
				continue;
			}

			if (radio.icy_metaint > 0 && radio.bytes_until_meta == 0) {
				// Metadata length byte (block size = byte * 16, max 4080)
				int meta_len = recv_buf[i++] * 16;
				if (meta_len > 4080) {
					LOG_error("ICY metadata too large: %d bytes\n", meta_len);
					meta_len = 0; // Skip invalid metadata
				}
				if (meta_len == 0) {
					// Zero-length block: no metadata change this interval
					radio.bytes_until_meta = radio.icy_metaint;
				} else {
					// Start collecting; the block above finishes it (this recv
					// or a later one), so a straddling block is never dropped.
					radio.icy_meta_len = meta_len;
					radio.icy_meta_got = 0;
				}
			} else {
				// Calculate how many bytes to copy
				int bytes_to_copy = bytes_read - i;
				if (radio.icy_metaint > 0 && bytes_to_copy > radio.bytes_until_meta) {
					bytes_to_copy = radio.bytes_until_meta;
				}

				// Add to stream buffer if space available
				if (radio.stream_buffer_pos + bytes_to_copy <= radio.stream_buffer_size) {
					memcpy(radio.stream_buffer + radio.stream_buffer_pos, &recv_buf[i], bytes_to_copy);
					radio.stream_buffer_pos += bytes_to_copy;
				}

				i += bytes_to_copy;
				if (radio.icy_metaint > 0) {
					radio.bytes_until_meta -= bytes_to_copy;
				}
			}
		}

		// Initialize decoder once we have enough data
		if (radio.stream_buffer_pos >= 16384) {
			if (radio.audio_format == RADIO_FORMAT_AAC && !radio.aac_initialized) {
				// Initialize FDK-AAC decoder (TT_MP4_ADTS for ADTS-framed AAC streams)
				radio.aac_decoder = aacDecoder_Open(TT_MP4_ADTS, 1);
				if (radio.aac_decoder) {
					// decode_buf holds 2048 stereo frames: mix multichannel to stereo
					aacDecoder_SetParam(radio.aac_decoder, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);
					radio.aac_initialized = true;
					radio.aac_inbuf_size = 0;
					radio.aac_sample_rate = 0; // Will be set on first frame
					radio_state_store(RADIO_STATE_BUFFERING);
				} else {
					LOG_error("AAC decoder init failed\n");
				}
			} else if (radio.audio_format == RADIO_FORMAT_MP3 && !radio.mp3_initialized) {
				// Initialize low-level MP3 decoder for streaming

				// Find MP3 sync word first
				int sync_offset = find_mp3_sync(radio.stream_buffer, radio.stream_buffer_pos);
				if (sync_offset >= 0) {
					// Skip to sync word
					if (sync_offset > 0) {
						memmove(radio.stream_buffer, radio.stream_buffer + sync_offset,
								radio.stream_buffer_pos - sync_offset);
						radio.stream_buffer_pos -= sync_offset;
					}

					// Initialize low-level decoder
					drmp3dec_init(&radio.mp3_decoder);
					radio.mp3_initialized = true;
					radio.mp3_sample_rate = 0; // Will be set on first frame
					radio_state_store(RADIO_STATE_BUFFERING);
				} else {
					LOG_error("No MP3 sync found in buffer\n");
				}
			}
		}

		// Decode audio based on format
		if (radio.audio_format == RADIO_FORMAT_AAC && radio.aac_initialized && radio.stream_buffer_pos >= 4096) {
			// AAC decoding
			// Copy data to AAC input buffer
			int copy_size = radio.stream_buffer_pos;
			if (radio.aac_inbuf_size + copy_size > sizeof(radio.aac_inbuf)) {
				copy_size = sizeof(radio.aac_inbuf) - radio.aac_inbuf_size;
			}
			if (copy_size > 0) {
				memcpy(radio.aac_inbuf + radio.aac_inbuf_size, radio.stream_buffer, copy_size);
				radio.aac_inbuf_size += copy_size;
				// Shift stream buffer
				memmove(radio.stream_buffer, radio.stream_buffer + copy_size, radio.stream_buffer_pos - copy_size);
				radio.stream_buffer_pos -= copy_size;
			}

			// Decode AAC frames using FDK-AAC (handles ADTS sync internally)
			while (radio.aac_inbuf_size >= 768) {
				// Feed data to FDK-AAC
				UCHAR* inBuffer[] = {radio.aac_inbuf};
				UINT inBufferLength[] = {(UINT)radio.aac_inbuf_size};
				UINT bytesValid[] = {(UINT)radio.aac_inbuf_size};

				aacDecoder_Fill(radio.aac_decoder, inBuffer, inBufferLength, bytesValid);

				// Decode one frame
				INT_PCM decode_buf[2048 * 2]; // HE-AAC can output 2048 frames stereo
				AAC_DECODER_ERROR err = aacDecoder_DecodeFrame(radio.aac_decoder, decode_buf, sizeof(decode_buf) / sizeof(INT_PCM), 0);

				// Consume the data that FDK-AAC processed
				int consumed = radio.aac_inbuf_size - bytesValid[0];
				if (consumed > 0) {
					memmove(radio.aac_inbuf, radio.aac_inbuf + consumed, bytesValid[0]);
					radio.aac_inbuf_size = bytesValid[0];
				}

				if (IS_OUTPUT_VALID(err)) {
					CStreamInfo* info = aacDecoder_GetStreamInfo(radio.aac_decoder);

					// Update sample rate/channels on first successful decode
					if (info && radio.aac_sample_rate == 0 && info->sampleRate > 0) {
						radio.aac_sample_rate = info->sampleRate;
						// Open device at a sink-compatible rate; resample in-app
						if (!radio_configure_rate(info->sampleRate))
							return NULL;
					} else if (info && info->sampleRate > 0 && info->sampleRate != radio.aac_sample_rate) {
						// Station changed rate mid-stream — rebuild resampler only
						radio.aac_sample_rate = info->sampleRate;
						radio_update_stream_rate(info->sampleRate);
					}

					if (info && info->frameSize > 0) {
						radio_push_samples(decode_buf, info->frameSize, info->numChannels);
					}
				} else if (err == AAC_DEC_NOT_ENOUGH_BITS) {
					// Need more data
					break;
				} else if (err == AAC_DEC_TRANSPORT_SYNC_ERROR) {
					// Sync lost, skip a byte if nothing was consumed
					if (consumed == 0 && radio.aac_inbuf_size > 0) {
						memmove(radio.aac_inbuf, radio.aac_inbuf + 1, radio.aac_inbuf_size - 1);
						radio.aac_inbuf_size--;
					}
				} else {
					// Other error, skip a byte and try again
					if (consumed == 0 && radio.aac_inbuf_size > 0) {
						memmove(radio.aac_inbuf, radio.aac_inbuf + 1, radio.aac_inbuf_size - 1);
						radio.aac_inbuf_size--;
					}
				}
			}

			// Update state based on buffer level
			radio_start_playing_if_buffered();
		} else if (radio.audio_format == RADIO_FORMAT_MP3 && radio.mp3_initialized && radio.stream_buffer_pos >= 1024) {
			// MP3 decoding using low-level frame decoder
			// DRMP3_MAX_SAMPLES_PER_FRAME = 1152*2 = 2304
			int16_t decode_buf[2304 * 2]; // Stereo samples
			drmp3dec_frame_info frame_info;

			// Decode frames while we have data
			while (radio.stream_buffer_pos >= 512) {
				// Find sync word
				int sync_offset = find_mp3_sync(radio.stream_buffer, radio.stream_buffer_pos);
				if (sync_offset < 0) {
					// No sync found, keep last few bytes in case sync spans buffer boundary
					if (radio.stream_buffer_pos > 4) {
						memmove(radio.stream_buffer, radio.stream_buffer + radio.stream_buffer_pos - 4, 4);
						radio.stream_buffer_pos = 4;
					}
					break;
				}

				// Skip to sync
				if (sync_offset > 0) {
					memmove(radio.stream_buffer, radio.stream_buffer + sync_offset,
							radio.stream_buffer_pos - sync_offset);
					radio.stream_buffer_pos -= sync_offset;
				}

				// Decode frame
				int samples = drmp3dec_decode_frame(&radio.mp3_decoder,
													radio.stream_buffer,
													radio.stream_buffer_pos,
													decode_buf,
													&frame_info);

				if (samples > 0 && frame_info.frame_bytes > 0) {
					// Update sample rate/channels on first successful decode
					if (radio.mp3_sample_rate == 0) {
						radio.mp3_sample_rate = frame_info.sample_rate;
						// Open device at a sink-compatible rate; resample in-app
						if (!radio_configure_rate(frame_info.sample_rate))
							return NULL;
					} else if (frame_info.sample_rate > 0 &&
							   frame_info.sample_rate != radio.mp3_sample_rate) {
						// Station changed rate mid-stream — rebuild resampler only
						radio.mp3_sample_rate = frame_info.sample_rate;
						radio_update_stream_rate(frame_info.sample_rate);
					}

					// Consume the frame
					memmove(radio.stream_buffer, radio.stream_buffer + frame_info.frame_bytes,
							radio.stream_buffer_pos - frame_info.frame_bytes);
					radio.stream_buffer_pos -= frame_info.frame_bytes;

					radio_push_samples(decode_buf, samples, frame_info.channels);
				} else if (frame_info.frame_bytes > 0) {
					// Invalid frame, skip it
					memmove(radio.stream_buffer, radio.stream_buffer + frame_info.frame_bytes,
							radio.stream_buffer_pos - frame_info.frame_bytes);
					radio.stream_buffer_pos -= frame_info.frame_bytes;
				} else {
					// Need more data
					break;
				}
			}

			// Update state based on buffer level
			radio_start_playing_if_buffered();
		}

		// If buffering and have enough data
		if (radio_state_load() == RADIO_STATE_CONNECTING && radio.stream_buffer_pos > 0) {
			radio_state_store(RADIO_STATE_BUFFERING);
		}
	}

	return NULL;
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

static void note_stations_file(void) {
	struct stat st;
	if (stat(RADIO_STATIONS_FILE, &st) == 0) {
		stations_mtime = st.st_mtime;
		stations_size = st.st_size;
		stations_file_seen = true;
	}
}

static void reload_stations_if_changed(void) {
	struct stat st;
	if (stat(RADIO_STATIONS_FILE, &st) == 0 &&
		(!stations_file_seen || st.st_mtime != stations_mtime || st.st_size != stations_size))
		Radio_loadStations();
}

int Radio_getStations(RadioStation** stations) {
	reload_stations_if_changed();
	*stations = radio.stations;
	return radio.station_count;
}

int Radio_addStation(const char* name, const char* url, const char* genre, const char* slogan) {
	if (radio.station_count >= RADIO_MAX_STATIONS)
		return -1;

	RadioStation* s = &radio.stations[radio.station_count];
	strncpy(s->name, name, RADIO_MAX_NAME - 1);
	strncpy(s->url, url, RADIO_MAX_URL - 1);
	strncpy(s->genre, genre ? genre : "", 63);
	strncpy(s->slogan, slogan ? slogan : "", 127);
	s->name[RADIO_MAX_NAME - 1] = '\0';
	s->url[RADIO_MAX_URL - 1] = '\0';
	s->genre[63] = '\0';
	s->slogan[127] = '\0';
	// An "unknown" genre (radio-browser's placeholder tag) is treated as no
	// genre, so it isn't shown in the list or the player.
	if (strcasecmp(s->genre, "unknown") == 0)
		s->genre[0] = '\0';
	radio.station_count++;

	return radio.station_count - 1;
}

void Radio_removeStation(int index) {
	if (index < 0 || index >= radio.station_count)
		return;

	memmove(&radio.stations[index], &radio.stations[index + 1],
			(radio.station_count - index - 1) * sizeof(RadioStation));
	radio.station_count--;
}

void Radio_saveStations(void) {
	mkdir(SHARED_USERDATA_PATH "/music-player", 493);
	mkdir(SHARED_USERDATA_PATH "/music-player/radio", 493);
	// written beside and renamed over: the daemon reloads the file when it changes
	const char* tmp = RADIO_STATIONS_FILE ".tmp";
	FILE* f = fopen(tmp, "w");
	if (!f)
		return;

	for (int i = 0; i < radio.station_count; i++) {
		fprintf(f, "%s|%s|%s|%s\n",
				radio.stations[i].name,
				radio.stations[i].url,
				radio.stations[i].genre,
				radio.stations[i].slogan);
	}

	bool ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
	ok = fclose(f) == 0 && ok;
	if (ok && rename(tmp, RADIO_STATIONS_FILE) == 0)
		note_stations_file();
	else
		unlink(tmp);

	if (radio.station_count > 0) {
		radio.has_user_stations = true;
	}
}

void Radio_loadStations(void) {
	FILE* f = fopen(RADIO_STATIONS_FILE, "r");
	if (!f)
		return;

	radio.station_count = 0;

	char line[1024];
	while (fgets(line, sizeof(line), f) && radio.station_count < RADIO_MAX_STATIONS) {
		// Remove newline
		char* nl = strchr(line, '\n');
		if (nl)
			*nl = '\0';

		// Parse: name|url|genre|slogan (slogan is optional). strsep keeps an
		// empty genre in its place, so a slogan is not read as the genre.
		char* rest = line;
		char* name = strsep(&rest, "|");
		char* url = strsep(&rest, "|");
		char* genre = strsep(&rest, "|");
		char* slogan = strsep(&rest, "|");

		if (name && url && name[0] && url[0]) {
			Radio_addStation(name, url, genre, slogan);
		}
	}

	fclose(f);
	note_stations_file();

	// Mark that user has custom stations if any were loaded
	if (radio.station_count > 0) {
		radio.has_user_stations = true;
	}
}

#ifndef MUSIC_UI_BUILD
// Fetch + parse the HLS playlist for radio.current_url (network I/O; runs on
// the stream thread). Returns 0 with segments ready, -1 on error (error_msg set).
static int hls_connect(void) {
	char* playlist = radio_hls_fetch_playlist(radio.current_url);
	if (!playlist) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Failed to fetch playlist");
		return -1;
	}

	char base_url[HLS_MAX_URL_LEN];
	radio_hls_get_base_url(radio.current_url, base_url, HLS_MAX_URL_LEN);

	// Initialize segment tracking for new stream
	radio.hls.current_segment = 0;
	radio.hls.last_played_sequence = -1;

	int seg_count = radio_hls_parse_playlist(&radio.hls, playlist, base_url);
	free(playlist);
	radio.hls.current_segment = radio_hls_live_start_index(&radio.hls);

	if (radio.hls.encrypted) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "Encrypted stream not supported");
		return -1;
	}
	if (seg_count <= 0) {
		snprintf(radio.error_msg, sizeof(radio.error_msg), "No segments in playlist");
		return -1;
	}
	return 0;
}

// Resolve + connect + parse headers for a direct (Shoutcast/Icecast) stream,
// following redirects (network I/O; runs on the stream thread). Returns 0 with
// the socket connected and headers consumed, -1 on error.
static int direct_connect(void) {
	char current_url[RADIO_MAX_URL];
	strncpy(current_url, radio.current_url, RADIO_MAX_URL - 1);
	current_url[RADIO_MAX_URL - 1] = '\0';

	// For HTTPS URLs, pre-resolve redirects using radio_net's TLS stack
	// (handles TLS 1.3 servers that radio.c's built-in SSL may struggle with)
	if (strncmp(current_url, "https://", 8) == 0) {
		char resolved[RADIO_MAX_URL];
		if (radio_net_resolve_url(current_url, resolved, RADIO_MAX_URL) == 0) {
			LOG_info("Resolved stream URL: %s\n", resolved);
			strncpy(current_url, resolved, RADIO_MAX_URL - 1);
			current_url[RADIO_MAX_URL - 1] = '\0';
		}
	}

	int max_redirects = 5;
	bool tried_http_fallback = false;

connect_attempt:
	for (int redirect_count = 0; redirect_count <= max_redirects; redirect_count++) {
		if (radio.should_stop)
			return -1;

		// Connect to stream
		if (connect_stream(current_url) != 0) {
			// If HTTPS connection failed, try HTTP fallback
			if (!tried_http_fallback && strncmp(current_url, "https://", 8) == 0) {
				LOG_info("HTTPS stream connection failed, trying HTTP fallback\n");
				tried_http_fallback = true;

				char http_url[RADIO_MAX_URL];
				char host[256], path[512];
				int port;
				bool is_https;
				if (radio_net_parse_url(current_url, host, 256, &port, path, 512, &is_https) == 0) {
					if (port == 443)
						port = 80;
					if (port == 80)
						snprintf(http_url, RADIO_MAX_URL, "http://%s%s", host, path);
					else
						snprintf(http_url, RADIO_MAX_URL, "http://%s:%d%s", host, port, path);
					strncpy(current_url, http_url, RADIO_MAX_URL - 1);
					current_url[RADIO_MAX_URL - 1] = '\0';
					goto connect_attempt;
				}
			}
			return -1; // connect_stream set error_msg
		}

		int header_result = parse_headers();
		if (header_result == 0) {
			return 0; // headers parsed, ready to stream
		} else if (header_result == 1) {
			// Redirect - cleanup current connection and try the new URL
			if (radio.use_ssl) {
				ssl_cleanup();
				radio.use_ssl = false;
			} else {
				radio_net_close(radio.socket_fd);
			}
			radio.socket_fd = -1;

			if (radio.redirect_url[0] == '\0') {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Empty redirect URL");
				return -1;
			}
			// a relative Location is resolved against the URL just requested
			char next_url[RADIO_MAX_URL];
			HttpLocation_resolve(current_url, radio.redirect_url, next_url, sizeof(next_url));
			snprintf(current_url, RADIO_MAX_URL, "%s", next_url);

			if (redirect_count == max_redirects) {
				snprintf(radio.error_msg, sizeof(radio.error_msg), "Too many redirects");
				return -1;
			}
		} else {
			// Error - cleanup connection
			if (radio.use_ssl) {
				ssl_cleanup();
				radio.use_ssl = false;
			} else {
				radio_net_close(radio.socket_fd);
			}
			radio.socket_fd = -1;
			return -1;
		}
	}
	return -1;
}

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

// Curated stations API - delegates to radio_catalog module
int Radio_getCuratedCountryCount(void) {
	return RadioCatalog_getCountryCount();
}

const CuratedCountry* Radio_getCuratedCountries(void) {
	return RadioCatalog_getCountries();
}

const CuratedStation* Radio_getCuratedStations(const char* country_code, int* count) {
	return RadioCatalog_getStations(country_code, count);
}

int Radio_catalogLoadCountries(bool force) {
	return RadioCatalog_loadCountries(force, NULL, NULL);
}

int Radio_catalogLoadCountryStations(const char* code, bool force) {
	return RadioCatalog_loadCountryStations(code, force, NULL, NULL);
}

bool Radio_stationExists(const char* url) {
	for (int i = 0; i < radio.station_count; i++) {
		if (strcmp(radio.stations[i].url, url) == 0) {
			return true;
		}
	}
	return false;
}

bool Radio_removeStationByUrl(const char* url) {
	for (int i = 0; i < radio.station_count; i++) {
		if (strcmp(radio.stations[i].url, url) == 0) {
			Radio_removeStation(i);
			return true;
		}
	}
	return false;
}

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

bool Radio_hasUserStations(void) {
	return radio.has_user_stations;
}
