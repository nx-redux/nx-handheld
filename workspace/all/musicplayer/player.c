#include "player_internal.h"
#include "player_decoders.h"
#include "album_art.h"
#include "api.h"
#include "audio_manager.h"
#include <SDL2/SDL.h>
#include <opusfile.h>
#include <samplerate.h>
#include <string.h>

// The implementation is compiled in player_decoders.c
#define STB_VORBIS_HEADER_ONLY
#include "audio/stb_vorbis.h"

// Global player context
PlayerContext player = {0};
int64_t audio_position_samples = 0; // Track position in samples for precision
int current_sample_rate = 48000;	// Track current SDL audio device rate
bool player_core_initialized = false;
bool device_resume_on_open = false;

AudioFormat Player_detectFormat(const char* filepath) {
	return MusicFormat_detect(filepath);
}

// Load file using streaming playback (decode on-the-fly)
static int load_streaming(const char* filepath, StreamDecoder* opened) {
	// A FLAC's tags and cover are only read while it is opened, so it opens
	// again to fill in the track info
	if (opened && opened->format == AUDIO_FORMAT_FLAC) {
		stream_decoder_close(opened);
		opened = NULL;
	}
	if (opened) {
		player.stream_decoder = *opened;
	} else if (stream_decoder_open(&player.stream_decoder, filepath, &player.track_info) != 0) {
		return -1;
	}

	// Initialize circular buffer
	if (circular_buffer_init(&player.stream_buffer, STREAM_BUFFER_FRAMES) != 0) {
		stream_decoder_close(&player.stream_decoder);
		return -1;
	}

	// The output rate is selected when playback acquires the PCM. The decoder
	// remains loaded while the device is closed, so the stream thread creates
	// its resampler lazily against the rate actually opened for playback.

	// Set track info as one snapshot publication.
	pthread_mutex_lock(&player.mutex);
	player.track_info.duration_ms =
		player.stream_decoder.source_sample_rate > 0
			? (int)((player.stream_decoder.total_frames * 1000) / player.stream_decoder.source_sample_rate)
			: 0;
	pthread_mutex_unlock(&player.mutex);

	// Publish the loaded decoder before starting its thread so cleanup can
	// always observe and join it, including during prebuffering.
	pthread_mutex_lock(&player.mutex);
	player.use_streaming = true;
	player.format = player.stream_decoder.format;
	player.stream_seeking = false;
	player.stream_eof = false;
	pthread_mutex_unlock(&player.mutex);

	// The decoder stays idle until playback opens the PCM. This avoids filling
	// the queue at a stale route rate while the owner is paused or stopped.
	return 0;
}

int Player_open(const char* filepath, StreamDecoder* out) {
	if (!filepath || !player_core_initialized)
		return -1;
	TrackInfo metadata = {0};
	return stream_decoder_open(out, filepath, &metadata);
}

int Player_load(const char* filepath) {
	return Player_loadOpened(filepath, NULL);
}

int Player_loadOpened(const char* filepath, StreamDecoder* opened) {
	if (!filepath || !player_core_initialized) {
		if (opened)
			stream_decoder_close(opened);
		return -1;
	}

	// Stop any current playback
	Player_stop();

	int result = -1;

	pthread_mutex_lock(&player.mutex);

	// Store filename
	strncpy(player.current_file, filepath, sizeof(player.current_file) - 1);

	// Extract title from filename
	const char* filename = strrchr(filepath, '/');
	if (filename)
		filename++;
	else
		filename = filepath;
	strncpy(player.track_info.title, filename, sizeof(player.track_info.title) - 1);

	// Remove extension from title
	char* ext = strrchr(player.track_info.title, '.');
	if (ext)
		*ext = '\0';

	// Clear artist/album
	player.track_info.artist[0] = '\0';
	player.track_info.album[0] = '\0';

	pthread_mutex_unlock(&player.mutex);

	// Use streaming playback for supported formats
	AudioFormat format = Player_detectFormat(filepath);
	if (format == AUDIO_FORMAT_MP3 || format == AUDIO_FORMAT_WAV ||
		format == AUDIO_FORMAT_FLAC || format == AUDIO_FORMAT_OGG ||
		format == AUDIO_FORMAT_M4A || format == AUDIO_FORMAT_AAC ||
		format == AUDIO_FORMAT_OPUS) {
		result = load_streaming(filepath, opened);

		// Metadata is part of the copied client snapshot, so publish it under
		// the same lock used by snapshot readers.
		pthread_mutex_lock(&player.mutex);
		// Parse metadata for MP3
		if (result == 0 && format == AUDIO_FORMAT_MP3) {
			parse_mp3_metadata(filepath);
		}
		// Parse metadata for M4A
		if (result == 0 && format == AUDIO_FORMAT_M4A) {
			parse_m4a_metadata();
		}
		// Parse metadata for Opus (uses Vorbis comment tags)
		if (result == 0 && format == AUDIO_FORMAT_OPUS) {
			OggOpusFile* of = (OggOpusFile*)player.stream_decoder.decoder;
			const OpusTags* tags = op_tags(of, -1);
			if (tags) {
				TagContext ctx = {&player.track_info, true};
				for (int i = 0; i < tags->comments; i++)
					apply_vorbis_comment(&ctx, tags->user_comments[i], (size_t)tags->comment_lengths[i]);
			}
		}
		// Parse metadata for Ogg Vorbis (stb_vorbis keeps the comment header)
		if (result == 0 && format == AUDIO_FORMAT_OGG) {
			stb_vorbis_comment tags = stb_vorbis_get_comment((stb_vorbis*)player.stream_decoder.decoder);
			TagContext ctx = {&player.track_info, true};
			for (int i = 0; i < tags.comment_list_length; i++)
				apply_vorbis_comment(&ctx, tags.comment_list[i], strlen(tags.comment_list[i]));
		}
		pthread_mutex_unlock(&player.mutex);
	} else {
		LOG_error("Unsupported format for streaming: %s\n", filepath);
	}

	if (result != 0) {
		pthread_mutex_lock(&player.mutex);
		player.current_file[0] = '\0';
		memset(&player.track_info, 0, sizeof(player.track_info));
		player.format = AUDIO_FORMAT_UNKNOWN;
		player.position_ms = 0;
		player.stream_eof = false;
		player.state = PLAYER_STATE_STOPPED;
		audio_position_samples = 0;
		pthread_mutex_unlock(&player.mutex);
	}

	if (result == 0) {
		pthread_mutex_lock(&player.mutex);
		player.position_ms = 0;
		audio_position_samples = 0;
		player.state = PLAYER_STATE_STOPPED;
		pthread_mutex_unlock(&player.mutex);
	}

	return result;
}

