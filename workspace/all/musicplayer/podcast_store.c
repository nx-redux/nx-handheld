// Episode storage: feed ids and paths, the episodes.json of each feed and the
// in-memory page of episodes the pages and the player read from it.
#include "podcast_internal.h"
#include "podcast_path.h"
#include "../common/utils.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// Base data directory for podcast data
char podcast_data_dir[512] = "";
// Where episodes are downloaded
char download_dir[512] = "";

// Episode cache - only load PODCAST_EPISODE_PAGE_SIZE episodes at a time
static PodcastEpisode episode_cache[PODCAST_EPISODE_PAGE_SIZE];
int episode_cache_feed_index = -1;
static int episode_cache_offset = 0;
static int episode_cache_count = 0;
static pthread_mutex_t episode_cache_mutex = PTHREAD_MUTEX_INITIALIZER;
// Taken around every write of an episodes.json (feed refresh, recording a
// finished download, clearing a new flag, subscribing) so no read-modify-write
// drops another's change. Taken before episode_cache_mutex, never after.
pthread_mutex_t episodes_file_mutex = PTHREAD_MUTEX_INITIALIZER;
// Parsed episodes.json of the feed being browsed, so paging through it does
// not parse the whole file again for every page (guarded by
// episode_cache_mutex; re-read when the file changes on disk)
static JSON_Value* episodes_doc = NULL;
static char episodes_doc_path[512];
static struct stat episodes_doc_stat;

// ============================================================================
// Feed ID and Path Helpers
// ============================================================================

// Set feed_id: use itunes_id if available, otherwise generate hash from URL
void set_feed_id(PodcastFeed* feed) {
	if (!feed || feed->feed_id[0])
		return; // Already set

	// Prefer iTunes ID (stable, readable)
	if (feed->itunes_id[0]) {
		strncpy(feed->feed_id, feed->itunes_id, sizeof(feed->feed_id) - 1);
		feed->feed_id[sizeof(feed->feed_id) - 1] = '\0';
		return;
	}

	// Fallback: generate hash from feed URL
	if (!feed->feed_url[0])
		return;

	unsigned long hash1 = 5381;
	unsigned long hash2 = 0;
	const char* p = feed->feed_url;
	while (*p) {
		hash1 = ((hash1 << 5) + hash1) + (unsigned char)*p;
		hash2 = hash2 * 31 + (unsigned char)*p;
		p++;
	}
	snprintf(feed->feed_id, sizeof(feed->feed_id), "%08lx%08lx", hash1 & 0xFFFFFFFF, hash2 & 0xFFFFFFFF);
}

// Get path to feed's data directory
void Podcast_getFeedDataPath(const char* feed_id, char* path, int path_size) {
	if (!feed_id || !path || path_size <= 0)
		return;
	snprintf(path, path_size, "%s/%s", podcast_data_dir, feed_id);
}

// Helper: find feed index from feed pointer
int get_feed_index(PodcastFeed* feed) {
	if (!feed)
		return -1;
	for (int i = 0; i < subscription_count; i++) {
		if (&subscriptions[i] == feed) {
			return i;
		}
	}
	return -1;
}

// Get path to feed's episodes JSON file
void get_episodes_file_path(const char* feed_id, char* path, int path_size) {
	if (!feed_id || !path || path_size <= 0)
		return;
	snprintf(path, path_size, "%s/%s/episodes.json", podcast_data_dir, feed_id);
}

// The one place an episode's file is located: the path saved when its
// download finished, else the name derived from its record (see
// PodcastPath_resolve). When no file exists, out is where a download goes.
bool episode_path(const PodcastFeed* feed, const PodcastEpisode* ep, char* out, size_t size) {
	PodcastPathEpisode path_ep = {ep->title, ep->guid, ep->url, ep->mime_type, ep->local_path};
	return PodcastPath_resolve(out, size, download_dir, feed->title, &path_ep);
}

// ============================================================================
// Episode Storage (JSON on disk)
// ============================================================================

// Serialize JSON atomically: write to <path>.tmp then rename() over <path>.
// rename() is atomic within a filesystem, so a concurrent reader (e.g. the UI
// thread paging episodes while the refresh thread rewrites the same file) never
// sees a half-written file, and a power loss mid-write can't truncate the
// existing one. Returns JSONSuccess on success.
int json_serialize_atomic(const JSON_Value* root, const char* path) {
	char tmp[600];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	int rc = json_serialize_to_file_pretty(root, tmp);
	if (rc != JSONSuccess) {
		unlink(tmp);
		return rc;
	}
	// rename() alone can reach the card before the data does
	int fd = open(tmp, O_RDONLY);
	bool synced = fd >= 0 && fsync(fd) == 0;
	if (fd >= 0)
		close(fd);
	if (!synced || rename(tmp, path) != 0) {
		unlink(tmp);
		return JSONFailure;
	}
	return JSONSuccess;
}

