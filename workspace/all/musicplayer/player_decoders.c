// One interface (open, read, seek, close) over the file decoders: MP3, WAV, FLAC,
// Ogg Vorbis, Opus, M4A and AAC. The header-only decoder libraries are compiled here.
#include "player_internal.h"
#include "api.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Include dr_libs for audio decoding (header-only libraries)
#define DR_MP3_IMPLEMENTATION
#include "audio/dr_mp3.h"

#define DR_FLAC_IMPLEMENTATION
#include "audio/dr_flac.h"

#define DR_WAV_IMPLEMENTATION
#include "audio/dr_wav.h"

// For OGG we use stb_vorbis (implementation is in the .c file renamed to .h)
#include "audio/stb_vorbis.h"

// For M4A/AAC we use minimp4 for demuxing and FDK-AAC for decoding
#define MINIMP4_IMPLEMENTATION
#include "audio/minimp4.h"
#include <src/aacdecoder_lib.h>
#include <opusfile.h>
#include "audio_downmix.h"
#include "player_decoders.h"

// Standalone AAC/ADTS file decoder state (uses FDK-AAC with TT_MP4_ADTS)
#define AAC_FILE_READ_BUF_SIZE 32768 // 32KB read buffer for efficient file I/O
typedef struct {
	FILE* file;
	HANDLE_AACDECODER aac_decoder;
	int sample_rate;
	int channels;
	int frame_size; // PCM frames per AAC frame (1024 or 2048 for HE-AAC)
	int64_t file_size;
	// File read buffer
	uint8_t* read_buf;
	int read_buf_size;
	// Leftover PCM buffer
	int16_t* leftover_buffer;
	size_t leftover_count;
	size_t leftover_capacity;
} AACFileDecoder;

// minimp4 read callback - returns 0 on success, non-zero on failure
static int m4a_read_callback(int64_t offset, void* buffer, size_t size, void* token) {
	FILE* f = (FILE*)token;
	if (fseek(f, (long)offset, SEEK_SET) != 0) {
		return -1; // Seek failed
	}
	size_t bytes_read = fread(buffer, 1, size, f);
	if (bytes_read != size) {
		return -1; // Read failed or incomplete
	}
	return 0; // Success
}

#define MP3_SEEK_POINT_COUNT 100
#define MP3_SEEK_TABLE_BREAK_EVEN_SECONDS 180

// ============ STREAMING DECODER INTERFACE ============

