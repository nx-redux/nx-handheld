// The episode download queue (downloads.json) and the thread that works
// through it.
#include "podcast_internal.h"
#include "podcast_path.h"
#include "../common/utils.h"
#include "../common/wget_fetch.h"
#include "../common/wifi.h"
#include "module_common.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

char downloads_file[512] = "";

// Downloads
PodcastDownloadItem download_queue[PODCAST_MAX_DOWNLOAD_QUEUE] = {0};
int download_queue_count = 0;
pthread_mutex_t download_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t download_thread;
static volatile bool download_running = false;
volatile bool download_should_stop = false;		// interrupt the current download
static volatile bool download_stop_all = false; // stop the whole run (not a single cancel)
static PodcastDownloadProgress download_progress = {0};

// Forward declaration
static void* download_thread_func(void* arg);

bool Podcast_isDownloading(void) {
	return download_running;
}

// Get download status for a specific episode
int Podcast_getEpisodeDownloadStatus(const char* feed_url, const char* episode_guid, int* progress_out) {
	if (!feed_url || !episode_guid)
		return -1;

	pthread_mutex_lock(&download_mutex);
	for (int i = 0; i < download_queue_count; i++) {
		if (strcmp(download_queue[i].feed_url, feed_url) == 0 &&
			strcmp(download_queue[i].episode_guid, episode_guid) == 0) {
			int status = download_queue[i].status;
			int progress = download_queue[i].progress_percent;
			// The array slot isn't updated during the blocking download; the
			// in-flight item's live progress lives in the stable global.
			if (status == PODCAST_DOWNLOAD_DOWNLOADING &&
				strcmp(download_progress.current_guid, episode_guid) == 0) {
				progress = download_progress.current_percent;
			}
			if (progress_out) {
				*progress_out = progress;
			}
			pthread_mutex_unlock(&download_mutex);
			return status;
		}
	}
	pthread_mutex_unlock(&download_mutex);

	if (progress_out)
		*progress_out = 0;
	return -1; // Not in queue
}

// Cancel a specific episode download
int Podcast_cancelEpisodeDownload(const char* feed_url, const char* episode_guid) {
	if (!feed_url || !episode_guid)
		return -1;

	pthread_mutex_lock(&download_mutex);
	for (int i = 0; i < download_queue_count; i++) {
		if (strcmp(download_queue[i].feed_url, feed_url) == 0 &&
			strcmp(download_queue[i].episode_guid, episode_guid) == 0) {
			// If currently downloading, signal stop
			if (download_queue[i].status == PODCAST_DOWNLOAD_DOWNLOADING) {
				download_should_stop = true;
			}
			// Remove from queue by shifting
			for (int j = i; j < download_queue_count - 1; j++) {
				memcpy(&download_queue[j], &download_queue[j + 1], sizeof(PodcastDownloadItem));
			}
			download_queue_count--;
			pthread_mutex_unlock(&download_mutex);
			Podcast_saveDownloadQueue();
			return 0;
		}
	}
	pthread_mutex_unlock(&download_mutex);
	return -1; // Not found
}