int Player_play(void) {
	pthread_mutex_lock(&player.mutex);
	if (!player.use_streaming || !player.stream_decoder.decoder) {
		pthread_mutex_unlock(&player.mutex);
		return -1;
	}
	player.state = PLAYER_STATE_PLAYING;
	bool needs_device = player.audio_device <= 0;
	if (!needs_device) {
		SDL_PauseAudioDevice(player.audio_device, 0);
		device_resume_on_open = false;
	}
	pthread_mutex_unlock(&player.mutex);

	if (needs_device && Player_openAudioDevice() != 0) {
		pthread_mutex_lock(&player.mutex);
		player.state = PLAYER_STATE_PAUSED;
		pthread_mutex_unlock(&player.mutex);
		return -1;
	}
	return 0;
}

void Player_pause(void) {
	bool close_device = false;
	pthread_mutex_lock(&player.mutex);
	if (player.state == PLAYER_STATE_PLAYING ||
		(player.state == PLAYER_STATE_STOPPED && player.use_streaming)) {
		player.state = PLAYER_STATE_PAUSED;
		device_resume_on_open = false;
		if (player.audio_device > 0) {
			SDL_PauseAudioDevice(player.audio_device, 1);
			close_device = true;
		}
	}
	pthread_mutex_unlock(&player.mutex);
	if (close_device)
		Player_closeAudioDevice();
}

void Player_stop(void) {
	// Stop streaming thread first (before holding the cleanup lock while join).
	pthread_mutex_lock(&player.mutex);
	bool was_streaming = player.use_streaming && player.stream_running;
	if (was_streaming)
		player.stream_running = false;
	pthread_mutex_unlock(&player.mutex);
	if (was_streaming)
		pthread_join(player.stream_thread, NULL);

	pthread_mutex_lock(&player.mutex);

	if (player.audio_device > 0)
		SDL_PauseAudioDevice(player.audio_device, 1);
	device_resume_on_open = false;

	player.state = PLAYER_STATE_STOPPED;
	player.position_ms = 0;
	player.playback_speed = 1.0f;
	audio_position_samples = 0;

	// Clean up streaming resources
	if (player.use_streaming) {
		player.use_streaming = false;
		discard_stream_resources();
	}

	memset(&player.track_info, 0, sizeof(TrackInfo));
	player.current_file[0] = '\0';

	// Free album art
	if (player.album_art) {
		SDL_FreeSurface(player.album_art);
		player.album_art = NULL;
	}
	album_art_is_front = false;

	// Clear any internet-fetched album art
	album_art_clear();

	pthread_mutex_unlock(&player.mutex);
	Player_closeAudioDevice();
}

void Player_togglePause(void) {
	pthread_mutex_lock(&player.mutex);
	PlayerState state = player.state;
	pthread_mutex_unlock(&player.mutex);
	if (state == PLAYER_STATE_PLAYING)
		Player_pause();
	else if (state == PLAYER_STATE_PAUSED || state == PLAYER_STATE_STOPPED)
		(void)Player_play();
}

