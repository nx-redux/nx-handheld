#include "music_request_validation.h"
#include "music_service_server.h"
#include "daemon_internal.h"
#include "podcast.h"
#include "radio.h"
#include "settings.h"
#include "api.h"
#include <SDL2/SDL.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void InitSettings(void);
void QuitSettings(void);
int GetMusicVolume(void);
void SetMusicVolume(int volume);

/* Main-loop poll cadence. poll() still returns at once on socket activity, so
 * this only bounds the poll_hid()/service_tick() cadence: 100 Hz while playing,
 * 10 Hz when paused, stopped, or sleeping. */
#define MUSIC_POLL_ACTIVE_MS 10
#define MUSIC_POLL_IDLE_MS 100

volatile sig_atomic_t quit = 0;
bool eof_advanced = false;
MusicSource active_source = MUSIC_SOURCE_NONE;
int podcast_feed_index = -1;
int podcast_episode_index = -1;
static char podcast_feed_url[MUSIC_SERVICE_MAX_PATH];
static char podcast_episode_guid[128];
bool podcast_waiting_for_seek = false;
static int64_t podcast_last_progress_ms;
int64_t local_last_resume_ms = 0;
bool radio_paused = false;
ResumeTransportState podcast_resume_transport = RESUME_TRANSPORT_PLAYING;
char service_error[MUSIC_SERVICE_MAX_ERROR] = {0};
static int applied_music_volume = -1;

/* Podcast downloads use this hook to keep the foreground app's autosleep
 * policy unchanged. The service has no UI or autosleep state to manage. */
void ModuleCommon_setAutosleepDisabled(bool disabled) {
	(void)disabled;
}

void Podcast_clearThumbnailCache(void) {
}

int64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sync_music_volume(void) {
	int volume = GetMusicVolume();
	if (volume < 0)
		volume = 0;
	if (volume > 20)
		volume = 20;
	if (volume != applied_music_volume) {
		Player_setVolume(volume / 20.0f);
		applied_music_volume = volume;
	}
}

static void on_signal(int sig) {
	if (sig == SIGINT || sig == SIGTERM)
		quit = 1;
}

