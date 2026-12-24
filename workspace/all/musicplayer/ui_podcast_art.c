// Podcast artwork: the background downloader, the playing page's artwork, the round list thumbnails
// and the episodes page's header art.
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform.h"
#include "../common/defines.h"
#include "../common/api.h"
#include "../common/sdl.h"
#include "../common/ui/ui_image.h"
#include "../common/wget_fetch.h"
#include "ui_nowplaying.h"
#include "podcast.h"
#include "ui_podcast.h"
#include "ui_podcast_internal.h"

// Max artwork size (1MB to match radio album art buffer)
#define PODCAST_ARTWORK_MAX_SIZE (1024 * 1024)

// Podcast artwork state
SDL_Surface* podcast_artwork = NULL;
static char podcast_artwork_url[512] = {0};
static bool podcast_artwork_pending = false; // the playing page waits for the download worker

// Helper to convert surface to ARGB8888 for proper scaling
static SDL_Surface* convert_to_argb8888(SDL_Surface* src) {
	if (!src)
		return NULL;

	SDL_Surface* converted = SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_ARGB8888, 0);
	SDL_FreeSurface(src);
	return converted;
}

// --- Async artwork downloader ---------------------------------------------
// A blocking fetch in the render functions would freeze the UI for the download
// timeout. This worker downloads one image at a time to its
// disk-cache path; the render side keeps its fast memory/disk cache lookups and
// just requests a download when the file isn't there yet.
#define ARTWORK_FAILED_MAX 64
static pthread_t artwork_thread;
static volatile bool artwork_thread_active = false;
static pthread_mutex_t artwork_mutex = PTHREAD_MUTEX_INITIALIZER;
static char artwork_req_url[PODCAST_MAX_URL];
static char artwork_req_path[768];
static char artwork_failed[ARTWORK_FAILED_MAX][PODCAST_MAX_URL];
static int artwork_failed_count = 0;

static bool artwork_url_failed(const char* url) {
	for (int i = 0; i < artwork_failed_count; i++)
		if (strcmp(artwork_failed[i], url) == 0)
			return true;
	return false;
}

static void artwork_mark_failed(const char* url) {
	if (artwork_url_failed(url))
		return;
	if (artwork_failed_count < ARTWORK_FAILED_MAX) {
		snprintf(artwork_failed[artwork_failed_count++], PODCAST_MAX_URL, "%s", url);
	} else {
		memmove(artwork_failed[0], artwork_failed[1],
				sizeof(artwork_failed[0]) * (ARTWORK_FAILED_MAX - 1));
		snprintf(artwork_failed[ARTWORK_FAILED_MAX - 1], PODCAST_MAX_URL, "%s", url);
	}
}

static void* artwork_fetch_thread(void* arg) {
	(void)arg;
	PWR_pinToCores(CPU_CORE_EFFICIENCY);

	char url[PODCAST_MAX_URL], path[768];
	pthread_mutex_lock(&artwork_mutex);
	snprintf(url, sizeof(url), "%s", artwork_req_url);
	snprintf(path, sizeof(path), "%s", artwork_req_path);
	pthread_mutex_unlock(&artwork_mutex);

	static uint8_t buf[PODCAST_ARTWORK_MAX_SIZE]; // only this (single) worker uses it
	int n = wget_fetch(url, buf, PODCAST_ARTWORK_MAX_SIZE);
	bool ok = (n > 0 && UI_imageDataComplete(buf, n));
	if (ok) {
		// Ensure the parent directory exists so a missing dir isn't recorded as
		// a permanent failure.
		char* slash = strrchr(path, '/');
		if (slash) {
			*slash = '\0';
			mkdir(path, 493);
			*slash = '/';
		}
		char tmp_path[sizeof(path) + 8];
		snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
		FILE* f = fopen(tmp_path, "wb");
		if (f) {
			bool wrote = (fwrite(buf, 1, n, f) == (size_t)n && fflush(f) == 0);
			if (fclose(f) != 0)
				wrote = false;
			if (!wrote || rename(tmp_path, path) != 0) {
				unlink(tmp_path);
				ok = false;
			}
		} else {
			ok = false;
		}
	}

	pthread_mutex_lock(&artwork_mutex);
	if (!ok)
		artwork_mark_failed(url);
	artwork_thread_active = false;
	pthread_mutex_unlock(&artwork_mutex);
	return NULL;
}

