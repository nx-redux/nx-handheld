// Playing downloaded episodes. Playback owner (musicplayerd) only.
#include "podcast_internal.h"
#include "player.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int current_episode_duration_sec = 0;

// ============================================================================
// Playback (local files only)
// ============================================================================

int Podcast_loadAndSeek(PodcastFeed* feed, int episode_index) {
	if (!feed || episode_index < 0 || episode_index >= feed->episode_count) {
		return -1;
	}

	int feed_idx = get_feed_index(feed);
	if (feed_idx < 0)
		return -1;

	PodcastEpisode ep;
	if (!Podcast_getEpisode(feed_idx, episode_index, &ep))
		return -1;

	char local_path[PODCAST_MAX_URL];
	if (!episode_path(feed, &ep, local_path, sizeof(local_path)) || access(local_path, F_OK) != 0) {
		snprintf(error_message, sizeof(error_message), "Episode not downloaded");
		return -1;
	}

	current_feed = feed;
	current_feed_index = feed_idx;
	current_episode_index = episode_index;

	if (Player_load(local_path) == 0) {
		current_episode_duration_sec = ep.duration_sec;
		if (ep.progress_sec > 0) {
			Player_seek(ep.progress_sec * 1000);
		}
		// Don't call Player_play() — caller waits for seek to finish
		return ep.progress_sec > 0 ? 1 : 0; // 1 = seeking, 0 = ready to play
	}

	snprintf(error_message, sizeof(error_message), "Failed to load local file");
	return -1;
}

int Podcast_loadDownloaded(const char* feed_url, const char* episode_guid) {
	if (!feed_url || !feed_url[0] || !episode_guid || !episode_guid[0])
		return -1;

	for (int feed_index = 0; feed_index < subscription_count; feed_index++) {
		PodcastFeed* feed = &subscriptions[feed_index];
		if (strcmp(feed->feed_url, feed_url) != 0)
			continue;
		for (int episode_index = 0; episode_index < feed->episode_count; episode_index++) {
			PodcastEpisode episode;
			if (Podcast_getEpisode(feed_index, episode_index, &episode) &&
				strcmp(episode.guid, episode_guid) == 0)
				return Podcast_loadAndSeek(feed, episode_index);
		}
		return -1;
	}
	return -1;
}

void Podcast_stop(void) {
	if (current_feed && current_feed_index >= 0 && current_episode_index >= 0) {
		// Save progress
		PodcastEpisode ep;
		if (Podcast_getEpisode(current_feed_index, current_episode_index, &ep)) {
			int position = Player_getPosition();
			if (position > 0) {
				int progress_sec = position / 1000; // Convert ms to sec
				Podcast_setEpisodeProgress(current_feed_index, current_episode_index, progress_sec);
				Podcast_saveProgress(current_feed->feed_url, ep.guid, progress_sec);
			}
		}
	}

	Player_stop();

	current_episode_duration_sec = 0;
	current_feed = NULL;
	current_feed_index = -1;
	current_episode_index = -1;
}

int Podcast_getDuration(void) {
	// Return stored duration from episode metadata if available
	if (current_episode_duration_sec > 0) {
		return current_episode_duration_sec * 1000; // Convert to ms
	}
	return Player_getDuration();
}

bool Podcast_isActive(void) {
	// Podcast is active when playing a local file
	return current_feed != NULL && Player_getState() != PLAYER_STATE_STOPPED;
}