int Podcast_queueDownload(PodcastFeed* feed, int episode_index) {
	if (!feed || episode_index < 0 || episode_index >= feed->episode_count) {
		return -1;
	}
	if (download_queue_count >= PODCAST_MAX_DOWNLOAD_QUEUE) {
		return -1;
	}

	int feed_idx = get_feed_index(feed);
	PodcastEpisode ep;
	if (feed_idx < 0 || !Podcast_getEpisode(feed_idx, episode_index, &ep)) {
		return -1;
	}
	char local_path[PODCAST_MAX_URL];
	if (!episode_path(feed, &ep, local_path, sizeof(local_path)))
		return -1;

	// Check if already in download queue (only block if PENDING or DOWNLOADING).
	// Match feed_url too — guids fall back to a truncated enclosure URL, so two
	// different feeds can collide and evict each other's queue entries.
	pthread_mutex_lock(&download_mutex);
	for (int i = 0; i < download_queue_count; i++) {
		if (strcmp(download_queue[i].episode_guid, ep.guid) == 0 &&
			strcmp(download_queue[i].feed_url, feed->feed_url) == 0) {
			if (download_queue[i].status == PODCAST_DOWNLOAD_PENDING ||
				download_queue[i].status == PODCAST_DOWNLOAD_DOWNLOADING) {
				pthread_mutex_unlock(&download_mutex);
				return 0; // Already queued and active
			}
			// Remove completed/failed item to allow re-download
			for (int j = i; j < download_queue_count - 1; j++) {
				memcpy(&download_queue[j], &download_queue[j + 1], sizeof(PodcastDownloadItem));
			}
			download_queue_count--;
			break;
		}
	}

	PodcastDownloadItem* item = &download_queue[download_queue_count];
	memset(item, 0, sizeof(PodcastDownloadItem));

	strncpy(item->feed_title, feed->title, PODCAST_MAX_TITLE - 1);
	strncpy(item->feed_url, feed->feed_url, PODCAST_MAX_URL - 1);
	strncpy(item->episode_title, ep.title, PODCAST_MAX_TITLE - 1);
	strncpy(item->episode_guid, ep.guid, PODCAST_MAX_GUID - 1);
	strncpy(item->url, ep.url, PODCAST_MAX_URL - 1);

	strncpy(item->local_path, local_path, PODCAST_MAX_URL - 1);

	item->status = PODCAST_DOWNLOAD_PENDING;
	item->progress_percent = 0;
	download_queue_count++;

	pthread_mutex_unlock(&download_mutex);

	Podcast_saveDownloadQueue();

	// Auto-start downloads if not already running
	if (!download_running) {
		Podcast_startDownloads();
	}

	return 0;
}

PodcastDownloadItem* Podcast_getDownloadQueue(int* count) {
	if (count)
		*count = download_queue_count;
	return download_queue;
}

int Podcast_copyDownloadQueue(PodcastDownloadItem* out, int max) {
	if (!out || max <= 0)
		return 0;
	pthread_mutex_lock(&download_mutex);
	int n = download_queue_count < max ? download_queue_count : max;
	for (int i = 0; i < n; i++)
		out[i] = download_queue[i];
	pthread_mutex_unlock(&download_mutex);
	return n;
}

int Podcast_startDownloads(void) {
	if (download_running || download_queue_count == 0) {
		return -1;
	}

	memset(&download_progress, 0, sizeof(download_progress));
	download_progress.total_items = download_queue_count;

	download_should_stop = false;
	download_stop_all = false;
	download_running = true;

	if (pthread_create(&download_thread, NULL, download_thread_func, NULL) != 0) {
		LOG_error("[Podcast] Failed to create download thread\n");
		download_running = false;
		return -1;
	}

	pthread_detach(download_thread);
	return 0;
}


#define PODCAST_MAX_RETRIES 3

