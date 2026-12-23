// The track queue (folder or playlist, with shuffle), and saving and restoring what
// was playing.
#include "daemon_internal.h"
#include "playlist_m3u.h"
#include "podcast.h"
#include "radio.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

PlaylistContext queue = {0};
bool shuffle_enabled = false;
#define SHUFFLE_HISTORY_MAX 32
static int shuffle_history[SHUFFLE_HISTORY_MAX];
int shuffle_history_count = 0;
int queue_kind = MUSIC_QUEUE_NONE;
char queue_path[MUSIC_SERVICE_MAX_PATH] = {0};

void clear_queue_identity(void) {
	queue_kind = MUSIC_QUEUE_NONE;
	queue_path[0] = '\0';
}

static ResumeTransportState resume_transport(PlayerState state) {
	if (state == PLAYER_STATE_PLAYING)
		return RESUME_TRANSPORT_PLAYING;
	if (state == PLAYER_STATE_PAUSED)
		return RESUME_TRANSPORT_PAUSED;
	return RESUME_TRANSPORT_STOPPED;
}

void save_resume_state(void) {
	PlayerSnapshot snapshot;
	if (active_source == MUSIC_SOURCE_LOCAL) {
		if (Player_getSnapshot(&snapshot) != 0 || !snapshot.current_file[0])
			return;
		char folder[sizeof(snapshot.current_file)];
		strncpy(folder, snapshot.current_file, sizeof(folder) - 1);
		folder[sizeof(folder) - 1] = '\0';
		char* slash = strrchr(folder, '/');
		if (slash)
			*slash = '\0';
		ResumeTransportState transport = resume_transport(snapshot.state);
		const char* name = snapshot.track_info.title[0] ? snapshot.track_info.title : snapshot.current_file;
		if (queue_kind == MUSIC_QUEUE_M3U)
			Resume_savePlaylist(queue_path, snapshot.current_file, name,
								Playlist_getCurrentIndex(&queue), snapshot.position_ms, transport,
								snapshot.repeat, shuffle_enabled);
		else if (queue_kind == MUSIC_QUEUE_FOLDER)
			Resume_saveFiles(queue_path, snapshot.current_file, name,
							 Playlist_getCurrentIndex(&queue), snapshot.position_ms, transport,
							 snapshot.repeat, shuffle_enabled);
		else
			Resume_saveFiles(folder, snapshot.current_file, name,
							 Playlist_getCurrentIndex(&queue), snapshot.position_ms, transport,
							 snapshot.repeat, shuffle_enabled);
	} else if (active_source == MUSIC_SOURCE_RADIO) {
		const char* url = Radio_getCurrentUrl();
		if (!url[0])
			return;
		RadioState radio_state = Radio_getState();
		ResumeTransportState transport = radio_paused ? RESUME_TRANSPORT_PAUSED
										 : (radio_state == RADIO_STATE_PLAYING ||
											radio_state == RADIO_STATE_CONNECTING ||
											radio_state == RADIO_STATE_BUFFERING)
											 ? RESUME_TRANSPORT_PLAYING
											 : RESUME_TRANSPORT_STOPPED;
		Resume_saveRadio(url, Radio_getMetadata()->station_name, transport,
						 false, shuffle_enabled);
	} else if (active_source == MUSIC_SOURCE_PODCAST && Player_getSnapshot(&snapshot) == 0) {
		PodcastFeed* feed = Podcast_getSubscription(podcast_feed_index);
		PodcastEpisode episode;
		if (!feed || !Podcast_getEpisode(podcast_feed_index, podcast_episode_index, &episode))
			return;
		ResumeTransportState transport = podcast_waiting_for_seek
											 ? podcast_resume_transport
											 : resume_transport(snapshot.state);
		Resume_savePodcast(feed->feed_url, episode.guid,
						   snapshot.track_info.title[0] ? snapshot.track_info.title : episode.title,
						   snapshot.position_ms, transport, snapshot.repeat, shuffle_enabled);
	}
}

static void restore_failed(const char* message) {
	active_source = MUSIC_SOURCE_NONE;
	Playlist_free(&queue);
	Playlist_init(&queue);
	clear_queue_identity();
	Resume_clear();
	snprintf(service_error, sizeof(service_error), "%s", message);
}