static void fill_snapshot(MusicResponseWire* response) {
	PlayerSnapshot snapshot;
	memset(&response->snapshot, 0, sizeof(response->snapshot));
	if (service_error[0])
		strncpy(response->error, service_error, sizeof(response->error) - 1);
	if (wake_failed)
		strncpy(response->error, "audio wake timed out", sizeof(response->error) - 1);
	response->snapshot.source = active_source;
	response->snapshot.loaded = active_source != MUSIC_SOURCE_NONE;
	if (!response->snapshot.loaded || Player_getSnapshot(&snapshot) != 0)
		return;
	update_artwork(&snapshot);
	response->snapshot.state = snapshot.state;
	/* The decoder stops at a track's end before the main loop advances the
	 * queue, so a snapshot served in between is mid-queue, not finished. */
	if (active_source == MUSIC_SOURCE_LOCAL && snapshot.state == PLAYER_STATE_STOPPED &&
		snapshot.stream_eof && !eof_advanced)
		response->snapshot.state = MUSIC_STATE_PLAYING;
	response->snapshot.format = snapshot.format;
	response->snapshot.position_ms = snapshot.position_ms;
	response->snapshot.duration_ms = snapshot.track_info.duration_ms;
	response->snapshot.volume = snapshot.volume;
	response->snapshot.repeat = snapshot.repeat ? 1 : 0;
	response->snapshot.shuffle = shuffle_enabled ? 1 : 0;
	response->snapshot.playback_speed = snapshot.playback_speed;
	response->snapshot.source_sample_rate = snapshot.source_sample_rate;
	response->snapshot.output_sample_rate = snapshot.output_sample_rate;
	response->snapshot.audio_open = snapshot.audio_open ? 1 : 0;
	response->snapshot.stream_eof = snapshot.stream_eof ? 1 : 0;
	response->snapshot.source = active_source;
	response->snapshot.source_state = snapshot.state;
	response->snapshot.queue_count = Playlist_getCount(&queue);
	response->snapshot.queue_index = Playlist_getCurrentIndex(&queue);
	response->snapshot.queue_kind = queue_kind;
	response->snapshot.capabilities = 0;
	if (active_source == MUSIC_SOURCE_LOCAL || active_source == MUSIC_SOURCE_PODCAST)
		response->snapshot.capabilities = MUSIC_CAP_PLAY | MUSIC_CAP_PAUSE | MUSIC_CAP_SEEK;
	else if (active_source == MUSIC_SOURCE_RADIO)
		response->snapshot.capabilities = MUSIC_CAP_PLAY | MUSIC_CAP_PAUSE;
	if (snapshot.state == PLAYER_STATE_PLAYING) {
		/* Copy a bounded stereo window. The UI owns the presentation FFT; the
		 * service only exports decoder samples, never an engine or SDL pointer. */
		int16_t samples[MUSIC_VIS_SAMPLE_COUNT] = {0};
		int sample_count = Player_getVisBuffer(samples, MUSIC_VIS_SAMPLE_COUNT);
		if (sample_count > 0)
			memcpy(response->snapshot.visualization_samples, samples,
				   (size_t)sample_count * sizeof(samples[0]));
	}
	if (active_source == MUSIC_SOURCE_RADIO) {
		RadioStation* stations;
		if (Radio_getStations(&stations) > 1)
			response->snapshot.capabilities |= MUSIC_CAP_NEXT | MUSIC_CAP_PREVIOUS;
	} else if (active_source == MUSIC_SOURCE_LOCAL) {
		if ((shuffle_enabled && response->snapshot.queue_count > 1) ||
			response->snapshot.queue_index + 1 < response->snapshot.queue_count)
			response->snapshot.capabilities |= MUSIC_CAP_NEXT;
		if ((shuffle_enabled && shuffle_history_count > 0) || response->snapshot.queue_index > 0)
			response->snapshot.capabilities |= MUSIC_CAP_PREVIOUS;
	}
	strncpy(response->snapshot.artwork_path, artwork_path, sizeof(response->snapshot.artwork_path) - 1);
	strncpy(response->snapshot.current_file, snapshot.current_file, sizeof(response->snapshot.current_file) - 1);
	strncpy(response->snapshot.queue_path, queue_path, sizeof(response->snapshot.queue_path) - 1);
	strncpy(response->snapshot.title, snapshot.track_info.title, sizeof(response->snapshot.title) - 1);
	strncpy(response->snapshot.artist, snapshot.track_info.artist, sizeof(response->snapshot.artist) - 1);
	strncpy(response->snapshot.album, snapshot.track_info.album, sizeof(response->snapshot.album) - 1);
	if (active_source == MUSIC_SOURCE_RADIO) {
		const RadioMetadata* metadata = Radio_getMetadata();
		RadioState radio_state = Radio_getState();
		response->snapshot.source_state = radio_state;
		/* Radio owns transport while the generic Player is stopped. Publish a
		 * copied effective state so background policy and OSD controls agree with
		 * the stream instead of exposing Player's unrelated state. */
		if (radio_state == RADIO_STATE_PLAYING)
			response->snapshot.state = MUSIC_STATE_PLAYING;
		else if (radio_state == RADIO_STATE_CONNECTING || radio_state == RADIO_STATE_BUFFERING)
			response->snapshot.state = MUSIC_STATE_PAUSED;
		else if (radio_paused)
			response->snapshot.state = MUSIC_STATE_PAUSED;
		else
			response->snapshot.state = MUSIC_STATE_STOPPED;
		response->snapshot.current_file[0] = '\0';
		strncpy(response->snapshot.current_file, Radio_getCurrentUrl(), sizeof(response->snapshot.current_file) - 1);
		response->snapshot.duration_ms = -1;
		response->snapshot.radio_bitrate = metadata->bitrate;
		response->snapshot.radio_buffer_percent = (int)(Radio_getBufferLevel() * 100.0f);
		strncpy(response->snapshot.title, metadata->title, sizeof(response->snapshot.title) - 1);
		strncpy(response->snapshot.artist, metadata->artist, sizeof(response->snapshot.artist) - 1);
		strncpy(response->snapshot.album, metadata->station_name, sizeof(response->snapshot.album) - 1);
		if (Radio_getState() == RADIO_STATE_ERROR)
			strncpy(response->error, Radio_getError(), sizeof(response->error) - 1);
	} else if (active_source == MUSIC_SOURCE_PODCAST) {
		PodcastFeed* feed = Podcast_getSubscription(podcast_feed_index);
		PodcastEpisode episode;
		response->snapshot.source_state = Podcast_isActive() ? snapshot.state : PLAYER_STATE_STOPPED;
		response->snapshot.podcast_progress_sec = snapshot.position_ms / 1000;
		if (feed) {
			strncpy(response->snapshot.podcast_feed_url, feed->feed_url,
					sizeof(response->snapshot.podcast_feed_url) - 1);
			if (Podcast_getEpisode(podcast_feed_index, podcast_episode_index, &episode)) {
				strncpy(response->snapshot.podcast_episode_guid, episode.guid,
						sizeof(response->snapshot.podcast_episode_guid) - 1);
				strncpy(response->snapshot.title, episode.title, sizeof(response->snapshot.title) - 1);
				response->snapshot.duration_ms = Podcast_getDuration();
			}
		}
	}
}