static void* download_thread_func(void* arg) {
	(void)arg;
	PWR_pinToCores(CPU_CORE_EFFICIENCY);

	// Prevent device auto-sleep during downloads
	ModuleCommon_setAutosleepDisabled(true);

	while (!download_should_stop) {
		// Pick the next PENDING item under the lock and copy its identity to
		// locals. The thread must NOT hold a pointer into download_queue across
		// the long, blocking download: cancel/unsubscribe compact the array
		// under the same lock, so a held pointer (or a passed &item->field)
		// would rebind to a different episode — corrupting its status and, via
		// unlink(), deleting its file.
		char guid[PODCAST_MAX_GUID], url[PODCAST_MAX_URL], local_path[PODCAST_MAX_URL];
		char feed_url[PODCAST_MAX_URL], episode_title[PODCAST_MAX_TITLE];
		bool found = false;

		pthread_mutex_lock(&download_mutex);
		for (int i = 0; i < download_queue_count; i++) {
			if (download_queue[i].status == PODCAST_DOWNLOAD_PENDING) {
				download_queue[i].status = PODCAST_DOWNLOAD_DOWNLOADING;
				download_queue[i].progress_percent = 0;
				download_queue[i].retry_count = 0;
				snprintf(guid, sizeof(guid), "%s", download_queue[i].episode_guid);
				snprintf(url, sizeof(url), "%s", download_queue[i].url);
				snprintf(local_path, sizeof(local_path), "%s", download_queue[i].local_path);
				snprintf(feed_url, sizeof(feed_url), "%s", download_queue[i].feed_url);
				snprintf(episode_title, sizeof(episode_title), "%s", download_queue[i].episode_title);
				download_progress.current_index = i;
				snprintf(download_progress.current_title, sizeof(download_progress.current_title), "%s", episode_title);
				snprintf(download_progress.current_guid, sizeof(download_progress.current_guid), "%s", guid);
				download_progress.current_percent = 0;
				found = true;
				break;
			}
		}
		pthread_mutex_unlock(&download_mutex);

		if (!found)
			break; // nothing left to download

		download_progress.speed_bps = 0;
		download_progress.eta_sec = 0;

		char dir_path[PODCAST_MAX_URL];
		snprintf(dir_path, sizeof(dir_path), "%s", local_path);
		char* slash = strrchr(dir_path, '/');
		if (slash) {
			*slash = '\0';
			mkdir(dir_path, 493);
		}
		// Downloaded under another name and renamed when complete, so an
		// interrupted download never shows as a downloaded episode.
		char part_path[PODCAST_MAX_URL + 8];
		snprintf(part_path, sizeof(part_path), "%s.part", local_path);
		// A longer name breaks the download's marker files and leaves it
		// waiting forever; only a queue entry named by title alone can have one
		const char* name = strrchr(local_path, '/');
		name = name ? name + 1 : local_path;
		bool name_fits = strlen(name) <= PODCAST_PATH_NAME_MAX && strlen(local_path) <= PODCAST_PATH_LEN_MAX;
		if (!name_fits)
			LOG_error("[Podcast] File name too long to download: %s\n", local_path);

		// Check disk space before downloading
		bool low_disk = false;
		uint64_t avail = 0;
		if (fs_avail_bytes(download_dir, &avail)) {
			unsigned long free_mb = (unsigned long)(avail / (1024ULL * 1024ULL));
			if (free_mb < 50) {
				low_disk = true;
				snprintf(download_progress.error_message, sizeof(download_progress.error_message),
						 "Low disk space (%lu MB free)", free_mb);
				LOG_error("[Podcast] Low disk space (%lu MB), skipping: %s\n", free_mb, episode_title);
			}
		}

		// Retry loop with WiFi check and exponential backoff. Live progress goes
		// to the stable download_progress.current_percent (single writer), which
		// the UI reads for the active row — no array slot is written across the
		// blocking wget call.
		int bytes = -1;
		int retries = 0;
		if (!low_disk && name_fits) {
			while (retries < PODCAST_MAX_RETRIES && !download_should_stop) {
				if (!Wifi_ensureConnected(NULL, 0)) {
					LOG_error("[Podcast] No network connection (attempt %d/%d): %s\n",
							  retries + 1, PODCAST_MAX_RETRIES, episode_title);
					retries++;
					if (retries < PODCAST_MAX_RETRIES)
						usleep(2000000); // 2s backoff
					continue;
				}

				download_progress.current_percent = 0;
				bytes = wget_download_file(url, part_path,
										   &download_progress.current_percent,
										   &download_should_stop,
										   &download_progress.speed_bps,
										   &download_progress.eta_sec);

				if (bytes > 0 || download_should_stop)
					break;

				retries++;
				LOG_error("[Podcast] Download attempt %d/%d failed: %s\n",
						  retries, PODCAST_MAX_RETRIES, episode_title);
				if (retries < PODCAST_MAX_RETRIES)
					usleep(2000000 * retries); // Exponential backoff: 2s, 4s
			}
		}

		// Reset speed/ETA between downloads
		download_progress.speed_bps = 0;
		download_progress.eta_sec = 0;

		// Cancelled mid-download: remove our own partial file (by the local_path
		// copy, so another episode's file can never be deleted) and stop.
		if (download_should_stop) {
			unlink(part_path);
			break;
		}
		if (!low_disk && bytes > 0 && rename(part_path, local_path) != 0) {
			LOG_error("[Podcast] Failed to move download into place: %s\n", local_path);
			bytes = -1;
		}

		// Write the final status back by RE-LOCATING the item by feed and guid
		// under the lock — its array index may have changed while we were downloading.
		pthread_mutex_lock(&download_mutex);
		int idx = -1;
		for (int i = 0; i < download_queue_count; i++) {
			if (strcmp(download_queue[i].episode_guid, guid) == 0 &&
				strcmp(download_queue[i].feed_url, feed_url) == 0) {
				idx = i;
				break;
			}
		}
		if (idx >= 0) {
			download_queue[idx].retry_count = retries;
			if (!low_disk && bytes > 0) {
				download_queue[idx].status = PODCAST_DOWNLOAD_COMPLETE;
				download_queue[idx].progress_percent = 100;
				download_progress.completed_count++;
			} else {
				download_queue[idx].status = PODCAST_DOWNLOAD_FAILED;
				download_progress.failed_count++;
			}
		}
		pthread_mutex_unlock(&download_mutex);

		// Clean up the file for a failed download, or an orphan left by an
		// unsubscribe that removed the item mid-download (idx < 0).
		if (low_disk || bytes <= 0) {
			unlink(part_path);
			if (!low_disk) {
				snprintf(download_progress.error_message, sizeof(download_progress.error_message),
						 "Download failed after %d attempts", PODCAST_MAX_RETRIES);
				LOG_error("[Podcast] Failed to download after %d retries: %s\n",
						  PODCAST_MAX_RETRIES, url);
			}
		} else if (idx < 0) {
			unlink(local_path);
		} else {
			store_episode_file(feed_url, guid, local_path);
		}
	}

	// Remove completed and failed items from queue, keep pending and interrupted
	pthread_mutex_lock(&download_mutex);
	int write_idx = 0;
	for (int i = 0; i < download_queue_count; i++) {
		if (download_queue[i].status == PODCAST_DOWNLOAD_PENDING ||
			download_queue[i].status == PODCAST_DOWNLOAD_DOWNLOADING) {
			// Reset interrupted downloads to pending
			if (download_queue[i].status == PODCAST_DOWNLOAD_DOWNLOADING) {
				download_queue[i].status = PODCAST_DOWNLOAD_PENDING;
				download_queue[i].progress_percent = 0;
			}
			if (write_idx != i) {
				memcpy(&download_queue[write_idx], &download_queue[i], sizeof(PodcastDownloadItem));
			}
			write_idx++;
		}
		// COMPLETE and FAILED items are removed (not copied)
	}
	download_queue_count = write_idx;
	pthread_mutex_unlock(&download_mutex);

	// Re-enable auto-sleep
	download_progress.speed_bps = 0;
	download_progress.eta_sec = 0;
	ModuleCommon_setAutosleepDisabled(false);

	download_running = false;
	Podcast_saveDownloadQueue();

	// A single-item cancel / unsubscribe interrupts the current download but
	// must not abandon the rest of the queue. If this wasn't a full stop and
	// PENDING items remain, start a fresh run for them.
	if (!download_stop_all) {
		bool has_pending = false;
		pthread_mutex_lock(&download_mutex);
		for (int i = 0; i < download_queue_count; i++) {
			if (download_queue[i].status == PODCAST_DOWNLOAD_PENDING) {
				has_pending = true;
				break;
			}
		}
		pthread_mutex_unlock(&download_mutex);
		if (has_pending)
			Podcast_startDownloads();
	}
	return NULL;
}

