// The subscription list: subscribing, unsubscribing, refreshing feeds (one or
// all, in the background) and subscriptions.json.
#include "podcast_internal.h"
#include "podcast_path.h"
#include "../common/wget_fetch.h"
#include "../common/ui/ui_image.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

char subscriptions_file[512] = "";

// Subscriptions
PodcastFeed subscriptions[PODCAST_MAX_SUBSCRIPTIONS] = {0};
int subscription_count = 0;
pthread_mutex_t subscriptions_mutex = PTHREAD_MUTEX_INITIALIZER;

// Feed refresh
static pthread_t refresh_thread;
volatile bool refresh_running = false;
static int refresh_feed_index = -1; // -1 = all feeds, >=0 = specific feed
static volatile bool refresh_completed = false;
#define REFRESH_COOLDOWN_SEC 900 // 15 minutes

// Validate a cached image file on disk. Returns true if valid, false if corrupt (and deletes it).
static bool validate_cached_image(const char* path) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return false;

	fseek(f, 0, SEEK_END);
	long fsize = ftell(f);
	if (fsize < 4) {
		fclose(f);
		remove(path);
		return false;
	}

	// Read just the header and the last few KB for validation: the end marker may be followed by trailing data
	// (the download side, UI_imageDataComplete, accepts that too), so it is looked for in the tail, not only at
	// the very end.
	uint8_t header[4] = {0};
	uint8_t tail[4096];
	long tail_len = fsize < (long)sizeof(tail) ? fsize : (long)sizeof(tail);
	fseek(f, 0, SEEK_SET);
	size_t got_header = fread(header, 1, 4, f);
	fseek(f, fsize - tail_len, SEEK_SET);
	size_t got_tail = fread(tail, 1, (size_t)tail_len, f);
	fclose(f);
	if (got_header != 4 || got_tail != (size_t)tail_len) {
		remove(path);
		return false;
	}

	// Check JPEG: FF D8 ... FF D9
	if (header[0] == 0xFF && header[1] == 0xD8) {
		for (long i = tail_len - 2; i >= 0; i--)
			if (tail[i] == 0xFF && tail[i + 1] == 0xD9)
				return true;
		remove(path);
		return false;
	}
	// Check PNG: 89 50 4E 47 ... AE 42 60 82
	if (header[0] == 0x89 && header[1] == 0x50 && header[2] == 0x4E && header[3] == 0x47) {
		for (long i = tail_len - 4; i >= 0; i--)
			if (tail[i] == 0xAE && tail[i + 1] == 0x42 && tail[i + 2] == 0x60 && tail[i + 3] == 0x82)
				return true;
		remove(path);
		return false;
	}
	return true; // Unknown format
}

// Download artwork image to feed's data directory
static void download_feed_artwork(PodcastFeed* feed) {
	if (!feed || !feed->artwork_url[0] || !feed->feed_id[0])
		return;

	char feed_dir[512];
	Podcast_getFeedDataPath(feed->feed_id, feed_dir, sizeof(feed_dir));

	char art_path[768];
	snprintf(art_path, sizeof(art_path), "%s/artwork.jpg", feed_dir);

	// Skip if already cached and valid
	if (validate_cached_image(art_path))
		return;

	// Fetch and save (only if image is complete)
	uint8_t* buf = (uint8_t*)malloc(1024 * 1024);
	if (!buf)
		return;

	int size = wget_fetch(feed->artwork_url, buf, 1024 * 1024);
	if (size > 0 && UI_imageDataComplete(buf, size)) {
		char tmp_path[sizeof(art_path) + 8];
		snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", art_path);
		FILE* f = fopen(tmp_path, "wb");
		if (f) {
			bool wrote = (fwrite(buf, 1, size, f) == (size_t)size && fflush(f) == 0);
			if (fclose(f) != 0)
				wrote = false;
			if (!wrote || rename(tmp_path, art_path) != 0)
				unlink(tmp_path);
		}
	}
	free(buf);
}

// ============================================================================
// Subscription Management
// ============================================================================

int Podcast_getSubscriptionCount(void) {
	return subscription_count;
}

PodcastFeed* Podcast_getSubscriptions(int* count) {
	if (count)
		*count = subscription_count;
	return subscriptions;
}