static void response_error(MusicResponseWire* response, int status, const char* error) {
	response->status = status;
	if (error)
		strncpy(response->error, error, sizeof(response->error) - 1);
	fill_snapshot(response);
}

int save_podcast_progress(void) {
	if (active_source != MUSIC_SOURCE_PODCAST || !podcast_feed_url[0] || !podcast_episode_guid[0])
		return 0;
	PlayerSnapshot snapshot;
	if (Player_getSnapshot(&snapshot) != 0)
		return -1;
	Podcast_saveProgress(podcast_feed_url, podcast_episode_guid, snapshot.position_ms / 1000);
	Podcast_flushProgress();
	return 0;
}

static void complete_active_podcast(void) {
	char feed_url[MUSIC_SERVICE_MAX_PATH];
	char episode_guid[sizeof(podcast_episode_guid)];
	snprintf(feed_url, sizeof(feed_url), "%s", podcast_feed_url);
	snprintf(episode_guid, sizeof(episode_guid), "%s", podcast_episode_guid);
	Podcast_stop();
	if (feed_url[0] && episode_guid[0]) {
		Podcast_markAsPlayed(feed_url, episode_guid);
		Podcast_removeContinueListening(feed_url, episode_guid);
		Podcast_flushProgress();
	}
	podcast_feed_index = -1;
	podcast_episode_index = -1;
	podcast_feed_url[0] = '\0';
	podcast_episode_guid[0] = '\0';
	podcast_waiting_for_seek = false;
	active_source = MUSIC_SOURCE_NONE;
	Resume_clear();
}

void stop_active_source(void) {
	/* Taken while the source still knows its position; a command writes it at its end. */
	save_resume_state();
	if (active_source == MUSIC_SOURCE_PODCAST)
		save_podcast_progress();
	if (active_source == MUSIC_SOURCE_RADIO) {
		Radio_stop();
	} else if (active_source == MUSIC_SOURCE_PODCAST) {
		Podcast_stop();
		Podcast_flushProgress();
		podcast_feed_index = -1;
		podcast_episode_index = -1;
		podcast_feed_url[0] = '\0';
		podcast_episode_guid[0] = '\0';
		podcast_waiting_for_seek = false;
	} else if (active_source == MUSIC_SOURCE_LOCAL) {
		Player_stop();
	}
	active_source = MUSIC_SOURCE_NONE;
}

static int load_radio(const char* url) {
	if (!url || !url[0] || strlen(url) >= MUSIC_SERVICE_MAX_PATH)
		return MUSIC_STATUS_BAD_REQUEST;
	stop_active_source();
	clear_queue_identity();
	if (Radio_play(url) != 0)
		return MUSIC_STATUS_UNAVAILABLE;
	radio_paused = false;
	active_source = MUSIC_SOURCE_RADIO;
	return MUSIC_STATUS_OK;
}