void Podcast_stopDownloads(void) {
	if (download_running) {
		download_stop_all = true; // full stop: the thread must NOT auto-resume
		download_should_stop = true;
		for (int i = 0; i < 20 && download_running; i++) {
			usleep(100000); // 100ms, wait up to 2 seconds
		}
	}

	// Reset any DOWNLOADING items to PENDING so they resume on next app start
	pthread_mutex_lock(&download_mutex);
	for (int i = 0; i < download_queue_count; i++) {
		if (download_queue[i].status == PODCAST_DOWNLOAD_DOWNLOADING) {
			download_queue[i].status = PODCAST_DOWNLOAD_PENDING;
			download_queue[i].progress_percent = 0;
		}
	}
	pthread_mutex_unlock(&download_mutex);
}

const PodcastDownloadProgress* Podcast_getDownloadProgress(void) {
	return &download_progress;
}

uint32_t Podcast_getDownloadSignature(void) {
	uint32_t hash = 2166136261u; // FNV-1a over whole ints
#define SIGN(v) (hash = (hash ^ (uint32_t)(v)) * 16777619u)
	pthread_mutex_lock(&download_mutex);
	SIGN(download_queue_count);
	for (int i = 0; i < download_queue_count; i++)
		SIGN(download_queue[i].status);
	SIGN(download_progress.current_index);
	pthread_mutex_unlock(&download_mutex);
	SIGN(download_progress.completed_count);
	SIGN(download_progress.total_items);
	SIGN(download_progress.current_percent);
	SIGN(download_progress.speed_bps);
	SIGN(download_progress.eta_sec);
#undef SIGN
	return hash;
}