// Open decoder and read metadata (doesn't decode audio yet)
int stream_decoder_open(StreamDecoder* sd, const char* filepath, TrackInfo* metadata) {
	memset(sd, 0, sizeof(StreamDecoder));

	sd->format = Player_detectFormat(filepath);
	if (sd->format == AUDIO_FORMAT_UNKNOWN) {
		LOG_error("Stream: Unknown audio format: %s\n", filepath);
		return -1;
	}

	switch (sd->format) {
	case AUDIO_FORMAT_MP3: {
		drmp3* mp3 = malloc(sizeof(drmp3));
		if (!mp3 || !drmp3_init_file(mp3, filepath, NULL)) {
			free(mp3);
			LOG_error("Stream: Failed to open MP3: %s\n", filepath);
			return -1;
		}
		if (mp3->sampleRate == 0 || mp3->channels == 0) {
			drmp3_uninit(mp3);
			free(mp3);
			LOG_error("Stream: Invalid MP3 parameters: %s\n", filepath);
			return -1;
		}
		sd->decoder = mp3;
		sd->source_sample_rate = mp3->sampleRate;
		sd->source_channels = mp3->channels;
		sd->total_frames = drmp3_get_pcm_frame_count(mp3);
		break;
	}
	case AUDIO_FORMAT_WAV: {
		drwav* wav = malloc(sizeof(drwav));
		if (!wav || !drwav_init_file(wav, filepath, NULL)) {
			free(wav);
			LOG_error("Stream: Failed to open WAV: %s\n", filepath);
			return -1;
		}
		if (wav->sampleRate == 0 || wav->channels == 0) {
			drwav_uninit(wav);
			free(wav);
			LOG_error("Stream: Invalid WAV parameters: %s\n", filepath);
			return -1;
		}
		sd->decoder = wav;
		sd->source_sample_rate = wav->sampleRate;
		sd->source_channels = wav->channels;
		sd->total_frames = wav->totalPCMFrameCount;
		break;
	}
	case AUDIO_FORMAT_FLAC: {
		// The metadata callback runs synchronously inside the open call
		TagContext tags = {metadata, metadata == &player.track_info};
		drflac* flac = drflac_open_file_with_metadata(filepath, flac_metadata_callback, &tags, NULL);
		if (!flac) {
			LOG_error("Stream: Failed to open FLAC: %s\n", filepath);
			return -1;
		}
		if (flac->sampleRate == 0 || flac->channels == 0) {
			drflac_close(flac);
			LOG_error("Stream: Invalid FLAC parameters: %s\n", filepath);
			return -1;
		}
		sd->decoder = flac;
		sd->source_sample_rate = flac->sampleRate;
		sd->source_channels = flac->channels;
		sd->total_frames = flac->totalPCMFrameCount;
		break;
	}
	case AUDIO_FORMAT_OGG: {
		int error;
		stb_vorbis* vorbis = stb_vorbis_open_filename(filepath, &error, NULL);
		if (!vorbis) {
			LOG_error("Stream: Failed to open OGG: %s (error %d)\n", filepath, error);
			return -1;
		}
		stb_vorbis_info info = stb_vorbis_get_info(vorbis);
		if (info.sample_rate == 0 || info.channels <= 0) {
			stb_vorbis_close(vorbis);
			LOG_error("Stream: Invalid OGG parameters: %s\n", filepath);
			return -1;
		}
		sd->decoder = vorbis;
		sd->source_sample_rate = info.sample_rate;
		sd->source_channels = info.channels;
		sd->total_frames = stb_vorbis_stream_length_in_samples(vorbis);
		break;
	}
	case AUDIO_FORMAT_OPUS: {
		int error;
		OggOpusFile* of = op_open_file(filepath, &error);
		if (!of) {
			LOG_error("Stream: Failed to open Opus: %s (error %d)\n", filepath, error);
			return -1;
		}
		sd->decoder = of;
		sd->source_sample_rate = 48000; // Opus always decodes at 48kHz
		sd->source_channels = 2;		// op_read_stereo() always outputs stereo
		sd->total_frames = op_pcm_total(of, -1);
		break;
	}
	case AUDIO_FORMAT_M4A: {
		M4ADecoder* m4a = malloc(sizeof(M4ADecoder));
		if (!m4a) {
			LOG_error("Stream: Failed to allocate M4A decoder\n");
			return -1;
		}
		memset(m4a, 0, sizeof(M4ADecoder));

		// Open the file
		m4a->file = fopen(filepath, "rb");
		if (!m4a->file) {
			free(m4a);
			LOG_error("Stream: Failed to open M4A file: %s\n", filepath);
			return -1;
		}

		// Get file size
		fseek(m4a->file, 0, SEEK_END);
		int64_t file_size = ftell(m4a->file);
		fseek(m4a->file, 0, SEEK_SET);

		// Open MP4 demuxer
		int track_count = MP4D_open(&m4a->mp4, m4a_read_callback, m4a->file, file_size);
		if (track_count == 0) {
			fclose(m4a->file);
			free(m4a);
			LOG_error("Stream: Failed to parse M4A container: %s\n", filepath);
			return -1;
		}

		// Find audio track
		m4a->audio_track = -1;
		for (unsigned i = 0; i < m4a->mp4.track_count; i++) {
			if (m4a->mp4.track[i].handler_type == MP4D_HANDLER_TYPE_SOUN) {
				m4a->audio_track = i;
				break;
			}
		}

		if (m4a->audio_track < 0) {
			MP4D_close(&m4a->mp4);
			fclose(m4a->file);
			free(m4a);
			LOG_error("Stream: No audio track found in M4A: %s\n", filepath);
			return -1;
		}

		MP4D_track_t* track = &m4a->mp4.track[m4a->audio_track];
		m4a->sample_count = track->sample_count;
		m4a->sample_rate = track->SampleDescription.audio.samplerate_hz;
		m4a->channels = track->SampleDescription.audio.channelcount;
		m4a->current_sample = 0;

		// Reject a zeroed sample rate: load_streaming divides by it (duration,
		// resample ratio) → division by zero on a malformed stsd.
		if (m4a->sample_rate <= 0) {
			MP4D_close(&m4a->mp4);
			fclose(m4a->file);
			free(m4a);
			LOG_error("Stream: Invalid M4A sample rate: %s\n", filepath);
			return -1;
		}

		// Initialize FDK-AAC decoder (TT_MP4_RAW for raw AAC frames from MP4 container)
		m4a->aac_decoder = aacDecoder_Open(TT_MP4_RAW, 1);
		if (!m4a->aac_decoder) {
			MP4D_close(&m4a->mp4);
			fclose(m4a->file);
			free(m4a);
			LOG_error("Stream: Failed to init AAC decoder for M4A: %s\n", filepath);
			return -1;
		}
		// Mix multichannel (5.1) down to stereo inside FDK: decode_buf below
		// only holds 2048 stereo frames, and the copy assumes <= 2 channels.
		aacDecoder_SetParam(m4a->aac_decoder, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);

		// Configure decoder with AudioSpecificConfig from MP4 container
		if (track->dsi && track->dsi_bytes > 0) {
			UCHAR* conf[] = {(UCHAR*)track->dsi};
			UINT conf_len[] = {(UINT)track->dsi_bytes};
			AAC_DECODER_ERROR conf_err = aacDecoder_ConfigRaw(m4a->aac_decoder, conf, conf_len);
			if (conf_err != AAC_DEC_OK) {
				LOG_error("Stream: Failed to configure AAC decoder (err=%d) for M4A: %s\n", conf_err, filepath);
				aacDecoder_Close(m4a->aac_decoder);
				MP4D_close(&m4a->mp4);
				fclose(m4a->file);
				free(m4a);
				return -1;
			}
		}

		// Allocate frame buffer (AAC frames are typically < 2KB)
		m4a->frame_buffer_size = 8192;
		m4a->frame_buffer = malloc(m4a->frame_buffer_size);
		if (!m4a->frame_buffer) {
			aacDecoder_Close(m4a->aac_decoder);
			MP4D_close(&m4a->mp4);
			fclose(m4a->file);
			free(m4a);
			LOG_error("Stream: Failed to allocate M4A frame buffer\n");
			return -1;
		}

		// Calculate total PCM frames from track duration
		// duration is in timescale units, need to convert to sample count
		uint64_t duration = ((uint64_t)track->duration_hi << 32) | track->duration_lo;
		if (track->timescale > 0 && m4a->sample_rate > 0) {
			sd->total_frames = (duration * m4a->sample_rate) / track->timescale;
		} else {
			// Fallback: estimate from sample count (1024 samples per AAC frame)
			sd->total_frames = (int64_t)m4a->sample_count * 1024;
		}

		sd->decoder = m4a;
		sd->source_sample_rate = m4a->sample_rate;
		sd->source_channels = m4a->channels;
		break;
	}
	case AUDIO_FORMAT_AAC: {
		AACFileDecoder* aac = malloc(sizeof(AACFileDecoder));
		if (!aac) {
			LOG_error("Stream: Failed to allocate AAC decoder\n");
			return -1;
		}
		memset(aac, 0, sizeof(AACFileDecoder));

		// Allocate read buffer
		aac->read_buf = malloc(AAC_FILE_READ_BUF_SIZE);
		if (!aac->read_buf) {
			free(aac);
			LOG_error("Stream: Failed to allocate AAC read buffer\n");
			return -1;
		}

		aac->file = fopen(filepath, "rb");
		if (!aac->file) {
			free(aac->read_buf);
			free(aac);
			LOG_error("Stream: Failed to open AAC file: %s\n", filepath);
			return -1;
		}

		// Get file size
		fseek(aac->file, 0, SEEK_END);
		aac->file_size = ftell(aac->file);
		fseek(aac->file, 0, SEEK_SET);

		// Open FDK-AAC decoder with ADTS transport (handles sync internally)
		aac->aac_decoder = aacDecoder_Open(TT_MP4_ADTS, 1);
		if (!aac->aac_decoder) {
			fclose(aac->file);
			free(aac->read_buf);
			free(aac);
			LOG_error("Stream: Failed to init AAC decoder for: %s\n", filepath);
			return -1;
		}
		// Stereo mix-down for multichannel streams (see the M4A case)
		aacDecoder_SetParam(aac->aac_decoder, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);

		// Read initial chunk and decode first frame to get stream info
		aac->read_buf_size = fread(aac->read_buf, 1, AAC_FILE_READ_BUF_SIZE, aac->file);
		if (aac->read_buf_size > 0) {
			UCHAR* inBuf[] = {aac->read_buf};
			UINT inLen[] = {(UINT)aac->read_buf_size};
			UINT bytesValid[] = {(UINT)aac->read_buf_size};
			aacDecoder_Fill(aac->aac_decoder, inBuf, inLen, bytesValid);

			INT_PCM tmp_buf[2048 * 2];
			AAC_DECODER_ERROR err = aacDecoder_DecodeFrame(aac->aac_decoder, tmp_buf, sizeof(tmp_buf) / sizeof(INT_PCM), 0);

			if (IS_OUTPUT_VALID(err)) {
				CStreamInfo* info = aacDecoder_GetStreamInfo(aac->aac_decoder);
				if (info) {
					aac->sample_rate = info->sampleRate;
					aac->channels = info->numChannels;
					aac->frame_size = info->frameSize;
				}
			}

			// Keep unconsumed data in buffer
			int consumed = aac->read_buf_size - bytesValid[0];
			if (bytesValid[0] > 0) {
				memmove(aac->read_buf, aac->read_buf + consumed, bytesValid[0]);
			}
			aac->read_buf_size = bytesValid[0];
		}

		if (aac->sample_rate == 0) {
			aacDecoder_Close(aac->aac_decoder);
			fclose(aac->file);
			free(aac->read_buf);
			free(aac);
			LOG_error("Stream: Failed to decode AAC header: %s\n", filepath);
			return -1;
		}

		// Estimate total PCM frames from bitrate
		CStreamInfo* aac_info = aacDecoder_GetStreamInfo(aac->aac_decoder);
		if (aac_info && aac_info->bitRate > 0) {
			double duration_sec = (double)aac->file_size * 8.0 / (double)aac_info->bitRate;
			sd->total_frames = (int64_t)(duration_sec * aac->sample_rate);
		} else {
			// Fallback: assume 128kbps
			sd->total_frames = (int64_t)((double)aac->file_size * 8.0 / 128000.0 * aac->sample_rate);
		}

		// Don't seek back — continue from where we are with remaining buffered data
		// This avoids re-reading and re-syncing from the start

		sd->decoder = aac;
		sd->source_sample_rate = aac->sample_rate;
		sd->source_channels = aac->channels;
		break;
	}
	default:
		LOG_error("Stream: Unsupported format for streaming: %d\n", sd->format);
		return -1;
	}

	sd->current_frame = 0;
	return 0;
}