// Serialize episodes to the feed's on-disk file, keyed by feed_id. Touches no
// array state, so it is safe to call while the subscriptions array may be
// shifting (the background refresh path relies on this).
int save_episodes_by_id(const char* feed_id, PodcastEpisode* episodes, int count) {
	if (!feed_id || !feed_id[0] || !episodes || count < 0)
		return -1;

	// Create feed directory
	char feed_dir[512];
	Podcast_getFeedDataPath(feed_id, feed_dir, sizeof(feed_dir));
	mkdir_p(feed_dir);

	// Build episodes JSON
	JSON_Value* root = json_value_init_array();
	JSON_Array* arr = json_value_get_array(root);

	for (int i = 0; i < count; i++) {
		PodcastEpisode* ep = &episodes[i];
		JSON_Value* ep_val = json_value_init_object();
		JSON_Object* ep_obj = json_value_get_object(ep_val);

		json_object_set_string(ep_obj, "guid", ep->guid);
		json_object_set_string(ep_obj, "title", ep->title);
		json_object_set_string(ep_obj, "url", ep->url);
		if (ep->mime_type[0])
			json_object_set_string(ep_obj, "mime_type", ep->mime_type);
		json_object_set_string(ep_obj, "description", ep->description);
		json_object_set_number(ep_obj, "duration", ep->duration_sec);
		json_object_set_number(ep_obj, "pub_date", ep->pub_date);
		json_object_set_number(ep_obj, "progress", ep->progress_sec);
		json_object_set_boolean(ep_obj, "downloaded", ep->downloaded);
		if (ep->local_path[0]) {
			json_object_set_string(ep_obj, "local_path", ep->local_path);
		}
		json_object_set_boolean(ep_obj, "is_new", ep->is_new);

		json_array_append_value(arr, ep_val);
	}

	// Save to file
	char episodes_path[512];
	get_episodes_file_path(feed_id, episodes_path, sizeof(episodes_path));
	int result = json_serialize_atomic(root, episodes_path);
	json_value_free(root);

	if (result == JSONSuccess)
		return 0;

	LOG_error("[Podcast] Failed to save episodes to %s\n", episodes_path);
	return -1;
}

int Podcast_saveEpisodes(int feed_index, PodcastEpisode* episodes, int count) {
	if (feed_index < 0 || feed_index >= subscription_count || !episodes || count < 0) {
		return -1;
	}

	PodcastFeed* feed = &subscriptions[feed_index];
	set_feed_id(feed);
	pthread_mutex_lock(&episodes_file_mutex);
	int result = save_episodes_by_id(feed->feed_id, episodes, count);
	pthread_mutex_unlock(&episodes_file_mutex);
	if (result != 0)
		return -1;

	feed->episode_count = count;
	return 0;
}

// Save where a finished download was written in its episode record, so the
// file is still found after a refresh renames the feed or the episode.
void store_episode_file(const char* feed_url, const char* guid, const char* path) {
	char feed_id[sizeof(subscriptions[0].feed_id)] = "";
	pthread_mutex_lock(&subscriptions_mutex);
	for (int i = 0; i < subscription_count; i++) {
		if (strcmp(subscriptions[i].feed_url, feed_url) == 0) {
			set_feed_id(&subscriptions[i]);
			snprintf(feed_id, sizeof(feed_id), "%s", subscriptions[i].feed_id);
			break;
		}
	}
	pthread_mutex_unlock(&subscriptions_mutex);
	if (!feed_id[0])
		return;

	char episodes_path[512];
	get_episodes_file_path(feed_id, episodes_path, sizeof(episodes_path));
	pthread_mutex_lock(&episodes_file_mutex);
	JSON_Value* root = json_parse_file(episodes_path);
	JSON_Array* arr = json_value_get_array(root);
	int count = arr ? (int)json_array_get_count(arr) : 0;
	for (int i = 0; i < count; i++) {
		JSON_Object* ep_obj = json_array_get_object(arr, i);
		const char* ep_guid = json_object_get_string(ep_obj, "guid");
		if (ep_guid && strcmp(ep_guid, guid) == 0) {
			json_object_set_string(ep_obj, "local_path", path);
			json_serialize_atomic(root, episodes_path);
			break;
		}
	}
	pthread_mutex_unlock(&episodes_file_mutex);
	json_value_free(root);
	Podcast_invalidateEpisodeCache();
}

static void episodes_doc_free(void) {
	if (episodes_doc)
		json_value_free(episodes_doc);
	episodes_doc = NULL;
	episodes_doc_path[0] = '\0';
}