// Request an async download of `url` → `cache_path`. Returns immediately; the
// file appears when done. No-op if a download is already running or the URL
// previously failed (so we never re-hammer a dead URL every frame). Returns
// whether the worker is running, for this image or another.
static bool artwork_request_async(const char* url, const char* cache_path) {
	if (!url || !url[0] || !cache_path || !cache_path[0])
		return false;
	pthread_mutex_lock(&artwork_mutex);
	if (artwork_thread_active || artwork_url_failed(url)) {
		bool active = artwork_thread_active;
		pthread_mutex_unlock(&artwork_mutex);
		return active;
	}
	snprintf(artwork_req_url, sizeof(artwork_req_url), "%s", url);
	snprintf(artwork_req_path, sizeof(artwork_req_path), "%s", cache_path);
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&artwork_thread, &attr, artwork_fetch_thread, NULL) == 0)
		artwork_thread_active = true;
	bool started = artwork_thread_active;
	pthread_attr_destroy(&attr);
	pthread_mutex_unlock(&artwork_mutex);
	return started;
}

bool UIPodcast_artworkLanded(void) {
	if (!podcast_artwork_pending || artwork_thread_active)
		return false;
	podcast_artwork_pending = false;
	return true;
}

// Fetch podcast artwork from URL (cached in podcast folder)
// feed_id: the podcast's feed_id for storing artwork in its folder
void podcast_fetch_artwork(const char* artwork_url, const char* feed_id) {
	podcast_artwork_pending = false;
	if (!artwork_url || !artwork_url[0] || !feed_id || !feed_id[0])
		return;

	// Already have exactly this artwork loaded
	if (strcmp(podcast_artwork_url, artwork_url) == 0 && podcast_artwork)
		return;

	// A different episode/feed's artwork is loaded — drop it
	if (podcast_artwork) {
		SDL_FreeSurface(podcast_artwork);
		podcast_artwork = NULL;
		UI_clearArtworkBackdrop();
	}
	podcast_artwork_url[0] = '\0'; // set only once artwork is actually loaded

	// Build cache path: <podcast_data_dir>/<feed_id>/artwork.jpg
	char feed_dir[512];
	Podcast_getFeedDataPath(feed_id, feed_dir, sizeof(feed_dir));

	char cache_path[768];
	snprintf(cache_path, sizeof(cache_path), "%s/artwork.jpg", feed_dir);

	// Read before the file is opened: a download still running then may have left it half written
	pthread_mutex_lock(&artwork_mutex);
	bool downloading = artwork_thread_active;
	pthread_mutex_unlock(&artwork_mutex);

	// Try the disk cache (fast, synchronous)
	FILE* f = fopen(cache_path, "rb");
	if (f) {
		fseek(f, 0, SEEK_END);
		long size = ftell(f);
		fseek(f, 0, SEEK_SET);

		if (size > 0 && size < PODCAST_ARTWORK_MAX_SIZE) {
			uint8_t* data = (uint8_t*)malloc(size);
			if (data && fread(data, 1, size, f) == (size_t)size) {
				if (UI_imageDataComplete(data, size)) {
					SDL_RWops* rw = SDL_RWFromConstMem(data, size);
					if (rw) {
						SDL_Surface* loaded = IMG_Load_RW(rw, 1);
						podcast_artwork = convert_to_argb8888(loaded);
					}
				}
			}
			free(data);
		}
		fclose(f);
		if (podcast_artwork) {
			snprintf(podcast_artwork_url, sizeof(podcast_artwork_url), "%s", artwork_url);
			return;
		}
		// Cached file is corrupt/incomplete — delete it so we re-fetch
		remove(cache_path);
		// Unless it is what this URL just gave us: the next download would be no better
		pthread_mutex_lock(&artwork_mutex);
		if (!downloading && strcmp(artwork_req_url, artwork_url) == 0)
			artwork_mark_failed(artwork_url);
		pthread_mutex_unlock(&artwork_mutex);
	}

	// Not cached — download in the background (off the render thread). The disk
	// path above picks it up on the redraw UIPodcast_artworkLanded asks for.
	podcast_artwork_pending = artwork_request_async(artwork_url, cache_path);
}