PodcastFeed* Podcast_getSubscription(int index) {
	if (index < 0 || index >= subscription_count)
		return NULL;
	return &subscriptions[index];
}

// Largest accepted feed. Big back catalogues run to several MB; one over this
// is refused whole, never cut (a cut feed parses up to the cut and the older
// episodes would vanish from the saved list).
#define PODCAST_FEED_MAX_SIZE (16 * 1024 * 1024)

// Fetches a whole feed into a new buffer (caller frees). Returns its length,
// or -1 on a network error, -2 when over PODCAST_FEED_MAX_SIZE, -3 when the
// body is cut off (no closing root tag).
static int fetch_feed(const char* feed_url, uint8_t** out) {
	int bytes = wget_fetch_alloc(feed_url, PODCAST_FEED_MAX_SIZE, out);
	if (bytes == -2)
		return -2;
	if (bytes <= 0)
		return -1;
	if (!podcast_rss_is_complete((const char*)*out, bytes)) {
		LOG_error("[Podcast] Feed cut off (%d bytes): %s\n", bytes, feed_url);
		free(*out);
		*out = NULL;
		return -3;
	}
	return bytes;
}

int Podcast_subscribe(const char* feed_url) {
	if (!feed_url)
		return -1;

	// Check if already subscribed
	if (Podcast_isSubscribed(feed_url)) {
		return 0; // Already subscribed, not an error
	}

	if (subscription_count >= PODCAST_MAX_SUBSCRIPTIONS) {
		snprintf(error_message, sizeof(error_message), "Limit of %d podcasts reached", PODCAST_MAX_SUBSCRIPTIONS);
		return -1;
	}

	// Fetch the feed
	uint8_t* buffer = NULL;
	int bytes = fetch_feed(feed_url, &buffer);
	if (bytes <= 0) {
		LOG_error("[Podcast] Failed to fetch feed: %s\n", feed_url);
		free(buffer);
		snprintf(error_message, sizeof(error_message),
				 bytes == -2 ? "Feed too large" : bytes == -3 ? "Feed download incomplete"
															  : "Failed to fetch feed");
		return -1;
	}

	// Allocate temporary episodes array (parse all episodes from feed)
	// Using 2000 as a reasonable max - most podcasts have far fewer
	int max_episodes = 2000;
	PodcastEpisode* temp_episodes = (PodcastEpisode*)malloc(max_episodes * sizeof(PodcastEpisode));
	if (!temp_episodes) {
		free(buffer);
		snprintf(error_message, sizeof(error_message), "Out of memory");
		return -1;
	}

	// Parse RSS into feed and episodes array
	PodcastFeed temp_feed;
	memset(&temp_feed, 0, sizeof(PodcastFeed));
	strncpy(temp_feed.feed_url, feed_url, PODCAST_MAX_URL - 1);

	int episode_count = 0;
	int result = podcast_rss_parse_with_episodes((const char*)buffer, bytes, &temp_feed,
												 temp_episodes, max_episodes, &episode_count);
	free(buffer);

	if (result != 0) {
		LOG_error("[Podcast] Failed to parse feed: %s\n", feed_url);
		free(temp_episodes);
		snprintf(error_message, sizeof(error_message), "Invalid RSS feed");
		return -1;
	}

	set_feed_id(&temp_feed);
	temp_feed.last_updated = (uint32_t)time(NULL);
	temp_feed.episode_count = episode_count;

	// Add to subscriptions
	pthread_mutex_lock(&subscriptions_mutex);
	int feed_index = subscription_count;
	memcpy(&subscriptions[feed_index], &temp_feed, sizeof(PodcastFeed));
	subscription_count++;
	pthread_mutex_unlock(&subscriptions_mutex);

	// Save episodes to disk
	if (episode_count > 0) {
		Podcast_saveEpisodes(feed_index, temp_episodes, episode_count);
	}
	free(temp_episodes);

	Podcast_saveSubscriptions();

	// Fetch artwork image now so thumbnails are available immediately
	download_feed_artwork(&subscriptions[feed_index]);

	return 0;
}

