// Start, reload and shutdown of the podcast module, and the state its parts share.
#include "podcast_internal.h"
#include "../common/tz_country.h"
#include "../common/utils.h"
#include "../common/wifi.h"
#include "ui_podcast.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Module state
static bool podcast_initialized = false;
char error_message[256] = "";

// Current playback state
PodcastFeed* current_feed = NULL;
int current_feed_index = -1;
int current_episode_index = -1;

// ============================================================================
// Initialization
// ============================================================================

static int podcast_init_internal(bool enable_catalog_and_downloads) {
	if (podcast_initialized)
		return 0; // Already initialized

	snprintf(podcast_data_dir, sizeof(podcast_data_dir), "%s/" PODCAST_DATA_DIR, SHARED_USERDATA_PATH);
	snprintf(subscriptions_file, sizeof(subscriptions_file), "%s/" PODCAST_SUBSCRIPTIONS_FILE, podcast_data_dir);
	snprintf(progress_file, sizeof(progress_file), "%s/progress.json", podcast_data_dir);
	snprintf(downloads_file, sizeof(downloads_file), "%s/downloads.json", podcast_data_dir);
	snprintf(charts_cache_file, sizeof(charts_cache_file), "%s/charts.json", podcast_data_dir);
	snprintf(continue_listening_file, sizeof(continue_listening_file), "%s/continue_listening.json", podcast_data_dir);
	snprintf(download_dir, sizeof(download_dir), "%s/Podcasts", SDCARD_PATH);

	if (enable_catalog_and_downloads) {
		// The full UI owner creates its catalog and download directories. The
		// playback owner remains read-only until it explicitly saves progress.
		mkdir_p(podcast_data_dir);
		mkdir(download_dir, 493);
	}

	// Detect country code from system timezone, else the LANG environment variable
	char country[8];
	if (TZ_currentCountryCode(country, sizeof(country)) && strlen(country) == 2) {
		charts_country_code[0] = tolower((unsigned char)country[0]);
		charts_country_code[1] = tolower((unsigned char)country[1]);
		charts_country_code[2] = '\0';
	} else {
		const char* lang = getenv("LANG");
		if (lang && strlen(lang) >= 5 && lang[2] == '_') {
			charts_country_code[0] = tolower(lang[3]);
			charts_country_code[1] = tolower(lang[4]);
			charts_country_code[2] = '\0';
		}
	}

	// Validate country code - if not supported by Apple Podcast, fallback to US
	if (!is_apple_podcast_country(charts_country_code)) {
		strcpy(charts_country_code, "us");
	}

	// Load saved playback/catalog data. The playback owner deliberately does
	// not load or start the UI-owned download queue.
	Podcast_loadSubscriptions();
	if (enable_catalog_and_downloads) {
		Podcast_loadDownloadQueue();
		if (download_queue_count > 0 && Wifi_isConnected())
			Podcast_startDownloads();
	}

	load_progress_file();

	// Load and validate continue listening entries, under the lock the UI and
	// the daemon share: both run this at start
	int continue_lock = lock_continue_listening();
	load_continue_listening();
	validate_continue_listening();
	if (continue_lock >= 0)
		unlock_continue_listening(continue_lock);

	podcast_initialized = true;
	return 0;
}

int Podcast_init(void) {
	return podcast_init_internal(true);
}

int Podcast_initPlayback(void) {
	return podcast_init_internal(false);
}

void Podcast_reloadPlaybackData(void) {
	char current_feed_url[PODCAST_MAX_URL] = "";
	char current_episode_guid[PODCAST_MAX_GUID] = "";
	if (current_feed && current_feed_index >= 0 && current_episode_index >= 0) {
		strncpy(current_feed_url, current_feed->feed_url, sizeof(current_feed_url) - 1);
		PodcastEpisode episode;
		if (Podcast_getEpisode(current_feed_index, current_episode_index, &episode))
			strncpy(current_episode_guid, episode.guid, sizeof(current_episode_guid) - 1);
	}

	Podcast_loadSubscriptions();
	load_progress_file();
	Podcast_invalidateEpisodeCache();

	/* Reloading catalog files must not rebind an in-flight decoder to a new
	 * array slot. Restore the owner identity by feed URL and episode GUID. */
	current_feed_index = Podcast_findFeedIndex(current_feed_url);
	current_feed = Podcast_getSubscription(current_feed_index);
	current_episode_index = -1;
	if (current_feed && current_episode_guid[0]) {
		for (int i = 0; i < current_feed->episode_count; i++) {
			PodcastEpisode episode;
			if (Podcast_getEpisode(current_feed_index, i, &episode) &&
				strcmp(episode.guid, current_episode_guid) == 0) {
				current_episode_index = i;
				break;
			}
		}
	}
}

#ifndef MUSIC_UI_BUILD
void Podcast_cleanupPlayback(void) {
	Podcast_stop();
	Podcast_flushProgress();
	podcast_initialized = false;
}
#else
void Podcast_cleanupPlayback(void) {
	podcast_initialized = false;
}
#endif

void Podcast_cleanupCatalog(void) {
	Podcast_cancelSearch();
	Podcast_stopDownloads();

	for (int i = 0; i < 20 && refresh_running; i++)
		usleep(100000);
	Podcast_saveSubscriptions();
	Podcast_saveDownloadQueue();
	/* Continue-listening entries are shared with the playback owner. Never
	 * serialize this process's stale cache while the owner may have changed it. */
	Podcast_reloadProgress();
	Podcast_clearThumbnailCache();
	podcast_initialized = false;
}

const char* Podcast_getError(void) {
	return error_message;
}
