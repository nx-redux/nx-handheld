// Shared between radio.c and the radio_*.c files it is made of (the public API is
// radio.h). The UI build (MUSIC_UI_BUILD) has the station list only.
#ifndef __RADIO_INTERNAL_H__
#define __RADIO_INTERNAL_H__

#include "radio.h"
#include "defines.h"
#include "api.h"

#ifndef MUSIC_UI_BUILD
#include "radio_net.h"
#include "radio_hls.h"
#include <pthread.h>
#include <samplerate.h>

// mbedTLS for HTTPS support
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"

// MP3 streaming decoder (implementation is in player_decoders.c)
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

// radio.c
extern RadioContext radio;

#ifndef MUSIC_UI_BUILD
extern pthread_mutex_t meta_mutex;
RadioState radio_state_load(void);
void radio_state_store(RadioState state);

// radio_resample.c
int radio_ring_count_snapshot(void);
void radio_start_playing_if_buffered(void);
void radio_update_stream_rate(int stream_rate);
bool radio_configure_rate(int stream_rate);
void radio_push_samples(const int16_t* samples, int frames, int channels);

// radio_icy.c
void ssl_cleanup(void);
void* stream_thread_func(void* arg);
int direct_connect(void);

// radio_hls_stream.c
extern pthread_t hls_prefetch_thread;
extern volatile bool hls_prefetch_thread_active;
void* hls_stream_thread_func(void* arg);
int hls_connect(void);
#endif // !MUSIC_UI_BUILD

#endif // __RADIO_INTERNAL_H__