// Read chunk of audio from decoder (returns frames read, outputs stereo)
size_t stream_decoder_read(StreamDecoder* sd, int16_t* buffer, size_t frames) {
	if (!sd->decoder)
		return 0;

	size_t frames_read = 0;

	switch (sd->format) {
	case AUDIO_FORMAT_MP3: {
		drmp3* mp3 = (drmp3*)sd->decoder;
		if (sd->source_channels == 1) {
			// Read mono, convert to stereo
			int16_t* mono = malloc(frames * sizeof(int16_t));
			if (mono) {
				frames_read = drmp3_read_pcm_frames_s16(mp3, frames, mono);
				for (size_t i = 0; i < frames_read; i++) {
					buffer[i * 2] = mono[i];
					buffer[i * 2 + 1] = mono[i];
				}
				free(mono);
			}
		} else {
			frames_read = drmp3_read_pcm_frames_s16(mp3, frames, buffer);
		}
		break;
	}
	case AUDIO_FORMAT_WAV: {
		drwav* wav = (drwav*)sd->decoder;
		if (sd->source_channels == 2) {
			frames_read = drwav_read_pcm_frames_s16(wav, frames, buffer);
		} else if (sd->source_channels > 0) {
			// Mono or multichannel (e.g. 5.1): decode at the file's channel
			// count into scratch, then mix to the stereo output buffer.
			int16_t* scratch = malloc(frames * (size_t)sd->source_channels * sizeof(int16_t));
			if (scratch) {
				frames_read = drwav_read_pcm_frames_s16(wav, frames, scratch);
				AudioDownmix_toStereo(scratch, sd->source_channels, frames_read, buffer);
				free(scratch);
			}
		}
		break;
	}
	case AUDIO_FORMAT_FLAC: {
		drflac* flac = (drflac*)sd->decoder;
		if (sd->source_channels == 2) {
			frames_read = drflac_read_pcm_frames_s16(flac, frames, buffer);
		} else if (sd->source_channels > 0) {
			// Mono or multichannel (e.g. 5.1): decode at the file's channel
			// count into scratch, then mix to the stereo output buffer.
			int16_t* scratch = malloc(frames * (size_t)sd->source_channels * sizeof(int16_t));
			if (scratch) {
				frames_read = drflac_read_pcm_frames_s16(flac, frames, scratch);
				AudioDownmix_toStereo(scratch, sd->source_channels, frames_read, buffer);
				free(scratch);
			}
		}
		break;
	}
	case AUDIO_FORMAT_OGG: {
		stb_vorbis* vorbis = (stb_vorbis*)sd->decoder;
		// stb_vorbis always outputs interleaved, can handle stereo conversion
		frames_read = stb_vorbis_get_samples_short_interleaved(
			vorbis, AUDIO_CHANNELS, buffer, frames * AUDIO_CHANNELS);
		break;
	}
	case AUDIO_FORMAT_OPUS: {
		int ret = op_read_stereo((OggOpusFile*)sd->decoder, buffer, frames * 2);
		frames_read = (ret > 0) ? (size_t)ret : 0;
		break;
	}
	case AUDIO_FORMAT_M4A: {
		M4ADecoder* m4a = (M4ADecoder*)sd->decoder;

		// Decode AAC frames until we have enough PCM samples
		size_t buffer_pos = 0; // Current position in output buffer (in frames)

		// First, copy any leftover samples from previous decode
		if (m4a->leftover_count > 0 && m4a->leftover_buffer) {
			size_t to_copy = m4a->leftover_count;
			if (to_copy > frames) {
				to_copy = frames;
			}
			memcpy(buffer, m4a->leftover_buffer, to_copy * sizeof(int16_t) * 2);
			buffer_pos = to_copy;

			// Shift remaining leftovers to front of buffer
			size_t remaining = m4a->leftover_count - to_copy;
			if (remaining > 0) {
				memmove(m4a->leftover_buffer, &m4a->leftover_buffer[to_copy * 2],
						remaining * sizeof(int16_t) * 2);
			}
			m4a->leftover_count = remaining;
		}

		while (buffer_pos < frames && m4a->current_sample < m4a->sample_count) {
			// Get frame offset and size
			unsigned frame_bytes = 0;
			unsigned timestamp = 0;
			unsigned duration = 0;
			MP4D_file_offset_t offset = MP4D_frame_offset(
				&m4a->mp4, m4a->audio_track, m4a->current_sample,
				&frame_bytes, &timestamp, &duration);

			if (offset == 0 || frame_bytes == 0) {
				m4a->current_sample++;
				continue;
			}

			// Read AAC frame data
			if (frame_bytes > m4a->frame_buffer_size) {
				// Resize buffer if needed
				uint8_t* new_buf = realloc(m4a->frame_buffer, frame_bytes);
				if (!new_buf) {
					break;
				}
				m4a->frame_buffer = new_buf;
				m4a->frame_buffer_size = frame_bytes;
			}

			if (fseek(m4a->file, (long)offset, SEEK_SET) != 0) {
				break;
			}
			if (fread(m4a->frame_buffer, 1, frame_bytes, m4a->file) != frame_bytes) {
				break;
			}

			// Decode AAC frame using FDK-AAC
			// FDK-AAC decode buffer: 2048 frames * 2 channels (HE-AAC can output 2048 frames)
			INT_PCM decode_buf[2048 * 2];
			UCHAR* inBuffer[] = {m4a->frame_buffer};
			UINT inBufferLength[] = {frame_bytes};
			UINT bytesValid[] = {frame_bytes};

			aacDecoder_Fill(m4a->aac_decoder, inBuffer, inBufferLength, bytesValid);
			AAC_DECODER_ERROR err = aacDecoder_DecodeFrame(m4a->aac_decoder, decode_buf, sizeof(decode_buf) / sizeof(INT_PCM), 0);

			if (IS_OUTPUT_VALID(err)) {
				CStreamInfo* info = aacDecoder_GetStreamInfo(m4a->aac_decoder);

				if (info && info->frameSize > 0) {
					int decoded_channels = info->numChannels;
					int decoded_frames = info->frameSize;
					int frames_to_copy = decoded_frames;
					int leftover_frames = 0;

					// Check if we'll overflow output buffer
					if (buffer_pos + frames_to_copy > frames) {
						frames_to_copy = frames - buffer_pos;
						leftover_frames = decoded_frames - frames_to_copy;
					}

					// Copy to output buffer, handling mono to stereo conversion
					if (decoded_channels == 1) {
						for (int i = 0; i < frames_to_copy; i++) {
							buffer[(buffer_pos + i) * 2] = decode_buf[i];
							buffer[(buffer_pos + i) * 2 + 1] = decode_buf[i];
						}
					} else {
						memcpy(&buffer[buffer_pos * 2], decode_buf,
							   frames_to_copy * sizeof(int16_t) * 2);
					}

					buffer_pos += frames_to_copy;

					// Store leftover samples for next call
					if (leftover_frames > 0) {
						// Ensure leftover buffer has enough capacity
						if ((size_t)leftover_frames > m4a->leftover_capacity) {
							size_t new_cap = leftover_frames + 256; // Add some headroom
							int16_t* new_buf = realloc(m4a->leftover_buffer,
													   new_cap * sizeof(int16_t) * 2);
							if (new_buf) {
								m4a->leftover_buffer = new_buf;
								m4a->leftover_capacity = new_cap;
							} else {
								// Can't store leftovers, they'll be lost
								leftover_frames = 0;
							}
						}

						if (leftover_frames > 0) {
							// Copy leftover samples (already stereo or converted above)
							if (decoded_channels == 1) {
								for (int i = 0; i < leftover_frames; i++) {
									m4a->leftover_buffer[i * 2] = decode_buf[frames_to_copy + i];
									m4a->leftover_buffer[i * 2 + 1] = decode_buf[frames_to_copy + i];
								}
							} else {
								memcpy(m4a->leftover_buffer, &decode_buf[frames_to_copy * 2],
									   leftover_frames * sizeof(int16_t) * 2);
							}
							m4a->leftover_count = leftover_frames;
						}
					}
				}
			}

			m4a->current_sample++;
		}

		frames_read = buffer_pos;
		break;
	}
	case AUDIO_FORMAT_AAC: {
		AACFileDecoder* aac = (AACFileDecoder*)sd->decoder;
		size_t buffer_pos = 0;

		// First, copy any leftover samples from previous decode
		if (aac->leftover_count > 0 && aac->leftover_buffer) {
			size_t to_copy = aac->leftover_count;
			if (to_copy > frames)
				to_copy = frames;
			memcpy(buffer, aac->leftover_buffer, to_copy * sizeof(int16_t) * 2);
			buffer_pos = to_copy;
			size_t remaining = aac->leftover_count - to_copy;
			if (remaining > 0) {
				memmove(aac->leftover_buffer, &aac->leftover_buffer[to_copy * 2],
						remaining * sizeof(int16_t) * 2);
			}
			aac->leftover_count = remaining;
		}

		while (buffer_pos < frames) {
			// Bulk read from file when buffer is less than half full
			if (aac->read_buf_size < AAC_FILE_READ_BUF_SIZE / 2) {
				int space = AAC_FILE_READ_BUF_SIZE - aac->read_buf_size;
				int bytes_read = fread(aac->read_buf + aac->read_buf_size, 1, space, aac->file);
				if (bytes_read > 0) {
					aac->read_buf_size += bytes_read;
				} else if (aac->read_buf_size == 0) {
					break; // EOF and no buffered data
				}
			}

			if (aac->read_buf_size == 0)
				break;

			// Feed entire buffer to FDK-AAC at once (it takes what it can)
			UCHAR* inBuf[] = {aac->read_buf};
			UINT inLen[] = {(UINT)aac->read_buf_size};
			UINT bytesValid[] = {(UINT)aac->read_buf_size};
			aacDecoder_Fill(aac->aac_decoder, inBuf, inLen, bytesValid);

			// Shift unconsumed data to front
			int consumed = aac->read_buf_size - bytesValid[0];
			if (consumed > 0 && bytesValid[0] > 0) {
				memmove(aac->read_buf, aac->read_buf + consumed, bytesValid[0]);
			}
			aac->read_buf_size = bytesValid[0];

			// Decode as many frames as possible from FDK's internal buffer
			bool need_more_data = false;
			while (buffer_pos < frames && !need_more_data) {
				INT_PCM decode_buf[2048 * 2];
				AAC_DECODER_ERROR err = aacDecoder_DecodeFrame(aac->aac_decoder, decode_buf, sizeof(decode_buf) / sizeof(INT_PCM), 0);

				if (IS_OUTPUT_VALID(err)) {
					CStreamInfo* info = aacDecoder_GetStreamInfo(aac->aac_decoder);
					if (info && info->frameSize > 0) {
						int decoded_channels = info->numChannels;
						int decoded_frames = info->frameSize;
						int frames_to_copy = decoded_frames;
						int leftover_frames = 0;

						if (buffer_pos + frames_to_copy > frames) {
							frames_to_copy = frames - buffer_pos;
							leftover_frames = decoded_frames - frames_to_copy;
						}

						if (decoded_channels == 1) {
							for (int i = 0; i < frames_to_copy; i++) {
								buffer[(buffer_pos + i) * 2] = decode_buf[i];
								buffer[(buffer_pos + i) * 2 + 1] = decode_buf[i];
							}
						} else {
							memcpy(&buffer[buffer_pos * 2], decode_buf,
								   frames_to_copy * sizeof(int16_t) * 2);
						}
						buffer_pos += frames_to_copy;

						if (leftover_frames > 0) {
							if ((size_t)leftover_frames > aac->leftover_capacity) {
								size_t new_cap = leftover_frames + 256;
								int16_t* new_buf = realloc(aac->leftover_buffer,
														   new_cap * sizeof(int16_t) * 2);
								if (new_buf) {
									aac->leftover_buffer = new_buf;
									aac->leftover_capacity = new_cap;
								} else {
									leftover_frames = 0;
								}
							}
							if (leftover_frames > 0) {
								if (decoded_channels == 1) {
									for (int i = 0; i < leftover_frames; i++) {
										aac->leftover_buffer[i * 2] = decode_buf[frames_to_copy + i];
										aac->leftover_buffer[i * 2 + 1] = decode_buf[frames_to_copy + i];
									}
								} else {
									memcpy(aac->leftover_buffer, &decode_buf[frames_to_copy * 2],
										   leftover_frames * sizeof(int16_t) * 2);
								}
								aac->leftover_count = leftover_frames;
							}
						}
					}
				} else if (err == AAC_DEC_NOT_ENOUGH_BITS) {
					if (feof(aac->file) && aac->read_buf_size == 0) {
						need_more_data = true; // True EOF
						break;
					}
					need_more_data = true; // Break inner loop to read more file data
				} else {
					need_more_data = true; // Break to refill
				}
			}

			// If we hit true EOF with no data left, stop
			if (feof(aac->file) && aac->read_buf_size == 0)
				break;
		}

		frames_read = buffer_pos;
		break;
	}
	default:
		break;
	}

	sd->current_frame += frames_read;
	return frames_read;
}