int Podcast_subscribeFromItunes(const char* itunes_id) {
	if (!itunes_id) {
		LOG_error("[Podcast] subscribeFromItunes: null itunes_id\n");
		return -1;
	}


	// Check if already subscribed by iTunes ID
	if (Podcast_isSubscribedByItunesId(itunes_id)) {
		return 0; // Already subscribed
	}

	char feed_url[PODCAST_MAX_URL];
	char artwork_url[PODCAST_MAX_URL] = {0};

	// Get both feed URL and artwork URL from iTunes lookup
	if (podcast_search_lookup_full(itunes_id, feed_url, sizeof(feed_url),
								   artwork_url, sizeof(artwork_url)) != 0) {
		LOG_error("[Podcast] subscribeFromItunes: lookup failed for itunes_id=%s\n", itunes_id);
		snprintf(error_message, sizeof(error_message), "Failed to lookup podcast");
		return -1;
	}


	int result = Podcast_subscribe(feed_url);

	if (result == 0) {
		// Locate the subscription BY feed_url and stamp it. Podcast_subscribe
		// returns 0 both when it appends and when the feed is already subscribed
		// (e.g. added earlier by URL, so the itunes_id guard above missed), so
		// subscriptions[count-1] may be an unrelated feed.
		PodcastFeed* feed = NULL;
		pthread_mutex_lock(&subscriptions_mutex);
		for (int i = 0; i < subscription_count; i++) {
			if (strcmp(subscriptions[i].feed_url, feed_url) == 0) {
				strncpy(subscriptions[i].itunes_id, itunes_id, sizeof(subscriptions[i].itunes_id) - 1);
				subscriptions[i].itunes_id[sizeof(subscriptions[i].itunes_id) - 1] = '\0';
				// Always prefer iTunes artwork (guaranteed 400x400) over RSS
				if (artwork_url[0]) {
					strncpy(subscriptions[i].artwork_url, artwork_url, sizeof(subscriptions[i].artwork_url) - 1);
					subscriptions[i].artwork_url[sizeof(subscriptions[i].artwork_url) - 1] = '\0';
				}
				feed = &subscriptions[i];
				break;
			}
		}
		pthread_mutex_unlock(&subscriptions_mutex);
		if (feed) {
			Podcast_saveSubscriptions(); // Save again with iTunes ID and artwork
			// Fetch artwork if RSS didn't have one but iTunes does
			download_feed_artwork(feed);
		}
	}
	return result;
}

// Delete the files of the feed's episodes only, then its folder once empty:
// two feeds whose titles sanitise alike share one folder.
static void remove_feed_downloads(const char* feed_id, const char* feed_title) {
	char episodes_path[512];
	get_episodes_file_path(feed_id, episodes_path, sizeof(episodes_path));
	pthread_mutex_lock(&episodes_file_mutex);
	JSON_Value* root = json_parse_file(episodes_path);
	pthread_mutex_unlock(&episodes_file_mutex);
	JSON_Array* arr = json_value_get_array(root);
	int count = arr ? (int)json_array_get_count(arr) : 0;
	for (int i = 0; i < count; i++) {
		JSON_Object* obj = json_array_get_object(arr, i);
		PodcastPathEpisode ep = {
			json_object_get_string(obj, "title"),
			json_object_get_string(obj, "guid"),
			json_object_get_string(obj, "url"),
			json_object_get_string(obj, "mime_type"),
			json_object_get_string(obj, "local_path"),
		};
		PodcastPath_removeEpisodeFiles(download_dir, feed_title, &ep);
	}
	json_value_free(root);

	char feed_download_dir[512];
	if (PodcastPath_feedDir(feed_download_dir, sizeof(feed_download_dir), download_dir, feed_title))
		rmdir(feed_download_dir);
}

// Call once the feed has left subscriptions[]: a refresh saves its episodes under
// episodes_file_mutex and only while the feed is still listed.
static void remove_feed_data(const char* feed_id) {
	char feed_dir[512];
	Podcast_getFeedDataPath(feed_id, feed_dir, sizeof(feed_dir));
	char path[768];
	pthread_mutex_lock(&episodes_file_mutex);
	get_episodes_file_path(feed_id, path, sizeof(path));
	unlink(path);
	snprintf(path, sizeof(path), "%s/artwork.jpg", feed_dir);
	unlink(path);
	rmdir(feed_dir);
	pthread_mutex_unlock(&episodes_file_mutex);
}