void Player_seek(int position_ms) {
	pthread_mutex_lock(&player.mutex);
	if (position_ms < 0)
		position_ms = 0;
	if (position_ms > player.track_info.duration_ms)
		position_ms = player.track_info.duration_ms;
	bool seek_now = player.use_streaming && !player.stream_running;
	int64_t target_frame = player.use_streaming
							   ? (int64_t)position_ms * player.stream_decoder.source_sample_rate / 1000
							   : 0;
	if (player.use_streaming) {
		player.seek_target_frame = target_frame;
		player.stream_seeking = !seek_now;
	}
	player.position_ms = position_ms;
	audio_position_samples = (int64_t)position_ms * current_sample_rate / 1000;
	pthread_mutex_unlock(&player.mutex);

	if (seek_now) {
		stream_decoder_seek(&player.stream_decoder, target_frame);
		circular_buffer_clear(&player.stream_buffer);
		if (player.resampler)
			src_reset((SRC_STATE*)player.resampler);
		pthread_mutex_lock(&player.mutex);
		player.resample_leftover_count = 0;
		player.stream_eof = false;
		pthread_mutex_unlock(&player.mutex);
	}
}

bool Player_resume(void) {
	pthread_mutex_lock(&player.mutex);
	bool seeking = player.stream_seeking;
	pthread_mutex_unlock(&player.mutex);
	return seeking;
}

void Player_setVolume(float volume) {
	if (volume < 0.0f)
		volume = 0.0f;
	if (volume > 1.0f)
		volume = 1.0f;
	pthread_mutex_lock(&player.mutex);
	player.volume = volume;
	pthread_mutex_unlock(&player.mutex);
}

void Player_setPlaybackSpeed(float speed) {
	if (speed < 0.5f)
		speed = 0.5f;
	if (speed > 2.0f)
		speed = 2.0f;
	pthread_mutex_lock(&player.mutex);
	player.playback_speed = speed;
	pthread_mutex_unlock(&player.mutex);
}

void Player_setRepeat(bool repeat) {
	pthread_mutex_lock(&player.mutex);
	player.repeat = repeat;
	pthread_mutex_unlock(&player.mutex);
}

int Player_getSnapshot(PlayerSnapshot* snapshot) {
	if (!snapshot || !player_core_initialized)
		return -1;

	pthread_mutex_lock(&player.mutex);
	memset(snapshot, 0, sizeof(*snapshot));
	snapshot->state = player.state;
	snapshot->format = player.format;
	memcpy(snapshot->current_file, player.current_file, sizeof(snapshot->current_file));
	memcpy(&snapshot->track_info, &player.track_info, sizeof(snapshot->track_info));
	snapshot->position_ms = player.position_ms;
	snapshot->volume = player.volume;
	snapshot->repeat = player.repeat;
	snapshot->playback_speed = player.playback_speed;
	snapshot->source_sample_rate = player.use_streaming ? player.stream_decoder.source_sample_rate : current_sample_rate;
	snapshot->output_sample_rate = current_sample_rate;
	snapshot->audio_open = player.audio_device > 0 && player.audio_initialized;
	snapshot->stream_eof = player.stream_eof && circular_buffer_available(&player.stream_buffer) == 0;
	pthread_mutex_unlock(&player.mutex);
	return 0;
}

PlayerState Player_getState(void) {
	if (!player_core_initialized)
		return PLAYER_STATE_STOPPED;
	pthread_mutex_lock(&player.mutex);
	PlayerState state = player.state;
	pthread_mutex_unlock(&player.mutex);
	return state;
}

int Player_getPosition(void) {
	PlayerSnapshot snapshot;
	return Player_getSnapshot(&snapshot) == 0 ? snapshot.position_ms : 0;
}

int Player_getDuration(void) {
	PlayerSnapshot snapshot;
	return Player_getSnapshot(&snapshot) == 0 ? snapshot.track_info.duration_ms : 0;
}

int Player_getOutputSampleRate(void) {
	PlayerSnapshot snapshot;
	return Player_getSnapshot(&snapshot) == 0 ? snapshot.output_sample_rate : 0;
}

int Player_getVisBuffer(int16_t* buffer, int max_samples) {
	if (!buffer || max_samples <= 0)
		return 0;

	pthread_mutex_lock(&player.vis_mutex);
	int samples_to_copy = player.vis_buffer_pos;
	if (samples_to_copy > max_samples)
		samples_to_copy = max_samples;
	if (samples_to_copy > 0) {
		memcpy(buffer, player.vis_buffer, samples_to_copy * sizeof(int16_t));
	}
	pthread_mutex_unlock(&player.vis_mutex);

	return samples_to_copy;
}

SDL_Surface* Player_getAlbumArt(void) {
	// Return embedded album art if available
	if (player.album_art) {
		return player.album_art;
	}
	// Fallback to internet-fetched album art (from radio module)
	return album_art_get();
}

void Player_update(void) {
	AudioMgr_pollEvents(); // callback triggers reopen_audio_device() if needed
}