static bool stream_decoder_mp3_seek_table_needed(const StreamDecoder* sd, int64_t target_frame) {
	int64_t work_frames = target_frame >= sd->current_frame
							  ? target_frame - sd->current_frame
							  : target_frame;
	int64_t sample_rate = sd->source_sample_rate;

	if (sample_rate <= 0 || sample_rate > INT64_MAX / MP3_SEEK_TABLE_BREAK_EVEN_SECONDS)
		return false;
	return work_frames > sample_rate * MP3_SEEK_TABLE_BREAK_EVEN_SECONDS;
}

static void stream_decoder_prepare_mp3_seek_table(StreamDecoder* sd) {
	drmp3* mp3 = (drmp3*)sd->decoder;
	if (sd->mp3_seek_points || (mp3->pSeekPoints && mp3->seekPointCount))
		return;

	drmp3_seek_point* points = malloc(MP3_SEEK_POINT_COUNT * sizeof(*points));
	drmp3_uint32 count = MP3_SEEK_POINT_COUNT;
	if (!points || !drmp3_calculate_seek_points(mp3, &count, points) || !count ||
		!drmp3_bind_seek_table(mp3, count, points)) {
		free(points);
		return;
	}
	sd->mp3_seek_points = points;
}

// Seek to frame position
int stream_decoder_seek(StreamDecoder* sd, int64_t frame) {
	if (!sd->decoder)
		return -1;

	if (frame < 0)
		frame = 0;
	if (frame > sd->total_frames)
		frame = sd->total_frames;

	bool success = false;
	switch (sd->format) {
	case AUDIO_FORMAT_MP3:
		if (stream_decoder_mp3_seek_table_needed(sd, frame))
			stream_decoder_prepare_mp3_seek_table(sd);
		success = drmp3_seek_to_pcm_frame((drmp3*)sd->decoder, frame);
		break;
	case AUDIO_FORMAT_WAV:
		success = drwav_seek_to_pcm_frame((drwav*)sd->decoder, frame);
		break;
	case AUDIO_FORMAT_FLAC:
		success = drflac_seek_to_pcm_frame((drflac*)sd->decoder, frame);
		break;
	case AUDIO_FORMAT_OGG:
		success = (stb_vorbis_seek((stb_vorbis*)sd->decoder, (unsigned int)frame) != 0);
		break;
	case AUDIO_FORMAT_OPUS:
		success = (op_pcm_seek((OggOpusFile*)sd->decoder, frame) == 0);
		break;
	case AUDIO_FORMAT_M4A: {
		M4ADecoder* m4a = (M4ADecoder*)sd->decoder;
		// Convert PCM frame to AAC sample index by share of the track: an AAC
		// frame is 1024 PCM frames, or 2048 for HE-AAC
		unsigned target_sample = sd->total_frames > 0
									 ? (unsigned)(frame * m4a->sample_count / sd->total_frames)
									 : 0;
		if (target_sample >= m4a->sample_count) {
			target_sample = m4a->sample_count > 0 ? m4a->sample_count - 1 : 0;
		}
		m4a->current_sample = target_sample;
		// Clear FDK-AAC's transport buffer so decoding restarts cleanly at the
		// new frame
		aacDecoder_SetParam(m4a->aac_decoder, AAC_TPDEC_CLEAR_BUFFER, 1);
		// Clear leftover buffer to avoid playing stale samples after seek
		m4a->leftover_count = 0;
		success = true;
		break;
	}
	case AUDIO_FORMAT_AAC: {
		AACFileDecoder* aac = (AACFileDecoder*)sd->decoder;
		// Estimate byte position from frame position
		if (sd->total_frames > 0 && aac->file_size > 0) {
			double ratio = (double)frame / (double)sd->total_frames;
			int64_t byte_pos = (int64_t)(ratio * aac->file_size);
			if (byte_pos >= aac->file_size)
				byte_pos = aac->file_size - 1;
			if (byte_pos < 0)
				byte_pos = 0;
			fseek(aac->file, (long)byte_pos, SEEK_SET);
		} else {
			fseek(aac->file, 0, SEEK_SET);
		}
		// Clear decoder state and buffers
		aac->read_buf_size = 0;
		aac->leftover_count = 0;
		aacDecoder_SetParam(aac->aac_decoder, AAC_TPDEC_CLEAR_BUFFER, 1);
		success = true;
		break;
	}
	default:
		break;
	}

	if (success) {
		sd->current_frame = frame;
		return 0;
	}
	return -1;
}