static bool podcast_identity_exists(const char* feed_url, const char* episode_guid) {
	int feed_index = Podcast_findFeedIndex(feed_url);
	PodcastFeed* feed = Podcast_getSubscription(feed_index);
	if (!feed)
		return false;
	for (int i = 0; i < feed->episode_count; i++) {
		PodcastEpisode episode;
		if (Podcast_getEpisode(feed_index, i, &episode) &&
			strcmp(episode.guid, episode_guid) == 0)
			return true;
	}
	return false;
}

static void resolve_active_podcast(void) {
	podcast_feed_index = Podcast_findFeedIndex(podcast_feed_url);
	podcast_episode_index = -1;
	PodcastFeed* feed = Podcast_getSubscription(podcast_feed_index);
	if (!feed)
		return;
	for (int i = 0; i < feed->episode_count; i++) {
		PodcastEpisode episode;
		if (Podcast_getEpisode(podcast_feed_index, i, &episode) &&
			strcmp(episode.guid, podcast_episode_guid) == 0) {
			podcast_episode_index = i;
			return;
		}
	}
}

int load_podcast(const MusicPodcastLoadRequest* request, bool autoplay) {
	if (!request || !request->feed_url[0] || !request->episode_guid[0] ||
		strlen(request->feed_url) >= MUSIC_SERVICE_MAX_PATH || strlen(request->episode_guid) >= sizeof(request->episode_guid))
		return MUSIC_STATUS_BAD_REQUEST;
	stop_active_source();
	clear_queue_identity();
	/* The UI owns subscriptions/downloads. Refresh the playback catalog only
	 * at an explicit source load, while preserving the decoder identity above. */
	Podcast_reloadPlaybackData();
	int result = Podcast_loadDownloaded(request->feed_url, request->episode_guid);
	if (result < 0) {
		Podcast_stop();
		return MUSIC_STATUS_NOT_FOUND;
	}
	podcast_feed_index = Podcast_findFeedIndex(request->feed_url);
	podcast_episode_index = -1;
	snprintf(podcast_feed_url, sizeof(podcast_feed_url), "%s", request->feed_url);
	snprintf(podcast_episode_guid, sizeof(podcast_episode_guid), "%s", request->episode_guid);
	PodcastFeed* feed = Podcast_getSubscription(podcast_feed_index);
	PodcastEpisode episode;
	if (feed) {
		for (int i = 0; i < feed->episode_count; i++) {
			if (Podcast_getEpisode(podcast_feed_index, i, &episode) &&
				strcmp(episode.guid, request->episode_guid) == 0) {
				podcast_episode_index = i;
				break;
			}
		}
	}
	if (podcast_episode_index < 0) {
		podcast_feed_url[0] = '\0';
		podcast_episode_guid[0] = '\0';
		Podcast_stop();
		return MUSIC_STATUS_INTERNAL;
	}
	active_source = MUSIC_SOURCE_PODCAST;
	podcast_waiting_for_seek = result == 1;
	podcast_last_progress_ms = now_ms();
	if (autoplay && !podcast_waiting_for_seek && Player_play() != 0) {
		stop_active_source();
		return MUSIC_STATUS_UNAVAILABLE;
	}
	return MUSIC_STATUS_OK;
}

static bool has_active_source(void) {
	return active_source != MUSIC_SOURCE_NONE;
}

static int toggle_active_source(void) {
	if (!has_active_source())
		return MUSIC_STATUS_NOT_FOUND;

	if (active_source == MUSIC_SOURCE_RADIO) {
		if (Radio_isActive()) {
			Radio_stop();
			radio_paused = true;
			return MUSIC_STATUS_OK;
		}
		return load_radio(Radio_getCurrentUrl());
	}
	if (active_source != MUSIC_SOURCE_LOCAL && active_source != MUSIC_SOURCE_PODCAST)
		return MUSIC_STATUS_NOT_FOUND;

	PlayerSnapshot snapshot;
	if (Player_getSnapshot(&snapshot) != 0)
		return MUSIC_STATUS_INTERNAL;
	if (!snapshot.current_file[0])
		return MUSIC_STATUS_NOT_FOUND;
	if (snapshot.state == PLAYER_STATE_PLAYING || snapshot.state == PLAYER_STATE_PAUSED) {
		Player_togglePause();
		return MUSIC_STATUS_OK;
	}
	if (snapshot.state == PLAYER_STATE_STOPPED)
		return Player_play() == 0 ? MUSIC_STATUS_OK : MUSIC_STATUS_UNAVAILABLE;
	return MUSIC_STATUS_INTERNAL;
}

