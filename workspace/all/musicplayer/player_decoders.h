// Decoder types the metadata reader needs: the open M4A file and the tag state of one
// decoder open. Apart from player_internal.h so only their users pull in the decoder
// libraries' headers.
#ifndef __PLAYER_DECODERS_H__
#define __PLAYER_DECODERS_H__

#include "player.h"
#include "audio/dr_flac.h"
#include "audio/minimp4.h"
#include <src/aacdecoder_lib.h>
#include <stdio.h>

// M4A decoder state (uses minimp4 + FDK-AAC)
typedef struct {
	MP4D_demux_t mp4;
	FILE* file;
	HANDLE_AACDECODER aac_decoder;
	int audio_track;		 // Index of audio track in MP4
	unsigned current_sample; // Current sample/frame index
	unsigned sample_count;	 // Total samples
	int sample_rate;
	int channels;
	// Buffer for reading AAC frames
	uint8_t* frame_buffer;
	size_t frame_buffer_size;
	// Leftover buffer for decoded samples that didn't fit in output
	int16_t* leftover_buffer;
	size_t leftover_count;	  // Number of stereo frames in leftover buffer
	size_t leftover_capacity; // Capacity in stereo frames
} M4ADecoder;

// Vorbis comment (FLAC/Ogg/Opus) tag state for one decoder open. adopt_art is
// false for Player_open(), which must not replace the
// playing track's cover.
typedef struct {
	TrackInfo* info;
	bool adopt_art;
	bool have_title;
	bool have_artist;
	bool artist_from_album_artist;
	bool have_album;
} TagContext;

// player_metadata.c
void apply_vorbis_comment(TagContext* ctx, const char* comment, size_t len);
void flac_metadata_callback(void* pUserData, drflac_metadata* pMetadata);

#endif // __PLAYER_DECODERS_H__