static int restore_local(const ResumeState* saved, ResumeTransportState transport) {
	shuffle_history_count = 0;
	if (saved->type == RESUME_TYPE_FILES) {
		if (!saved->folder_path[0] || access(saved->folder_path, R_OK) != 0)
			return MUSIC_STATUS_NOT_FOUND;
		Playlist_free(&queue);
		Playlist_init(&queue);
		if (Playlist_buildFromDirectory(&queue, saved->folder_path, NULL) <= 0)
			return MUSIC_STATUS_NOT_FOUND;
		queue_kind = MUSIC_QUEUE_FOLDER;
		strncpy(queue_path, saved->folder_path, sizeof(queue_path) - 1);
		queue_path[sizeof(queue_path) - 1] = '\0';
	} else if (saved->type == RESUME_TYPE_PLAYLIST) {
		if (!saved->playlist_path[0] || access(saved->playlist_path, R_OK) != 0)
			return MUSIC_STATUS_NOT_FOUND;
		Playlist_free(&queue);
		Playlist_init(&queue);
		int count = 0;
		if (!queue.tracks || M3U_loadTracks(saved->playlist_path, queue.tracks, PLAYLIST_MAX_TRACKS, &count) != 0 || count <= 0)
			return MUSIC_STATUS_NOT_FOUND;
		queue.track_count = count;
		queue_kind = MUSIC_QUEUE_M3U;
		strncpy(queue_path, saved->playlist_path, sizeof(queue_path) - 1);
		queue_path[sizeof(queue_path) - 1] = '\0';
	} else {
		return MUSIC_STATUS_NOT_FOUND;
	}

	int index = -1;
	for (int i = 0; i < queue.track_count; i++) {
		if (strcmp(queue.tracks[i].path, saved->track_path) == 0) {
			index = i;
			break;
		}
	}
	if (index < 0 || Player_load(saved->track_path) != 0)
		return MUSIC_STATUS_NOT_FOUND;
	queue.current_index = index;
	active_source = MUSIC_SOURCE_LOCAL;
	shuffle_enabled = saved->shuffle;
	Player_setRepeat(saved->repeat);
	if (saved->position_ms > 0)
		Player_seek(saved->position_ms);
	if (transport == RESUME_TRANSPORT_PAUSED) {
		/* Player_pause preserves the loaded decoder and position without
		 * opening the PCM just to establish paused transport state. */
		Player_pause();
	}
	return MUSIC_STATUS_OK;
}

static int restore_saved_playback(void) {
	const ResumeState* saved = Resume_getState();
	if (!saved)
		return MUSIC_STATUS_NOT_FOUND;
	/* A fresh boot never starts playback by itself: a record written while
	 * playing (including after a crash or power cut) lands paused, position
	 * kept, so the first sound is one the user asked for. Wake from sleep
	 * uses enter_sleep/wake_from_sleep, not this path. */
	const ResumeTransportState transport = saved->transport == RESUME_TRANSPORT_PLAYING
											   ? RESUME_TRANSPORT_PAUSED
											   : saved->transport;
	if (saved->source == RESUME_SOURCE_LOCAL)
		return restore_local(saved, transport);
	if (saved->source == RESUME_SOURCE_RADIO) {
		if (!saved->radio_url[0])
			return MUSIC_STATUS_NOT_FOUND;
		radio_paused = transport == RESUME_TRANSPORT_PAUSED;
		if (Radio_prepare(saved->radio_url) != 0)
			return MUSIC_STATUS_NOT_FOUND;
		active_source = MUSIC_SOURCE_RADIO;
		return MUSIC_STATUS_OK;
	}
	if (saved->source == RESUME_SOURCE_PODCAST) {
		MusicPodcastLoadRequest request = {0};
		strncpy(request.feed_url, saved->podcast_feed_url, sizeof(request.feed_url) - 1);
		strncpy(request.episode_guid, saved->podcast_episode_guid, sizeof(request.episode_guid) - 1);
		podcast_resume_transport = transport;
		int status = load_podcast(&request, false);
		if (status == MUSIC_STATUS_OK) {
			shuffle_enabled = saved->shuffle;
			Player_setRepeat(saved->repeat);
			/* Podcast_loadAndSeek uses catalog progress, which may lag a seek
			 * persisted by the owner. Queue the authoritative resume position
			 * before the decoder is allowed to advance or start playback. */
			Player_seek(saved->position_ms);
			/* Loading is deliberately stopped until the authoritative persisted
			 * position has been applied and the requested transport is known. */
			podcast_waiting_for_seek = true;
		}
		return status;
	}
	return MUSIC_STATUS_NOT_FOUND;
}

void attempt_restore(void) {
	if (restore_saved_playback() == MUSIC_STATUS_OK)
		service_error[0] = '\0';
	else
		restore_failed("Saved playback source is unavailable");
}