// The parsed episodes.json at path: the kept one while the file is unchanged.
// Call with episode_cache_mutex held.
static JSON_Value* episodes_doc_get(const char* path) {
	struct stat st;
	if (stat(path, &st) != 0) {
		episodes_doc_free();
		return NULL;
	}
	if (episodes_doc && strcmp(episodes_doc_path, path) == 0 && st.st_size == episodes_doc_stat.st_size &&
		st.st_mtim.tv_sec == episodes_doc_stat.st_mtim.tv_sec &&
		st.st_mtim.tv_nsec == episodes_doc_stat.st_mtim.tv_nsec && st.st_ino == episodes_doc_stat.st_ino)
		return episodes_doc;
	episodes_doc_free();
	episodes_doc = json_parse_file(path);
	if (episodes_doc) {
		snprintf(episodes_doc_path, sizeof(episodes_doc_path), "%s", path);
		episodes_doc_stat = st;
	}
	return episodes_doc;
}

// Load a page of episodes from JSON file into cache
int Podcast_loadEpisodePage(int feed_index, int offset) {
	if (feed_index < 0 || feed_index >= subscription_count || offset < 0) {
		return 0;
	}

	PodcastFeed* feed = &subscriptions[feed_index];

	set_feed_id(feed);

	char episodes_path[512];
	get_episodes_file_path(feed->feed_id, episodes_path, sizeof(episodes_path));

	pthread_mutex_lock(&episode_cache_mutex);
	JSON_Value* root = episodes_doc_get(episodes_path);
	if (!root) {
		pthread_mutex_unlock(&episode_cache_mutex);
		LOG_error("[Podcast] Failed to load episodes from %s\n", episodes_path);
		return 0;
	}

	JSON_Array* arr = json_value_get_array(root);
	if (!arr) {
		pthread_mutex_unlock(&episode_cache_mutex);
		return 0;
	}

	int total = json_array_get_count(arr);
	feed->episode_count = total; // Update total count

	episode_cache_feed_index = feed_index;
	episode_cache_offset = offset;
	episode_cache_count = 0;

	for (int i = offset; i < total && episode_cache_count < PODCAST_EPISODE_PAGE_SIZE; i++) {
		JSON_Object* ep_obj = json_array_get_object(arr, i);
		if (!ep_obj)
			continue;

		PodcastEpisode* ep = &episode_cache[episode_cache_count];
		memset(ep, 0, sizeof(PodcastEpisode));

		const char* str;
		str = json_object_get_string(ep_obj, "guid");
		if (str)
			strncpy(ep->guid, str, PODCAST_MAX_GUID - 1);
		str = json_object_get_string(ep_obj, "title");
		if (str)
			strncpy(ep->title, str, PODCAST_MAX_TITLE - 1);
		str = json_object_get_string(ep_obj, "url");
		if (str)
			strncpy(ep->url, str, PODCAST_MAX_URL - 1);
		str = json_object_get_string(ep_obj, "description");
		if (str)
			strncpy(ep->description, str, PODCAST_MAX_DESCRIPTION - 1);
		str = json_object_get_string(ep_obj, "local_path");
		if (str)
			strncpy(ep->local_path, str, PODCAST_MAX_URL - 1);
		str = json_object_get_string(ep_obj, "mime_type");
		if (str)
			snprintf(ep->mime_type, sizeof(ep->mime_type), "%s", str);

		ep->duration_sec = (int)json_object_get_number(ep_obj, "duration");
		ep->pub_date = (uint32_t)json_object_get_number(ep_obj, "pub_date");
		ep->progress_sec = (int)json_object_get_number(ep_obj, "progress");
		ep->downloaded = json_object_get_boolean(ep_obj, "downloaded");
		ep->is_new = (json_object_get_boolean(ep_obj, "is_new") == 1);

		// Cross-reference with progress.json (more recent than episodes.json)
		int cached_progress = Podcast_getProgress(feed->feed_url, ep->guid);
		if (cached_progress != 0) {
			ep->progress_sec = cached_progress;
		}

		episode_cache_count++;
	}

	int loaded = episode_cache_count;
	pthread_mutex_unlock(&episode_cache_mutex);

	return loaded;
}