int Podcast_unsubscribe(int index) {
	if (index < 0 || index >= subscription_count)
		return -1;

	const char* feed_url = subscriptions[index].feed_url;

	// Reload and publish this shared list under the same lock as the owner.
	int continue_lock = lock_continue_listening();
	if (continue_lock < 0)
		return -1;
	load_continue_listening();
	for (int i = continue_listening_count - 1; i >= 0; i--) {
		if (strcmp(continue_listening[i].feed_url, feed_url) == 0) {
			for (int j = i; j < continue_listening_count - 1; j++) {
				memcpy(&continue_listening[j], &continue_listening[j + 1], sizeof(ContinueListeningEntry));
			}
			continue_listening_count--;
		}
	}
	save_continue_listening();
	unlock_continue_listening(continue_lock);

	// Cancel/remove all download queue entries for this feed
	pthread_mutex_lock(&download_mutex);
	bool had_active_download = false;
	int write_idx = 0;
	for (int i = 0; i < download_queue_count; i++) {
		if (strcmp(download_queue[i].feed_url, feed_url) == 0) {
			if (download_queue[i].status == PODCAST_DOWNLOAD_DOWNLOADING) {
				had_active_download = true;
			}
			continue; // Skip (remove) this entry
		}
		if (write_idx != i) {
			memcpy(&download_queue[write_idx], &download_queue[i], sizeof(PodcastDownloadItem));
		}
		write_idx++;
	}
	download_queue_count = write_idx;
	if (had_active_download) {
		download_should_stop = true;
	}
	pthread_mutex_unlock(&download_mutex);
	Podcast_saveDownloadQueue();

	set_feed_id(&subscriptions[index]);
	char feed_id[sizeof(subscriptions[index].feed_id)];
	memcpy(feed_id, subscriptions[index].feed_id, sizeof(feed_id));
	remove_feed_downloads(subscriptions[index].feed_id, subscriptions[index].title);

	pthread_mutex_lock(&subscriptions_mutex);

	// Shift remaining subscriptions
	for (int i = index; i < subscription_count - 1; i++) {
		memcpy(&subscriptions[i], &subscriptions[i + 1], sizeof(PodcastFeed));
	}
	subscription_count--;

	// Keep the currently-playing feed pointer/index consistent with the shift,
	// or progress gets saved under the wrong feed (or a freed slot) on stop.
	if (current_feed_index == index) {
		// The playing feed itself was removed
		current_feed = NULL;
		current_feed_index = -1;
	} else if (current_feed_index > index) {
		current_feed_index--;
		current_feed = &subscriptions[current_feed_index];
	}

	pthread_mutex_unlock(&subscriptions_mutex);

	Podcast_saveSubscriptions();
	remove_feed_data(feed_id);
	return 0;
}

bool Podcast_isSubscribed(const char* feed_url) {
	if (!feed_url)
		return false;
	for (int i = 0; i < subscription_count; i++) {
		if (strcmp(subscriptions[i].feed_url, feed_url) == 0) {
			return true;
		}
	}
	return false;
}

bool Podcast_isSubscribedByItunesId(const char* itunes_id) {
	if (!itunes_id || !itunes_id[0])
		return false;
	for (int i = 0; i < subscription_count; i++) {
		if (subscriptions[i].itunes_id[0] && strcmp(subscriptions[i].itunes_id, itunes_id) == 0) {
			return true;
		}
	}
	return false;
}

