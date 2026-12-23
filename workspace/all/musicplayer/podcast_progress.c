// Listening progress (progress.json) and the Continue Listening list
// (continue_listening.json, shared by the UI and the playback owner).
#include "podcast_internal.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

char progress_file[512] = "";
char continue_listening_file[512] = "";

// Progress tracking - simple in-memory cache (will be persisted to JSON)
#define MAX_PROGRESS_ENTRIES 500
typedef struct {
	char feed_url[PODCAST_MAX_URL];
	char episode_guid[PODCAST_MAX_GUID];
	int position_sec;
} ProgressEntry;
static ProgressEntry progress_entries[MAX_PROGRESS_ENTRIES];
static int progress_entry_count = 0;
// progress_entries is re-read by the feed refresh thread while the UI reads it
static pthread_mutex_t progress_mutex = PTHREAD_MUTEX_INITIALIZER;

// Continue Listening
ContinueListeningEntry continue_listening[PODCAST_MAX_CONTINUE_LISTENING] = {0};
int continue_listening_count = 0;

int lock_continue_listening(void) {
	char lock_path[sizeof(continue_listening_file) + 6];
	snprintf(lock_path, sizeof(lock_path), "%s.lock", continue_listening_file);
	int fd = open(lock_path, O_CREAT | O_RDWR, 420);
	if (fd < 0)
		return -1;
	struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET};
	if (fcntl(fd, F_SETLKW, &lock) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

void unlock_continue_listening(int fd) {
	struct flock lock = {.l_type = F_UNLCK, .l_whence = SEEK_SET};
	(void)fcntl(fd, F_SETLK, &lock);
	close(fd);
}

void load_progress_file(void) {
	JSON_Value* root = json_parse_file(progress_file);
	pthread_mutex_lock(&progress_mutex);
	progress_entry_count = 0;
	if (!root) {
		pthread_mutex_unlock(&progress_mutex);
		return;
	}
	JSON_Array* arr = json_value_get_array(root);
	if (arr) {
		int count = json_array_get_count(arr);
		for (int i = 0; i < count && progress_entry_count < MAX_PROGRESS_ENTRIES; i++) {
			JSON_Object* obj = json_array_get_object(arr, i);
			if (!obj)
				continue;
			const char* feed = json_object_get_string(obj, "feed_url");
			const char* guid = json_object_get_string(obj, "guid");
			if (!feed || !guid)
				continue;
			strncpy(progress_entries[progress_entry_count].feed_url, feed, PODCAST_MAX_URL - 1);
			strncpy(progress_entries[progress_entry_count].episode_guid, guid, PODCAST_MAX_GUID - 1);
			progress_entries[progress_entry_count].position_sec = (int)json_object_get_number(obj, "position");
			progress_entry_count++;
		}
	}
	pthread_mutex_unlock(&progress_mutex);
	json_value_free(root);
}

void Podcast_reloadProgress(void) {
	load_progress_file();
	Podcast_invalidateEpisodeCache();
}

// ============================================================================
// Progress Tracking
// ============================================================================

void Podcast_saveProgress(const char* feed_url, const char* episode_guid, int position_sec) {
	if (!feed_url || !episode_guid)
		return;

	pthread_mutex_lock(&progress_mutex);
	// Find existing entry or add new one
	for (int i = 0; i < progress_entry_count; i++) {
		if (strcmp(progress_entries[i].feed_url, feed_url) == 0 &&
			strcmp(progress_entries[i].episode_guid, episode_guid) == 0) {
			progress_entries[i].position_sec = position_sec;
			pthread_mutex_unlock(&progress_mutex);
			return;
		}
	}

	// Add new entry. If the table is full, evict the oldest (FIFO) rather than
	// silently dropping new progress — it's a rolling window, not a hard cap.
	if (progress_entry_count >= MAX_PROGRESS_ENTRIES) {
		memmove(&progress_entries[0], &progress_entries[1],
				sizeof(progress_entries[0]) * (MAX_PROGRESS_ENTRIES - 1));
		progress_entry_count = MAX_PROGRESS_ENTRIES - 1;
	}
	strncpy(progress_entries[progress_entry_count].feed_url, feed_url, PODCAST_MAX_URL - 1);
	strncpy(progress_entries[progress_entry_count].episode_guid, episode_guid, PODCAST_MAX_GUID - 1);
	progress_entries[progress_entry_count].position_sec = position_sec;
	progress_entry_count++;
	pthread_mutex_unlock(&progress_mutex);
}

int Podcast_getProgress(const char* feed_url, const char* episode_guid) {
	if (!feed_url || !episode_guid)
		return 0;

	int position = 0;
	pthread_mutex_lock(&progress_mutex);
	for (int i = 0; i < progress_entry_count; i++) {
		if (strcmp(progress_entries[i].feed_url, feed_url) == 0 &&
			strcmp(progress_entries[i].episode_guid, episode_guid) == 0) {
			position = progress_entries[i].position_sec;
			break;
		}
	}
	pthread_mutex_unlock(&progress_mutex);
	return position;
}

void Podcast_markAsPlayed(const char* feed_url, const char* episode_guid) {
	// Mark as played by setting progress to -1 (special value)
	Podcast_saveProgress(feed_url, episode_guid, -1);
}

void Podcast_flushProgress(void) {
	JSON_Value* root = json_value_init_array();
	JSON_Array* arr = json_value_get_array(root);
	pthread_mutex_lock(&progress_mutex);
	for (int i = 0; i < progress_entry_count; i++) {
		JSON_Value* item = json_value_init_object();
		JSON_Object* obj = json_value_get_object(item);
		json_object_set_string(obj, "feed_url", progress_entries[i].feed_url);
		json_object_set_string(obj, "guid", progress_entries[i].episode_guid);
		json_object_set_number(obj, "position", progress_entries[i].position_sec);
		json_array_append_value(arr, item);
	}
	pthread_mutex_unlock(&progress_mutex);
	json_serialize_atomic(root, progress_file);
	json_value_free(root);
}

// ============================================================================
// Continue Listening
// ============================================================================

int Podcast_getContinueListeningCount(void) {
	return continue_listening_count;
}

ContinueListeningEntry* Podcast_getContinueListening(int index) {
	if (index < 0 || index >= continue_listening_count)
		return NULL;
	return &continue_listening[index];
}

void Podcast_updateContinueListening(const char* feed_url, const char* feed_id,
									 const char* episode_guid, const char* episode_title,
									 const char* feed_title, const char* artwork_url) {
	if (!feed_url || !episode_guid)
		return;
	int lock_fd = lock_continue_listening();
	if (lock_fd < 0)
		return;
	load_continue_listening();

	// Check if this entry already exists
	for (int i = 0; i < continue_listening_count; i++) {
		if (strcmp(continue_listening[i].feed_url, feed_url) == 0 &&
			strcmp(continue_listening[i].episode_guid, episode_guid) == 0) {
			// Already exists — move to index 0 if not already there
			if (i > 0) {
				ContinueListeningEntry tmp;
				memcpy(&tmp, &continue_listening[i], sizeof(ContinueListeningEntry));
				for (int j = i; j > 0; j--) {
					memcpy(&continue_listening[j], &continue_listening[j - 1], sizeof(ContinueListeningEntry));
				}
				memcpy(&continue_listening[0], &tmp, sizeof(ContinueListeningEntry));
			}
			save_continue_listening();
			unlock_continue_listening(lock_fd);
			return;
		}
	}

	// New entry — shift existing entries down, insert at 0
	if (continue_listening_count < PODCAST_MAX_CONTINUE_LISTENING) {
		continue_listening_count++;
	}
	for (int j = continue_listening_count - 1; j > 0; j--) {
		memcpy(&continue_listening[j], &continue_listening[j - 1], sizeof(ContinueListeningEntry));
	}

	// Fill in index 0
	ContinueListeningEntry* entry = &continue_listening[0];
	memset(entry, 0, sizeof(ContinueListeningEntry));
	if (feed_url)
		strncpy(entry->feed_url, feed_url, PODCAST_MAX_URL - 1);
	if (feed_id)
		strncpy(entry->feed_id, feed_id, sizeof(entry->feed_id) - 1);
	if (episode_guid)
		strncpy(entry->episode_guid, episode_guid, PODCAST_MAX_GUID - 1);
	if (episode_title)
		strncpy(entry->episode_title, episode_title, PODCAST_MAX_TITLE - 1);
	if (feed_title)
		strncpy(entry->feed_title, feed_title, PODCAST_MAX_TITLE - 1);
	if (artwork_url)
		strncpy(entry->artwork_url, artwork_url, PODCAST_MAX_URL - 1);

	save_continue_listening();
	unlock_continue_listening(lock_fd);
}

void Podcast_removeContinueListening(const char* feed_url, const char* episode_guid) {
	if (!feed_url || !episode_guid)
		return;
	int lock_fd = lock_continue_listening();
	if (lock_fd < 0)
		return;
	load_continue_listening();

	for (int i = 0; i < continue_listening_count; i++) {
		if (strcmp(continue_listening[i].feed_url, feed_url) == 0 &&
			strcmp(continue_listening[i].episode_guid, episode_guid) == 0) {
			for (int j = i; j < continue_listening_count - 1; j++) {
				memcpy(&continue_listening[j], &continue_listening[j + 1], sizeof(ContinueListeningEntry));
			}
			continue_listening_count--;
			save_continue_listening();
			unlock_continue_listening(lock_fd);
			return;
		}
	}
	unlock_continue_listening(lock_fd);
}

void Podcast_reloadContinueListening(void) {
	load_continue_listening();
}

void save_continue_listening(void) {
	JSON_Value* root = json_value_init_array();
	JSON_Array* arr = json_value_get_array(root);

	for (int i = 0; i < continue_listening_count; i++) {
		ContinueListeningEntry* e = &continue_listening[i];
		JSON_Value* val = json_value_init_object();
		JSON_Object* obj = json_value_get_object(val);

		json_object_set_string(obj, "feed_url", e->feed_url);
		json_object_set_string(obj, "feed_id", e->feed_id);
		json_object_set_string(obj, "episode_guid", e->episode_guid);
		json_object_set_string(obj, "episode_title", e->episode_title);
		json_object_set_string(obj, "feed_title", e->feed_title);
		json_object_set_string(obj, "artwork_url", e->artwork_url);

		json_array_append_value(arr, val);
	}

	json_serialize_atomic(root, continue_listening_file);
	json_value_free(root);
}

void load_continue_listening(void) {
	continue_listening_count = 0;

	JSON_Value* root = json_parse_file(continue_listening_file);
	if (!root)
		return;

	JSON_Array* arr = json_value_get_array(root);
	if (!arr) {
		json_value_free(root);
		return;
	}

	int count = json_array_get_count(arr);
	for (int i = 0; i < count && continue_listening_count < PODCAST_MAX_CONTINUE_LISTENING; i++) {
		JSON_Object* obj = json_array_get_object(arr, i);
		if (!obj)
			continue;

		ContinueListeningEntry* e = &continue_listening[continue_listening_count];
		memset(e, 0, sizeof(ContinueListeningEntry));

		const char* s;
		if ((s = json_object_get_string(obj, "feed_url")))
			strncpy(e->feed_url, s, PODCAST_MAX_URL - 1);
		if ((s = json_object_get_string(obj, "feed_id")))
			strncpy(e->feed_id, s, sizeof(e->feed_id) - 1);
		if ((s = json_object_get_string(obj, "episode_guid")))
			strncpy(e->episode_guid, s, PODCAST_MAX_GUID - 1);
		if ((s = json_object_get_string(obj, "episode_title")))
			strncpy(e->episode_title, s, PODCAST_MAX_TITLE - 1);
		if ((s = json_object_get_string(obj, "feed_title")))
			strncpy(e->feed_title, s, PODCAST_MAX_TITLE - 1);
		if ((s = json_object_get_string(obj, "artwork_url")))
			strncpy(e->artwork_url, s, PODCAST_MAX_URL - 1);

		continue_listening_count++;
	}

	json_value_free(root);
}

void validate_continue_listening(void) {
	int count_before = continue_listening_count;
	for (int i = continue_listening_count - 1; i >= 0; i--) {
		ContinueListeningEntry* e = &continue_listening[i];

		// Check feed still exists (not unsubscribed)
		int feed_idx = Podcast_findFeedIndex(e->feed_url);
		if (feed_idx < 0) {
			// Feed no longer subscribed — remove
			for (int j = i; j < continue_listening_count - 1; j++) {
				memcpy(&continue_listening[j], &continue_listening[j + 1], sizeof(ContinueListeningEntry));
			}
			continue_listening_count--;
			continue;
		}

		// Check progress — remove if not in progress or completed
		int progress = Podcast_getProgress(e->feed_url, e->episode_guid);
		if (progress <= 0 || progress == -1) {
			for (int j = i; j < continue_listening_count - 1; j++) {
				memcpy(&continue_listening[j], &continue_listening[j + 1], sizeof(ContinueListeningEntry));
			}
			continue_listening_count--;
			continue;
		}

		// Check audio file exists
		PodcastFeed* feed = &subscriptions[feed_idx];
		bool file_found = false;
		for (int ei = 0; ei < feed->episode_count; ei++) {
			PodcastEpisode ep;
			if (Podcast_getEpisode(feed_idx, ei, &ep) && strcmp(ep.guid, e->episode_guid) == 0) {
				if (Podcast_episodeFileExists(feed, ei)) {
					file_found = true;
				}
				break;
			}
		}
		if (!file_found) {
			for (int j = i; j < continue_listening_count - 1; j++) {
				memcpy(&continue_listening[j], &continue_listening[j + 1], sizeof(ContinueListeningEntry));
			}
			continue_listening_count--;
			continue;
		}
	}

	if (continue_listening_count != count_before)
		save_continue_listening();
}