// Get episode by index (loads from cache, auto-loads page if needed).
// Copies into *out: the cache can be rebuilt at any moment (page reload,
// background feed refresh), so no pointer into it ever leaves this file.
bool Podcast_getEpisode(int feed_index, int episode_index, PodcastEpisode* out) {
	if (!out || feed_index < 0 || feed_index >= subscription_count || episode_index < 0) {
		return false;
	}

	PodcastFeed* feed = &subscriptions[feed_index];
	if (episode_index >= feed->episode_count) {
		return false;
	}

	pthread_mutex_lock(&episode_cache_mutex);

	// Check if we need to load a different page
	if (episode_cache_feed_index != feed_index ||
		episode_index < episode_cache_offset ||
		episode_index >= episode_cache_offset + episode_cache_count) {
		pthread_mutex_unlock(&episode_cache_mutex);

		// Calculate page offset (align to page boundaries for better caching)
		int page_offset = (episode_index / PODCAST_EPISODE_PAGE_SIZE) * PODCAST_EPISODE_PAGE_SIZE;
		Podcast_loadEpisodePage(feed_index, page_offset);

		pthread_mutex_lock(&episode_cache_mutex);
	}

	// Copy from cache
	int cache_index = episode_index - episode_cache_offset;
	bool found = false;
	if (episode_cache_feed_index == feed_index &&
		cache_index >= 0 && cache_index < episode_cache_count) {
		*out = episode_cache[cache_index];
		found = true;
	}

	pthread_mutex_unlock(&episode_cache_mutex);
	return found;
}

// Update the resident cache copy of an episode's progress (callers persist
// separately via Podcast_saveProgress/Podcast_markAsPlayed)
void Podcast_setEpisodeProgress(int feed_index, int episode_index, int progress_sec) {
	pthread_mutex_lock(&episode_cache_mutex);
	int cache_index = episode_index - episode_cache_offset;
	if (episode_cache_feed_index == feed_index &&
		cache_index >= 0 && cache_index < episode_cache_count) {
		episode_cache[cache_index].progress_sec = progress_sec;
	}
	pthread_mutex_unlock(&episode_cache_mutex);
}

void Podcast_invalidateEpisodeCache(void) {
	pthread_mutex_lock(&episode_cache_mutex);
	episode_cache_feed_index = -1;
	episode_cache_offset = 0;
	episode_cache_count = 0;
	episodes_doc_free();
	pthread_mutex_unlock(&episode_cache_mutex);
}

bool Podcast_episodeFileExists(PodcastFeed* feed, int episode_index) {
	int feed_idx = get_feed_index(feed);
	PodcastEpisode ep;
	if (feed_idx < 0 || episode_index < 0 || !Podcast_getEpisode(feed_idx, episode_index, &ep))
		return false;
	char path[PODCAST_MAX_URL];
	return episode_path(feed, &ep, path, sizeof(path)) && access(path, F_OK) == 0;
}

void Podcast_clearNewFlag(int feed_index, int episode_index) {
	if (feed_index < 0 || feed_index >= subscription_count)
		return;

	PodcastEpisode ep;
	if (!Podcast_getEpisode(feed_index, episode_index, &ep) || !ep.is_new)
		return;

	char guid_copy[PODCAST_MAX_GUID];
	strncpy(guid_copy, ep.guid, PODCAST_MAX_GUID - 1);
	guid_copy[PODCAST_MAX_GUID - 1] = '\0';

	// Update in-memory cache under lock (if that episode is still resident)
	pthread_mutex_lock(&episode_cache_mutex);
	int cache_index = episode_index - episode_cache_offset;
	if (episode_cache_feed_index == feed_index &&
		cache_index >= 0 && cache_index < episode_cache_count) {
		episode_cache[cache_index].is_new = false;
	}
	pthread_mutex_unlock(&episode_cache_mutex);

	PodcastFeed* feed = &subscriptions[feed_index];
	if (feed->new_episode_count > 0) {
		feed->new_episode_count--;
	}

	// Update the on-disk episodes.json (through the kept parse of it)
	set_feed_id(feed);
	char episodes_path[512];
	get_episodes_file_path(feed->feed_id, episodes_path, sizeof(episodes_path));

	pthread_mutex_lock(&episodes_file_mutex);
	pthread_mutex_lock(&episode_cache_mutex);
	JSON_Value* root = episodes_doc_get(episodes_path);
	JSON_Array* arr = root ? json_value_get_array(root) : NULL;
	if (arr) {
		int total = json_array_get_count(arr);
		for (int i = 0; i < total; i++) {
			JSON_Object* obj = json_array_get_object(arr, i);
			const char* guid = json_object_get_string(obj, "guid");
			if (guid && strcmp(guid, guid_copy) == 0) {
				json_object_set_boolean(obj, "is_new", false);
				break;
			}
		}
		// the kept parse now matches the file written
		if (json_serialize_atomic(root, episodes_path) != JSONSuccess || stat(episodes_path, &episodes_doc_stat) != 0)
			episodes_doc_free();
	}
	pthread_mutex_unlock(&episode_cache_mutex);
	pthread_mutex_unlock(&episodes_file_mutex);

	// the count of new episodes is kept in subscriptions.json
	Podcast_saveSubscriptions();
}