int Podcast_refreshFeed(int index) {
	/* The playback owner persists progress independently. Refresh must merge
	 * the latest on-disk values instead of using this process's old cache. */
	load_progress_file();
	// Capture the feed's stable identity (feed_url) under the lock. During the
	// blocking fetch below, unsubscribe can compact subscriptions[], so we must
	// NOT keep a pointer or index into it — every write-back re-resolves by
	// feed_url. Otherwise another feed's metadata and episodes.json get
	// overwritten with this feed's data.
	char feed_url[PODCAST_MAX_URL];
	pthread_mutex_lock(&subscriptions_mutex);
	if (index < 0 || index >= subscription_count) {
		pthread_mutex_unlock(&subscriptions_mutex);
		return -1;
	}
	snprintf(feed_url, sizeof(feed_url), "%s", subscriptions[index].feed_url);
	pthread_mutex_unlock(&subscriptions_mutex);

	// A failed, oversized or cut-off fetch keeps the saved episode list as it is
	uint8_t* buffer = NULL;
	int bytes = fetch_feed(feed_url, &buffer);
	if (bytes <= 0) {
		free(buffer);
		return -1;
	}

	// Allocate temporary episodes array
	int max_episodes = 2000;
	PodcastEpisode* new_episodes = (PodcastEpisode*)malloc(max_episodes * sizeof(PodcastEpisode));
	if (!new_episodes) {
		free(buffer);
		return -1;
	}

	// Parse into temporary feed
	PodcastFeed temp_feed;
	memset(&temp_feed, 0, sizeof(temp_feed));
	strncpy(temp_feed.feed_url, feed_url, PODCAST_MAX_URL - 1);
	// feed_id is derived from feed_url, so it's stable regardless of array
	// position — use temp_feed's copy for all on-disk paths.
	set_feed_id(&temp_feed);

	int new_episode_count = 0;
	if (podcast_rss_parse_with_episodes((const char*)buffer, bytes, &temp_feed,
										new_episodes, max_episodes, &new_episode_count) == 0) {
		// Load existing episodes to preserve progress/downloaded status
		char episodes_path[512];
		get_episodes_file_path(temp_feed.feed_id, episodes_path, sizeof(episodes_path));

		pthread_mutex_lock(&episodes_file_mutex);
		JSON_Value* old_root = json_parse_file(episodes_path);
		if (old_root) {
			JSON_Array* old_arr = json_value_get_array(old_root);
			if (old_arr) {
				int old_count = json_array_get_count(old_arr);
				// Read once: a JSON lookup per pair of new and old episodes
				// adds up to millions on a long feed
				const char** old_guids = malloc((size_t)(old_count + 1) * sizeof(*old_guids));
				if (!old_guids) {
					json_value_free(old_root);
					pthread_mutex_unlock(&episodes_file_mutex);
					free(new_episodes);
					free(buffer);
					return -1;
				}
				for (int j = 0; j < old_count; j++)
					old_guids[j] = json_object_get_string(json_array_get_object(old_arr, j), "guid");
				// Preserve progress for matching episodes, detect new ones
				for (int i = 0; i < new_episode_count; i++) {
					bool found_in_old = false;
					for (int j = 0; j < old_count; j++) {
						if (old_guids[j] && strcmp(new_episodes[i].guid, old_guids[j]) == 0) {
							JSON_Object* old_ep = json_array_get_object(old_arr, j);
							new_episodes[i].progress_sec = (int)json_object_get_number(old_ep, "progress");
							new_episodes[i].downloaded = json_object_get_boolean(old_ep, "downloaded");
							const char* local = json_object_get_string(old_ep, "local_path");
							if (local)
								strncpy(new_episodes[i].local_path, local, PODCAST_MAX_URL - 1);
							new_episodes[i].is_new = (json_object_get_boolean(old_ep, "is_new") == 1);
							found_in_old = true;
							break;
						}
					}
					if (!found_in_old) {
						new_episodes[i].is_new = true; // Brand new episode
					}
				}
				free(old_guids);
			}
			json_value_free(old_root);
		}

		// Count brand-new episodes (reads only the local parse result)
		int nc = 0;
		for (int i = 0; i < new_episode_count; i++) {
			if (new_episodes[i].is_new)
				nc++;
		}

		// Re-resolve the subscription by feed_url under the lock and write the
		// metadata back into the CORRECT slot (its index may have changed).
		pthread_mutex_lock(&subscriptions_mutex);
		int cur = -1;
		for (int i = 0; i < subscription_count; i++) {
			if (strcmp(subscriptions[i].feed_url, feed_url) == 0) {
				cur = i;
				break;
			}
		}
		bool cache_hit = false;
		if (cur >= 0) {
			PodcastFeed* feed = &subscriptions[cur];
			strncpy(feed->title, temp_feed.title, PODCAST_MAX_TITLE - 1);
			strncpy(feed->author, temp_feed.author, PODCAST_MAX_AUTHOR - 1);
			strncpy(feed->description, temp_feed.description, PODCAST_MAX_DESCRIPTION - 1);
			// Only update artwork if we didn't have it from iTunes
			if (!feed->artwork_url[0] && temp_feed.artwork_url[0]) {
				strncpy(feed->artwork_url, temp_feed.artwork_url, PODCAST_MAX_URL - 1);
			}
			feed->episode_count = new_episode_count;
			feed->last_updated = (uint32_t)time(NULL);
			feed->new_episode_count = nc;
			cache_hit = (episode_cache_feed_index == cur);
		}
		pthread_mutex_unlock(&subscriptions_mutex);

		// Save keyed by feed_id (array-independent), then invalidate the
		// episode cache if this feed's page was loaded. The result for a feed
		// unsubscribed during the refresh is dropped, so the refresh does not
		// bring it back.
		if (cur >= 0)
			save_episodes_by_id(temp_feed.feed_id, new_episodes, new_episode_count);
		pthread_mutex_unlock(&episodes_file_mutex);
		if (cache_hit)
			Podcast_invalidateEpisodeCache();
	}

	free(new_episodes);
	free(buffer);
	return 0;
}