// Clear podcast artwork (call when leaving playing screen)
void Podcast_clearArtwork(void) {
	if (podcast_artwork) {
		SDL_FreeSurface(podcast_artwork);
		podcast_artwork = NULL;
	}
	podcast_artwork_url[0] = '\0';
	podcast_artwork_pending = false;
	ScrollText_clear(&podcast_playing_title_scroll);
	PodcastProgress_clear(); // Clear GPU progress layer
}

// Thumbnail cache for subscription artwork on main page
#define THUMBNAIL_CACHE_SIZE 64
typedef struct {
	// Holds a feed_id OR an itunes_id (up to 32 chars). Must be large enough to
	// store the full key — a truncated key never matches the full-string lookup,
	// causing a per-frame re-decode + FIFO thrash.
	char feed_id[64];
	SDL_Surface* thumbnail;
} ThumbnailCacheEntry;
static ThumbnailCacheEntry thumbnail_cache[THUMBNAIL_CACHE_SIZE];
static int thumbnail_cache_count = 0;

// Load image file from disk path, scale to size x size, apply circular mask
// Deletes corrupt/incomplete files so they get re-fetched
static SDL_Surface* load_circular_thumbnail(const char* path, int size) {
	SDL_Surface* raw = UI_loadValidatedImage(path, PODCAST_ARTWORK_MAX_SIZE);
	if (!raw)
		return NULL;

	SDL_Surface* result = UI_circleFromSurface(raw, size);
	SDL_FreeSurface(raw);
	return result;
}

// Add thumbnail to in-memory cache (FIFO eviction)
static void cache_thumbnail(const char* cache_key, SDL_Surface* surface) {
	if (thumbnail_cache_count >= THUMBNAIL_CACHE_SIZE) {
		SDL_FreeSurface(thumbnail_cache[0].thumbnail);
		for (int i = 0; i < THUMBNAIL_CACHE_SIZE - 1; i++) {
			thumbnail_cache[i] = thumbnail_cache[i + 1];
		}
		thumbnail_cache_count = THUMBNAIL_CACHE_SIZE - 1;
	}
	ThumbnailCacheEntry* entry = &thumbnail_cache[thumbnail_cache_count];
	strncpy(entry->feed_id, cache_key, sizeof(entry->feed_id) - 1);
	entry->feed_id[sizeof(entry->feed_id) - 1] = '\0';
	entry->thumbnail = surface;
	thumbnail_cache_count++;
}

// Look up thumbnail in memory cache
SDL_Surface* find_cached_thumbnail(const char* cache_key) {
	for (int i = 0; i < thumbnail_cache_count; i++) {
		if (strcmp(thumbnail_cache[i].feed_id, cache_key) == 0 && thumbnail_cache[i].thumbnail) {
			return thumbnail_cache[i].thumbnail;
		}
	}
	return NULL;
}

// Lazy load one subscription thumbnail from disk (call once per frame)
// Returns true if a thumbnail was loaded (caller should redraw)
static bool subscription_thumb_load_one(const char* feed_id, int size) {
	if (!feed_id || !feed_id[0] || size <= 0)
		return false;

	// Already in memory cache
	if (find_cached_thumbnail(feed_id))
		return false;

	// Load from disk: <feed_data_dir>/artwork.jpg
	char feed_dir[512];
	Podcast_getFeedDataPath(feed_id, feed_dir, sizeof(feed_dir));
	char art_path[768];
	snprintf(art_path, sizeof(art_path), "%s/artwork.jpg", feed_dir);

	SDL_Surface* thumb = load_circular_thumbnail(art_path, size);
	if (thumb) {
		cache_thumbnail(feed_id, thumb);
		return true;
	}
	return false;
}

// Disk cache path for artwork by itunes_id
#define PODCAST_CACHE_PARENT SDCARD_PATH "/.cache"
#define PODCAST_CACHE_DIR SDCARD_PATH "/.cache/podcast"

static void get_artwork_cache_path(const char* itunes_id, char* path, int path_size) {
	snprintf(path, path_size, PODCAST_CACHE_DIR "/%s.jpg", itunes_id);
}

