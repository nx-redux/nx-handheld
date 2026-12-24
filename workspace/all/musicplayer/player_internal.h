// Shared between player.c and the player_*.c files it is made of (the public API is
// player.h).
#ifndef __PLAYER_INTERNAL_H__
#define __PLAYER_INTERNAL_H__

#include "player.h"

#define AUDIO_CHANNELS 2

// player.c
extern PlayerContext player;
extern int64_t audio_position_samples;
extern int current_sample_rate;
extern bool player_core_initialized;
extern bool device_resume_on_open;

// player_ringbuf.c
int circular_buffer_init(CircularBuffer* cb, size_t capacity_frames);
void circular_buffer_free(CircularBuffer* cb);
void circular_buffer_clear(CircularBuffer* cb);
size_t circular_buffer_available(CircularBuffer* cb);
size_t circular_buffer_write(CircularBuffer* cb, int16_t* data, size_t frames);
size_t circular_buffer_read(CircularBuffer* cb, int16_t* data, size_t frames);

// player_decoders.c
int stream_decoder_open(StreamDecoder* sd, const char* filepath, TrackInfo* metadata);
size_t stream_decoder_read(StreamDecoder* sd, int16_t* buffer, size_t frames);
int stream_decoder_seek(StreamDecoder* sd, int64_t frame);
void stream_decoder_close(StreamDecoder* sd);

// player_resample_thread.c
extern float* rs_float_in;
extern size_t rs_float_in_cap;
extern float* rs_float_out;
extern size_t rs_float_out_cap;
void discard_stream_resources(void);
int start_stream_thread(void);
void prepare_stream_for_device_close(void);

// player_metadata.c
extern bool album_art_is_front;
void parse_mp3_metadata(const char* filepath);
void parse_m4a_metadata(void);

#endif // __PLAYER_INTERNAL_H__