void Podcast_saveSubscriptions(void) {
	JSON_Value* root = json_value_init_array();
	JSON_Array* arr = json_value_get_array(root);

	pthread_mutex_lock(&subscriptions_mutex);
	for (int i = 0; i < subscription_count; i++) {
		PodcastFeed* feed = &subscriptions[i];

		// Generate feed_id if not set
		set_feed_id(feed);

		JSON_Value* feed_val = json_value_init_object();
		JSON_Object* feed_obj = json_value_get_object(feed_val);

		json_object_set_string(feed_obj, "feed_url", feed->feed_url);
		json_object_set_string(feed_obj, "feed_id", feed->feed_id);
		json_object_set_string(feed_obj, "itunes_id", feed->itunes_id);
		json_object_set_string(feed_obj, "title", feed->title);
		json_object_set_string(feed_obj, "author", feed->author);
		json_object_set_string(feed_obj, "description", feed->description);
		json_object_set_string(feed_obj, "artwork_url", feed->artwork_url);
		json_object_set_number(feed_obj, "last_updated", feed->last_updated);
		json_object_set_number(feed_obj, "episode_count", feed->episode_count);
		// Note: episodes are stored separately in <feed_id>/episodes.json;
		// the count of new ones is kept here so loading needs no episodes.json
		json_object_set_number(feed_obj, "new_episode_count", feed->new_episode_count);

		json_array_append_value(arr, feed_val);
	}
	pthread_mutex_unlock(&subscriptions_mutex);

	json_serialize_atomic(root, subscriptions_file);
	json_value_free(root);
}

void Podcast_loadSubscriptions(void) {
	JSON_Value* root = json_parse_file(subscriptions_file);
	if (!root)
		return;

	JSON_Array* arr = json_value_get_array(root);
	if (!arr) {
		json_value_free(root);
		return;
	}

	pthread_mutex_lock(&subscriptions_mutex);
	subscription_count = 0;

	int count = json_array_get_count(arr);
	for (int i = 0; i < count && subscription_count < PODCAST_MAX_SUBSCRIPTIONS; i++) {
		JSON_Object* feed_obj = json_array_get_object(arr, i);
		if (!feed_obj)
			continue;

		PodcastFeed* feed = &subscriptions[subscription_count];
		memset(feed, 0, sizeof(PodcastFeed));

		const char* str;
		str = json_object_get_string(feed_obj, "feed_url");
		if (str)
			strncpy(feed->feed_url, str, PODCAST_MAX_URL - 1);
		str = json_object_get_string(feed_obj, "feed_id");
		if (str)
			strncpy(feed->feed_id, str, sizeof(feed->feed_id) - 1);
		str = json_object_get_string(feed_obj, "itunes_id");
		if (str)
			strncpy(feed->itunes_id, str, sizeof(feed->itunes_id) - 1);
		str = json_object_get_string(feed_obj, "title");
		if (str)
			strncpy(feed->title, str, PODCAST_MAX_TITLE - 1);
		str = json_object_get_string(feed_obj, "author");
		if (str)
			strncpy(feed->author, str, PODCAST_MAX_AUTHOR - 1);
		str = json_object_get_string(feed_obj, "description");
		if (str)
			strncpy(feed->description, str, PODCAST_MAX_DESCRIPTION - 1);
		str = json_object_get_string(feed_obj, "artwork_url");
		if (str)
			strncpy(feed->artwork_url, str, PODCAST_MAX_URL - 1);

		feed->last_updated = (uint32_t)json_object_get_number(feed_obj, "last_updated");
		feed->episode_count = (int)json_object_get_number(feed_obj, "episode_count");
		// -1: saved before the count was kept here, counted from episodes.json below
		feed->new_episode_count = json_object_has_value_of_type(feed_obj, "new_episode_count", JSONNumber)
									  ? (int)json_object_get_number(feed_obj, "new_episode_count")
									  : -1;

		// Generate feed_id if not loaded (for backward compatibility)
		set_feed_id(feed);

		// Note: episodes are loaded on-demand via Podcast_getEpisode()

		subscription_count++;
	}
	pthread_mutex_unlock(&subscriptions_mutex);

	// Count new episodes from episodes.json for feeds saved without the count
	// (the next save keeps it in subscriptions.json)
	for (int i = 0; i < subscription_count; i++) {
		PodcastFeed* feed = &subscriptions[i];
		if (feed->new_episode_count >= 0)
			continue;
		feed->new_episode_count = 0;
		char episodes_path[512];
		get_episodes_file_path(feed->feed_id, episodes_path, sizeof(episodes_path));
		JSON_Value* ep_root = json_parse_file(episodes_path);
		if (ep_root) {
			JSON_Array* ep_arr = json_value_get_array(ep_root);
			if (ep_arr) {
				int ep_count = json_array_get_count(ep_arr);
				for (int j = 0; j < ep_count; j++) {
					JSON_Object* ep_obj = json_array_get_object(ep_arr, j);
					if (ep_obj && json_object_get_boolean(ep_obj, "is_new") == 1) {
						feed->new_episode_count++;
					}
				}
			}
			json_value_free(ep_root);
		}
	}

	json_value_free(root);
}