// Close decoder
void stream_decoder_close(StreamDecoder* sd) {
	if (!sd->decoder)
		return;

	switch (sd->format) {
	case AUDIO_FORMAT_MP3:
		drmp3_bind_seek_table((drmp3*)sd->decoder, 0, NULL);
		free(sd->mp3_seek_points);
		drmp3_uninit((drmp3*)sd->decoder);
		free(sd->decoder);
		break;
	case AUDIO_FORMAT_WAV:
		drwav_uninit((drwav*)sd->decoder);
		free(sd->decoder);
		break;
	case AUDIO_FORMAT_FLAC:
		drflac_close((drflac*)sd->decoder);
		break;
	case AUDIO_FORMAT_OGG:
		stb_vorbis_close((stb_vorbis*)sd->decoder);
		break;
	case AUDIO_FORMAT_OPUS:
		op_free((OggOpusFile*)sd->decoder);
		break;
	case AUDIO_FORMAT_M4A: {
		M4ADecoder* m4a = (M4ADecoder*)sd->decoder;
		if (m4a->aac_decoder) {
			aacDecoder_Close(m4a->aac_decoder);
		}
		if (m4a->frame_buffer) {
			free(m4a->frame_buffer);
		}
		if (m4a->leftover_buffer) {
			free(m4a->leftover_buffer);
		}
		MP4D_close(&m4a->mp4);
		if (m4a->file) {
			fclose(m4a->file);
		}
		free(m4a);
		break;
	}
	case AUDIO_FORMAT_AAC: {
		AACFileDecoder* aac = (AACFileDecoder*)sd->decoder;
		if (aac->aac_decoder) {
			aacDecoder_Close(aac->aac_decoder);
		}
		if (aac->read_buf) {
			free(aac->read_buf);
		}
		if (aac->leftover_buffer) {
			free(aac->leftover_buffer);
		}
		if (aac->file) {
			fclose(aac->file);
		}
		free(aac);
		break;
	}
	default:
		break;
	}

	sd->decoder = NULL;
	sd->mp3_seek_points = NULL;
	sd->format = AUDIO_FORMAT_UNKNOWN;
}