static void handle_command(uint16_t command, const unsigned char* payload, size_t length,
						   MusicResponseWire* response) {
	memset(response, 0, sizeof(*response));
	if (command != MUSIC_CMD_SNAPSHOT) {
		/* Every real command is activity; a SNAPSHOT poll from an open panel
		 * must never keep the idle owner alive. */
		idle_since_ms = now_ms();
	}
	if (!MusicRequest_isValidPayload(command, payload, length)) {
		response_error(response, MUSIC_STATUS_BAD_REQUEST, "command failed");
		return;
	}
	int status = MUSIC_STATUS_OK;
	/* Stopping the old source, loading the new one and the command itself each
	 * save; only the last state is worth an fsync. */
	Resume_hold();
	switch (command) {
	case MUSIC_CMD_SNAPSHOT:
		break;
	case MUSIC_CMD_LOAD:
		status = load_path((const MusicLoadRequest*)payload);
		break;
	case MUSIC_CMD_LOAD_PLAYLIST:
		status = load_playlist((const MusicPlaylistLoadRequest*)payload);
		break;
	case MUSIC_CMD_RADIO_LOAD:
		status = load_radio(((const MusicRadioLoadRequest*)payload)->url);
		break;
	case MUSIC_CMD_PODCAST_LOAD:
		podcast_resume_transport = RESUME_TRANSPORT_PLAYING;
		status = load_podcast((const MusicPodcastLoadRequest*)payload, true);
		break;
	case MUSIC_CMD_SELECT:
	case MUSIC_CMD_SEEK:
	case MUSIC_CMD_REPEAT:
		if (command != MUSIC_CMD_REPEAT && !has_active_source())
			status = MUSIC_STATUS_NOT_FOUND;
		else if (command == MUSIC_CMD_SELECT)
			status = select_index(((const MusicIntRequest*)payload)->value);
		else if (command == MUSIC_CMD_SEEK)
			Player_seek(((const MusicIntRequest*)payload)->value);
		else {
			bool repeat = ((const MusicIntRequest*)payload)->value != 0;
			Player_setRepeat(repeat);
		}
		break;
	case MUSIC_CMD_SET_SHUFFLE:
		shuffle_enabled = ((const MusicIntRequest*)payload)->value != 0;
		if (!shuffle_enabled)
			shuffle_history_count = 0;
		break;
	case MUSIC_CMD_PODCAST_PROGRESS:
	case MUSIC_CMD_PODCAST_MARK_PLAYED: {
		const MusicPodcastProgressRequest* progress = (const MusicPodcastProgressRequest*)payload;
		Podcast_reloadPlaybackData();
		if (active_source == MUSIC_SOURCE_PODCAST)
			resolve_active_podcast();
		if (progress->position_sec < -1) {
			status = MUSIC_STATUS_BAD_REQUEST;
			break;
		}
		if (!podcast_identity_exists(progress->feed_url, progress->episode_guid)) {
			status = MUSIC_STATUS_NOT_FOUND;
			break;
		}
		if (progress->position_sec == -1) {
			Podcast_markAsPlayed(progress->feed_url, progress->episode_guid);
			Podcast_removeContinueListening(progress->feed_url, progress->episode_guid);
		} else {
			Podcast_saveProgress(progress->feed_url, progress->episode_guid, progress->position_sec);
			if (active_source == MUSIC_SOURCE_PODCAST)
				podcast_last_progress_ms = now_ms();
		}
		Podcast_flushProgress();
	} break;
	case MUSIC_CMD_SET_VOLUME:
		if (((const MusicIntRequest*)payload)->value < 0 ||
			((const MusicIntRequest*)payload)->value > 20)
			status = MUSIC_STATUS_BAD_REQUEST;
		else {
			int volume = ((const MusicIntRequest*)payload)->value;
			SetMusicVolume(volume);
			sync_music_volume();
		}
		break;
	case MUSIC_CMD_SET_SPEED:
		if (((const MusicSpeedRequest*)payload)->speed < 0.5f ||
			((const MusicSpeedRequest*)payload)->speed > 2.0f)
			status = MUSIC_STATUS_BAD_REQUEST;
		else
			Player_setPlaybackSpeed(((const MusicSpeedRequest*)payload)->speed);
		break;
	case MUSIC_CMD_AUDIO_SETTINGS: {
		const MusicAudioSettingsRequest* settings = (const MusicAudioSettingsRequest*)payload;
		if (settings->bass_filter_hz < 0 ||
			settings->soft_limiter_threshold < 0.0f || settings->soft_limiter_threshold > 1.0f ||
			settings->resampler_quality < 0 || settings->resampler_quality > 2 ||
			(settings->buffer_frames != 1024 && settings->buffer_frames != 2048 &&
			 settings->buffer_frames != 4096) ||
			settings->rate_mode_follow < 0 ||
			settings->rate_mode_follow > 1)
			status = MUSIC_STATUS_BAD_REQUEST;
		else {
			Settings_setAudioValues(settings->bass_filter_hz, settings->soft_limiter_threshold,
									settings->rate_mode_follow, settings->resampler_quality, settings->buffer_frames);
			(void)Player_reopenAudioDevice();
		}
		break;
	}
	case MUSIC_CMD_SHUFFLE:
		if (!has_active_source())
			status = MUSIC_STATUS_NOT_FOUND;
		else {
			int index = Playlist_shuffle(&queue);
			status = index < 0 ? MUSIC_STATUS_NOT_FOUND : select_index(index);
		}
		break;
	case MUSIC_CMD_PLAY:
		if (!has_active_source())
			status = MUSIC_STATUS_NOT_FOUND;
		else {
			if (active_source == MUSIC_SOURCE_PODCAST && podcast_waiting_for_seek)
				podcast_resume_transport = RESUME_TRANSPORT_PLAYING;
			if (active_source == MUSIC_SOURCE_RADIO)
				radio_paused = false;
			if (active_source == MUSIC_SOURCE_RADIO && !Radio_isActive())
				status = load_radio(Radio_getCurrentUrl());
			else if (active_source == MUSIC_SOURCE_PODCAST && podcast_waiting_for_seek)
				status = MUSIC_STATUS_OK;
			else if (Player_play() != 0)
				status = MUSIC_STATUS_UNAVAILABLE;
		}
		break;
	case MUSIC_CMD_PAUSE:
		if (!has_active_source())
			status = MUSIC_STATUS_NOT_FOUND;
		else if (active_source == MUSIC_SOURCE_RADIO) {
			radio_paused = true;
			Radio_stop();
		} else {
			if (active_source == MUSIC_SOURCE_PODCAST && podcast_waiting_for_seek)
				podcast_resume_transport = RESUME_TRANSPORT_PAUSED;
			Player_pause();
		}
		break;
	case MUSIC_CMD_STOP:
		stop_active_source();
		Resume_clear();
		clear_sleep_resume_intent();
		radio_paused = false;
		break;
	case MUSIC_CMD_TOGGLE:
		status = toggle_active_source();
		break;
	case MUSIC_CMD_NEXT:
		if (active_source == MUSIC_SOURCE_RADIO) {
			RadioStation* stations;
			int count = Radio_getStations(&stations);
			int index = Radio_findCurrentStationIndex();
			if (count <= 0 || index < 0)
				status = MUSIC_STATUS_NOT_FOUND;
			else
				status = load_radio(stations[(index + 1) % count].url);
		} else if (active_source == MUSIC_SOURCE_LOCAL) {
			status = advance(1);
		} else {
			status = MUSIC_STATUS_NOT_FOUND;
		}
		break;
	case MUSIC_CMD_PREVIOUS:
		if (active_source == MUSIC_SOURCE_RADIO) {
			RadioStation* stations;
			int count = Radio_getStations(&stations);
			int index = Radio_findCurrentStationIndex();
			if (count <= 0 || index < 0)
				status = MUSIC_STATUS_NOT_FOUND;
			else
				status = load_radio(stations[(index - 1 + count) % count].url);
		} else if (active_source == MUSIC_SOURCE_LOCAL) {
			status = advance(-1);
		} else {
			status = MUSIC_STATUS_NOT_FOUND;
		}
		break;
	case MUSIC_CMD_SLEEP:
		status = enter_sleep();
		break;
	case MUSIC_CMD_WAKE:
		/* An explicit wake starts a fresh bounded routing wait after a prior
		 * timeout, while repeated polling remains non-blocking. */
		wake_failed = false;
		wake_deadline_ms = sleeping ? now_ms() + WAKE_ROUTE_DEADLINE_MS : 0;
		status = wake_from_sleep();
		wake_pending = status != MUSIC_STATUS_OK && sleeping;
		if (wake_pending && wake_deadline_ms == 0)
			wake_deadline_ms = now_ms() + WAKE_ROUTE_DEADLINE_MS;
		break;
	case MUSIC_CMD_SHUTDOWN:
		/* Flush intent now and answer at once; the source teardown (which can
		 * block in the radio worker join) runs after the loop, once the caller
		 * has its reply. */
		if (active_source == MUSIC_SOURCE_PODCAST)
			save_podcast_progress();
		save_resume_state();
		quit = 1;
		break;
	default:
		status = MUSIC_STATUS_BAD_REQUEST;
		break;
	}
	if (status == MUSIC_STATUS_OK && command != MUSIC_CMD_SNAPSHOT) {
		service_error[0] = '\0';
		if (command != MUSIC_CMD_STOP)
			save_resume_state();
	}
	Resume_flush();
	response_error(response, status, status == MUSIC_STATUS_OK ? NULL : "command failed");
}