int Podcast_findFeedIndex(const char* feed_url) {
	if (!feed_url)
		return -1;
	for (int i = 0; i < subscription_count; i++) {
		if (strcmp(subscriptions[i].feed_url, feed_url) == 0) {
			return i;
		}
	}
	return -1;
}

// ============================================================================
// Background Feed Refresh
// ============================================================================

static void* refresh_thread_func(void* arg) {
	(void)arg;
	PWR_pinToCores(CPU_CORE_EFFICIENCY);

	if (refresh_feed_index >= 0) {
		// Refresh single feed
		Podcast_refreshFeed(refresh_feed_index);
	} else {
		// Refresh all feeds - snapshot count to avoid race with unsubscribe
		pthread_mutex_lock(&subscriptions_mutex);
		int count = subscription_count;
		pthread_mutex_unlock(&subscriptions_mutex);
		for (int i = 0; i < count && i < subscription_count; i++) {
			if (!refresh_running)
				break;
			Podcast_refreshFeed(i);
		}
	}

	refresh_completed = true;
	refresh_running = false;
	return NULL;
}

int Podcast_startRefreshAll(void) {
	if (refresh_running)
		return -1;
	if (subscription_count == 0)
		return -1;

	// Cooldown check: skip if all feeds were updated recently
	time_t now = time(NULL);
	bool any_stale = false;
	for (int i = 0; i < subscription_count; i++) {
		if ((now - (time_t)subscriptions[i].last_updated) > REFRESH_COOLDOWN_SEC) {
			any_stale = true;
			break;
		}
	}
	if (!any_stale)
		return 0; // All feeds are fresh

	refresh_feed_index = -1;
	refresh_completed = false;
	refresh_running = true;

	if (pthread_create(&refresh_thread, NULL, refresh_thread_func, NULL) != 0) {
		refresh_running = false;
		return -1;
	}
	pthread_detach(refresh_thread);
	return 0;
}

int Podcast_startRefreshFeed(int index) {
	if (refresh_running)
		return -1;
	if (index < 0 || index >= subscription_count)
		return -1;

	refresh_feed_index = index;
	refresh_completed = false;
	refresh_running = true;

	if (pthread_create(&refresh_thread, NULL, refresh_thread_func, NULL) != 0) {
		refresh_running = false;
		return -1;
	}
	pthread_detach(refresh_thread);
	return 0;
}

bool Podcast_isRefreshing(void) {
	return refresh_running;
}

bool Podcast_checkRefreshCompleted(void) {
	if (refresh_completed) {
		refresh_completed = false;
		return true;
	}
	return false;
}
