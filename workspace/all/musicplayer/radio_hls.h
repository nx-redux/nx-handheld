#ifndef __RADIO_HLS_H__
#define __RADIO_HLS_H__

#include <stdint.h>
#include <stdbool.h>

// Segments kept from one playlist read: the newest ones of a long live window,
// or the next ones of a long finished playlist (see has_more)
#define HLS_MAX_SEGMENTS 64
// Largest playlist read (long live windows list hundreds of segments)
#define HLS_PLAYLIST_BUF_SIZE (256 * 1024)
#define HLS_MAX_URL_LEN 1024
// Segment download buffers start at HLS_SEGMENT_BUF_SIZE, which holds 12 s of
// 320 kbps AAC with its MPEG-TS overhead, and double (refetching the segment)
// for a segment that does not fit, up to HLS_SEGMENT_BUF_MAX
#define HLS_SEGMENT_BUF_SIZE (512 * 1024)
#define HLS_SEGMENT_BUF_MAX (4 * 1024 * 1024)

// HLS segment info
typedef struct {
	char url[HLS_MAX_URL_LEN];
	float duration;
	char title[128];
	char artist[128];
} HLSSegment;

// HLS context
typedef struct {
	char base_url[HLS_MAX_URL_LEN];
	HLSSegment segments[HLS_MAX_SEGMENTS];
	int segment_count;
	int current_segment;
	float target_duration;
	int media_sequence;
	int last_played_sequence;
	bool is_live;
	bool encrypted; // #EXT-X-KEY with a non-NONE method — segments can't be decoded
	bool has_more;	// finished playlist with segments after the kept window
	uint32_t last_playlist_fetch;
} HLSContext;

// Check if URL is an HLS stream (.m3u8)
bool radio_hls_is_url(const char* url);

// Parse M3U8 playlist from content (ctx->last_played_sequence must be set:
// it picks the window of a playlist longer than HLS_MAX_SEGMENTS)
// Returns number of segments kept
int radio_hls_parse_playlist(HLSContext* ctx, const char* content, const char* base_url);

// Fetches a playlist body (NUL-terminated, a cut-off last line dropped).
// Returns a malloc'd string the caller frees, or NULL on failure.
char* radio_hls_fetch_playlist(const char* url);

// Segments to skip before the kept window of a playlist listing count
// segments from media_sequence (last_played_sequence -1 = nothing played yet)
int radio_hls_window_skip(int count, int media_sequence, bool is_live, int last_played_sequence);

// Segment index a new live stream starts at (near the live edge)
int radio_hls_live_start_index(const HLSContext* ctx);

// URL utilities
void radio_hls_get_base_url(const char* url, char* base, int base_size);
void radio_hls_resolve_url(const char* base, const char* relative, char* result, int result_size);

// Parse ID3 metadata from HLS segment
// Returns bytes to skip (ID3 tag size), or 0 if no ID3 tag
int radio_hls_parse_id3_metadata(const uint8_t* data, int len,
								 char* artist, int artist_size,
								 char* title, int title_size);

// MPEG-TS demuxer
// Extract AAC audio from MPEG-TS data
// Returns number of AAC bytes extracted. aac_out may be ts_data itself: no
// output byte is written past the end of the packet it comes from.
int radio_hls_demux_ts(const uint8_t* ts_data, int ts_len,
					   uint8_t* aac_out, int aac_out_size,
					   int* audio_pid, bool* pid_detected);

#endif