int load_path(const MusicLoadRequest* request) {
	if (!request || !request->path[0] || strlen(request->path) >= MUSIC_SERVICE_MAX_PATH ||
		strlen(request->selected_path) >= MUSIC_SERVICE_MAX_PATH)
		return MUSIC_STATUS_BAD_REQUEST;
	const char* path = request->path;
	struct stat st;
	if (stat(path, &st) != 0)
		return MUSIC_STATUS_NOT_FOUND;
	PlaylistContext loaded = {0};
	Playlist_init(&loaded);
	if (!loaded.tracks)
		return MUSIC_STATUS_INTERNAL;
	char file_path[MUSIC_SERVICE_MAX_PATH];
	if (S_ISDIR(st.st_mode)) {
		if (Playlist_buildFromDirectory(&loaded, path, request->selected_path[0] ? request->selected_path : NULL) <= 0) {
			Playlist_free(&loaded);
			return MUSIC_STATUS_NOT_FOUND;
		}
		const PlaylistTrack* first = Playlist_getCurrentTrack(&loaded);
		if (!first || (request->selected_path[0] && strcmp(first->path, request->selected_path) != 0)) {
			Playlist_free(&loaded);
			return MUSIC_STATUS_NOT_FOUND;
		}
		strncpy(file_path, first->path, sizeof(file_path) - 1);
	} else {
		strncpy(file_path, path, sizeof(file_path) - 1);
		char directory[MUSIC_SERVICE_MAX_PATH];
		strncpy(directory, path, sizeof(directory) - 1);
		directory[sizeof(directory) - 1] = '\0';
		char* slash = strrchr(directory, '/');
		if (slash)
			*slash = '\0';
		else
			strcpy(directory, ".");
		(void)Playlist_buildFromDirectory(&loaded, directory, path);
	}
	file_path[sizeof(file_path) - 1] = '\0';
	StreamDecoder opened;
	if (Player_open(file_path, &opened) != 0) {
		Playlist_free(&loaded);
		return MUSIC_STATUS_INTERNAL;
	}
	stop_active_source();
	if (Player_loadOpened(file_path, &opened) != 0) {
		Playlist_free(&loaded);
		return MUSIC_STATUS_INTERNAL;
	}
	Playlist_free(&queue);
	queue = loaded;
	clear_queue_identity();
	if (S_ISDIR(st.st_mode)) {
		queue_kind = MUSIC_QUEUE_FOLDER;
		strncpy(queue_path, path, sizeof(queue_path) - 1);
		queue_path[sizeof(queue_path) - 1] = '\0';
	}
	shuffle_history_count = 0;
	active_source = MUSIC_SOURCE_LOCAL;
	eof_advanced = false;
	return MUSIC_STATUS_OK;
}

int load_playlist(const MusicPlaylistLoadRequest* request) {
	if (!request || !request->path[0] || request->index < 0 ||
		strlen(request->path) >= MUSIC_SERVICE_MAX_PATH)
		return MUSIC_STATUS_BAD_REQUEST;
	PlaylistContext loaded = {0};
	Playlist_init(&loaded);
	int count = 0;
	if (loaded.tracks && M3U_loadTracks(request->path, loaded.tracks, PLAYLIST_MAX_TRACKS, &count) != 0)
		count = 0;
	if (count <= 0 || request->index >= count) {
		Playlist_free(&loaded);
		return MUSIC_STATUS_NOT_FOUND;
	}
	loaded.track_count = count;
	loaded.current_index = request->index;
	StreamDecoder opened;
	if (Player_open(loaded.tracks[request->index].path, &opened) != 0) {
		Playlist_free(&loaded);
		return MUSIC_STATUS_INTERNAL;
	}
	stop_active_source();
	if (Player_loadOpened(loaded.tracks[request->index].path, &opened) != 0) {
		Playlist_free(&loaded);
		return MUSIC_STATUS_INTERNAL;
	}
	Playlist_free(&queue);
	queue = loaded;
	queue_kind = MUSIC_QUEUE_M3U;
	strncpy(queue_path, request->path, sizeof(queue_path) - 1);
	queue_path[sizeof(queue_path) - 1] = '\0';
	shuffle_history_count = 0;
	active_source = MUSIC_SOURCE_LOCAL;
	eof_advanced = false;
	local_last_resume_ms = now_ms();
	save_resume_state();
	return MUSIC_STATUS_OK;
}

int select_index(int index) {
	const PlaylistTrack* track = Playlist_getTrack(&queue, index);
	if (!track)
		return MUSIC_STATUS_NOT_FOUND;
	queue.current_index = index;
	stop_active_source();
	if (Player_load(track->path) != 0)
		return MUSIC_STATUS_INTERNAL;
	active_source = MUSIC_SOURCE_LOCAL;
	eof_advanced = false;
	local_last_resume_ms = now_ms();
	save_resume_state();
	return MUSIC_STATUS_OK;
}

int advance(int direction) {
	PlayerSnapshot snapshot;
	Player_getSnapshot(&snapshot);
	int index;
	if (shuffle_enabled && direction > 0) {
		int previous = queue.current_index;
		index = Playlist_shuffle(&queue);
		if (index >= 0 && index != previous) {
			if (shuffle_history_count == SHUFFLE_HISTORY_MAX) {
				memmove(shuffle_history, shuffle_history + 1,
						sizeof(shuffle_history[0]) * (SHUFFLE_HISTORY_MAX - 1));
				shuffle_history_count--;
			}
			shuffle_history[shuffle_history_count++] = previous;
		}
	} else if (shuffle_enabled && direction < 0 && shuffle_history_count) {
		index = shuffle_history[--shuffle_history_count];
		queue.current_index = index;
	} else {
		index = direction > 0 ? Playlist_next(&queue) : Playlist_prev(&queue);
	}
	if (index < 0)
		return MUSIC_STATUS_NOT_FOUND;
	int status = select_index(index);
	if (status == MUSIC_STATUS_OK && snapshot.state == PLAYER_STATE_PLAYING && Player_play() != 0)
		return MUSIC_STATUS_UNAVAILABLE;
	return status;
}