static void service_tick(void) {
	sync_music_volume();
	if (wake_pending) {
		int wake_status = wake_from_sleep();
		if (wake_status == MUSIC_STATUS_OK) {
			wake_pending = false;
		} else if (wake_deadline_ms > 0 && now_ms() >= wake_deadline_ms) {
			wake_pending = false;
			wake_failed = true;
		}
	}
	Radio_update();
	if (active_source == MUSIC_SOURCE_RADIO && Radio_getState() == RADIO_STATE_ERROR) {
		PlayerSnapshot snapshot;
		if (Player_getSnapshot(&snapshot) == 0 && snapshot.audio_open)
			Player_closeAudioDevice();
	}
	Podcast_update();
	if (!sleeping)
		Player_update();
	int64_t now = now_ms();

	if ((active_source == MUSIC_SOURCE_LOCAL || active_source == MUSIC_SOURCE_RADIO ||
		 active_source == MUSIC_SOURCE_PODCAST) &&
		now - local_last_resume_ms >= MUSIC_RESUME_SAVE_INTERVAL_MS) {
		save_resume_state();
		local_last_resume_ms = now;
	}
	if (!sleeping && active_source == MUSIC_SOURCE_PODCAST) {
		PlayerSnapshot snapshot;
		if (podcast_waiting_for_seek && !Player_resume()) {
			podcast_waiting_for_seek = false;
			if (podcast_resume_transport == RESUME_TRANSPORT_PLAYING) {
				if (Player_play() != 0)
					stop_active_source();
			} else if (podcast_resume_transport == RESUME_TRANSPORT_PAUSED) {
				/* A completed seek leaves the decoder stopped. Establish paused
				 * state directly; opening then closing the PCM is unnecessary. */
				Player_pause();
			}
		}
		if (active_source != MUSIC_SOURCE_PODCAST || Player_getSnapshot(&snapshot) != 0)
			return;
		if (snapshot.stream_eof && snapshot.state == PLAYER_STATE_STOPPED) {
			complete_active_podcast();
			return;
		}
		if (now - podcast_last_progress_ms >= 30000 && snapshot.position_ms > 0) {
			if (podcast_feed_url[0] && podcast_episode_guid[0]) {
				Podcast_saveProgress(podcast_feed_url, podcast_episode_guid, snapshot.position_ms / 1000);
				Podcast_flushProgress();
			}
			podcast_last_progress_ms = now;
		}
	}
}

