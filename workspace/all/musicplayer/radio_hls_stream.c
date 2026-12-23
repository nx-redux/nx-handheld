// HLS streams: the first playlist fetch, segment prefetch and the thread loop that
// decodes segments. Playback owner (musicplayerd) only.
#include "radio_internal.h"
#include "album_art.h"
#include "tag_meta.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// ============== HLS SUPPORT ==============

// TS sync byte for container detection
#define TS_SYNC_BYTE 0x47


// Prefetch thread state
pthread_t hls_prefetch_thread = 0;
volatile bool hls_prefetch_thread_active = false;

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
void* hls_stream_thread_func(void* arg) {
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

// Fetch + parse the HLS playlist for radio.current_url (network I/O; runs on
// the stream thread). Returns 0 with segments ready, -1 on error (error_msg set).
int hls_connect(void) {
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