void Podcast_saveDownloadQueue(void) {
	JSON_Value* root = json_value_init_array();
	JSON_Array* arr = json_value_get_array(root);

	pthread_mutex_lock(&download_mutex);
	for (int i = 0; i < download_queue_count; i++) {
		PodcastDownloadItem* item = &download_queue[i];

		// Don't persist completed or failed items
		if (item->status == PODCAST_DOWNLOAD_COMPLETE ||
			item->status == PODCAST_DOWNLOAD_FAILED) {
			continue;
		}

		JSON_Value* val = json_value_init_object();
		JSON_Object* obj = json_value_get_object(val);

		json_object_set_string(obj, "feed_title", item->feed_title);
		json_object_set_string(obj, "feed_url", item->feed_url);
		json_object_set_string(obj, "episode_title", item->episode_title);
		json_object_set_string(obj, "episode_guid", item->episode_guid);
		json_object_set_string(obj, "url", item->url);
		json_object_set_string(obj, "local_path", item->local_path);
		json_object_set_number(obj, "status", item->status);
		json_object_set_number(obj, "progress", item->progress_percent);

		json_array_append_value(arr, val);
	}
	pthread_mutex_unlock(&download_mutex);

	json_serialize_atomic(root, downloads_file);
	json_value_free(root);
}

void Podcast_loadDownloadQueue(void) {
	JSON_Value* root = json_parse_file(downloads_file);
	if (!root)
		return;

	JSON_Array* arr = json_value_get_array(root);
	if (!arr) {
		json_value_free(root);
		return;
	}

	pthread_mutex_lock(&download_mutex);
	download_queue_count = 0;

	int count = json_array_get_count(arr);
	for (int i = 0; i < count && download_queue_count < PODCAST_MAX_DOWNLOAD_QUEUE; i++) {
		JSON_Object* obj = json_array_get_object(arr, i);
		if (!obj)
			continue;

		PodcastDownloadItem* item = &download_queue[download_queue_count];
		memset(item, 0, sizeof(PodcastDownloadItem));

		const char* str;
		str = json_object_get_string(obj, "feed_title");
		if (str)
			strncpy(item->feed_title, str, PODCAST_MAX_TITLE - 1);
		str = json_object_get_string(obj, "feed_url");
		if (str)
			strncpy(item->feed_url, str, PODCAST_MAX_URL - 1);
		str = json_object_get_string(obj, "episode_title");
		if (str)
			strncpy(item->episode_title, str, PODCAST_MAX_TITLE - 1);
		str = json_object_get_string(obj, "episode_guid");
		if (str)
			strncpy(item->episode_guid, str, PODCAST_MAX_GUID - 1);
		str = json_object_get_string(obj, "url");
		if (str)
			strncpy(item->url, str, PODCAST_MAX_URL - 1);
		str = json_object_get_string(obj, "local_path");
		if (str)
			strncpy(item->local_path, str, PODCAST_MAX_URL - 1);

		item->status = (PodcastDownloadStatus)(int)json_object_get_number(obj, "status");
		item->progress_percent = (int)json_object_get_number(obj, "progress");

		// Reset downloading status to pending
		if (item->status == PODCAST_DOWNLOAD_DOWNLOADING) {
			item->status = PODCAST_DOWNLOAD_PENDING;
			item->progress_percent = 0;
		}

		// Skip completed/failed items (don't load them into queue)
		if (item->status == PODCAST_DOWNLOAD_COMPLETE ||
			item->status == PODCAST_DOWNLOAD_FAILED) {
			continue; // Don't increment download_queue_count
		}

		download_queue_count++;
	}
	pthread_mutex_unlock(&download_mutex);

	json_value_free(root);
}

int Podcast_getDownloadedPosition(int feed_index, int episode_index, int* total_out) {
	*total_out = 0;
	if (feed_index < 0 || feed_index >= subscription_count) {
		return -1;
	}

	PodcastFeed* feed = &subscriptions[feed_index];
	int position = -1;
	int total = 0;
	for (int i = 0; i < feed->episode_count; i++) {
		if (!Podcast_episodeFileExists(feed, i))
			continue;
		if (i == episode_index)
			position = total;
		total++;
	}

	*total_out = total;
	return position;
}