static void poll_hid(void) {
	USBHIDEvent event;
	while ((event = Player_pollUSBHID()) != USB_HID_EVENT_NONE) {
		MusicResponseWire response;
		if (event == USB_HID_EVENT_PLAY_PAUSE)
			(void)handle_command(MUSIC_CMD_TOGGLE, NULL, 0, &response);
		else if (event == USB_HID_EVENT_NEXT_TRACK)
			(void)handle_command(MUSIC_CMD_NEXT, NULL, 0, &response);
		else if (event == USB_HID_EVENT_PREV_TRACK)
			(void)handle_command(MUSIC_CMD_PREVIOUS, NULL, 0, &response);
	}
}

#ifdef NX_DESKTOP
/* Desktop build: this runs on a thread inside the Music Player UI
 * (workspace/desktop/platform/stubs/desktop_music.c), which keeps its own
 * SIGINT/SIGTERM handlers and stops the owner with MUSIC_CMD_SHUTDOWN. */
#define main musicplayerd_main
#endif
int main(void) {
#ifndef NX_DESKTOP
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
#else
	(void)on_signal;
#endif
	signal(SIGPIPE, SIG_IGN);

	// Seed rand() for queue shuffle (Playlist_shuffle runs in this process)
	srand((unsigned int)time(NULL));

	if (MusicServiceServer_open() != 0)
		return EXIT_FAILURE;
	Playlist_init(&queue);
	Resume_init();
	InitSettings();
	Settings_setOwnerMode(true);
	Settings_init();
	int radio_ready = Radio_init() == 0;
	int podcast_ready = radio_ready && Podcast_initPlayback() == 0;
	int player_ready = podcast_ready && Player_coreInit() == 0;
	if (player_ready)
		sync_music_volume();
	if (!player_ready) {
		if (podcast_ready)
			Podcast_cleanupPlayback();
		if (radio_ready)
			Radio_quit();
		Settings_quit();
		QuitSettings();
		Playlist_free(&queue);
		MusicServiceServer_close();
		return EXIT_FAILURE;
	}
	/* Before the first poll: no command can be served ahead of the restore. */
	if (Resume_isAvailable())
		attempt_restore();

	while (!quit) {
		IdleClass cls = idle_class();
		int poll_timeout_ms = (cls == IDLE_PLAYING && !sleeping) ? MUSIC_POLL_ACTIVE_MS : MUSIC_POLL_IDLE_MS;
		MusicServiceServer_poll(handle_command, poll_timeout_ms);
		poll_hid();
		int64_t work_start_ms = now_ms();
		service_tick();
		check_idle_exit();
		PlayerSnapshot snapshot;
		bool have_snapshot = Player_getSnapshot(&snapshot) == 0;
		if (active_source == MUSIC_SOURCE_LOCAL && !eof_advanced && have_snapshot &&
			snapshot.stream_eof && snapshot.state == PLAYER_STATE_STOPPED) {
			/* Player handles repeat at the decoder boundary. Otherwise the owner,
			 * not the detached UI, advances its queue (including shuffle). */
			Resume_hold();
			if (advance(1) == MUSIC_STATUS_OK) {
				Resume_flush();
				(void)Player_play();
			} else {
				/* A naturally exhausted queue is not a boot-resume request. */
				stop_active_source();
				Resume_clear();
				clear_queue_identity();
				Resume_flush();
			}
			eof_advanced = true;
			have_snapshot = Player_getSnapshot(&snapshot) == 0;
		}
		if (have_snapshot && !snapshot.stream_eof)
			eof_advanced = false;
		/* Clients poll with a 100 ms budget; a longer stall here (track change,
		 * sink reopen) is what they see as an unanswered snapshot. */
		int64_t work_ms = now_ms() - work_start_ms;
		if (work_ms > 100)
			LOG_info("owner loop busy %lld ms\n", (long long)work_ms);
	}
	stop_active_source();
	Radio_quit();
	Podcast_cleanupPlayback();
	Player_quit();
	Settings_quit();
	QuitSettings();
	Playlist_free(&queue);
	cleanup_owned_artwork();
	MusicServiceServer_close();
	return EXIT_SUCCESS;
}