// A show list's last frame left artwork still to come: a download running, or rows not looked at yet
static bool show_art_pending = false;

// Lazy fetch: download one artwork from network, save to disk, cache in memory
// Returns true if an image was fetched (caller should break to limit one per frame)
bool artwork_fetch_one(const char* itunes_id, const char* artwork_url, int size) {
	if (!itunes_id || !itunes_id[0] || !artwork_url || !artwork_url[0] || size <= 0)
		return false;

	// Already in memory
	if (find_cached_thumbnail(itunes_id))
		return false;

	// Already on disk
	char cache_path[768];
	get_artwork_cache_path(itunes_id, cache_path, sizeof(cache_path));
	SDL_Surface* thumb = load_circular_thumbnail(cache_path, size);
	if (thumb) {
		cache_thumbnail(itunes_id, thumb);
		show_art_pending = true; // the rows after this one weren't looked at this frame
		return true;
	}

	// Not cached — download in the background (off the render thread). A later
	// frame's disk load above picks it up. Returns false (nothing loaded now).
	mkdir(PODCAST_CACHE_PARENT, 493);
	mkdir(PODCAST_CACHE_DIR, 493);
	if (artwork_request_async(artwork_url, cache_path))
		show_art_pending = true;
	return false;
}

bool UIPodcast_showArtPending(void) {
	bool pending = show_art_pending;
	show_art_pending = false;
	return pending;
}

void Podcast_clearThumbnailCache(void) {
	for (int i = 0; i < thumbnail_cache_count; i++) {
		if (thumbnail_cache[i].thumbnail) {
			SDL_FreeSurface(thumbnail_cache[i].thumbnail);
			thumbnail_cache[i].thumbnail = NULL;
		}
		thumbnail_cache[i].feed_id[0] = '\0';
	}
	thumbnail_cache_count = 0;
}

bool Podcast_loadPendingThumbnails(void) {
	int sub_count = Podcast_getSubscriptionCount();
	if (sub_count == 0)
		return false;

	// Called every frame, and a feed without artwork stays unloaded: look for
	// newly saved files a few times a second, not sixty
	static uint32_t last_miss = 0;
	uint32_t now = SDL_GetTicks();
	if (last_miss && now - last_miss < 250)
		return false;
	last_miss = 0;

	PodcastFeed* feeds = Podcast_getSubscriptions(NULL);
	int thumb_size = SCALE1(PILL_SIZE) * 3 / 2 - SCALE1(4) * 2;

	for (int i = 0; i < sub_count; i++) {
		if (subscription_thumb_load_one(feeds[i].feed_id, thumb_size))
			return true;
	}
	last_miss = now;
	return false;
}

// Episode header artwork (square with rounded corners, cached per feed)
static SDL_Surface* episode_header_art = NULL;
static char episode_header_feed_id[17] = {0};
static int episode_header_art_size = 0;

// Get or load episode header artwork (cached by feed_id and size)
SDL_Surface* get_episode_header_art(const char* feed_id, int size) {
	if (episode_header_art && strcmp(episode_header_feed_id, feed_id) == 0 && episode_header_art_size == size)
		return episode_header_art;

	if (episode_header_art) {
		SDL_FreeSurface(episode_header_art);
		episode_header_art = NULL;
	}
	episode_header_art_size = 0;
	episode_header_feed_id[0] = '\0';

	char feed_dir[512];
	Podcast_getFeedDataPath(feed_id, feed_dir, sizeof(feed_dir));
	char art_path[768];
	snprintf(art_path, sizeof(art_path), "%s/artwork.jpg", feed_dir);

	SDL_Surface* raw = UI_loadValidatedImage(art_path, PODCAST_ARTWORK_MAX_SIZE);
	if (raw) {
		episode_header_art = UI_roundedFromSurface(raw, size, SCALE1(8));
		SDL_FreeSurface(raw);
	}
	if (episode_header_art) {
		strncpy(episode_header_feed_id, feed_id, sizeof(episode_header_feed_id) - 1);
		episode_header_feed_id[sizeof(episode_header_feed_id) - 1] = '\0';
		episode_header_art_size = size;
	}
	return episode_header_art;
}
