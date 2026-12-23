// Shared between podcast.c and the podcast_*.c files it is made of (the public API
// is podcast.h). Include it first: it sets the feature macros and the platform header.
#ifndef __PODCAST_INTERNAL_H__
#define __PODCAST_INTERNAL_H__

#define _GNU_SOURCE
#ifndef USE_SDL2
#define USE_SDL2
#endif
#if defined(PLATFORM_TG5050)
#include "../../tg5050/platform/platform.h"
#else
#include "../../tg5040/platform/platform.h"
#endif
#include "podcast.h"
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

#include "../common/defines.h"
#include "../common/api.h"
#include "../include/parson/parson.h"

// podcast.c
extern char error_message[256];
extern PodcastFeed* current_feed;
extern int current_feed_index;
extern int current_episode_index;

// podcast_store.c
extern char podcast_data_dir[512];
extern char download_dir[512];
extern int episode_cache_feed_index;
extern pthread_mutex_t episodes_file_mutex;
void set_feed_id(PodcastFeed* feed);
int get_feed_index(PodcastFeed* feed);
void get_episodes_file_path(const char* feed_id, char* path, int path_size);
bool episode_path(const PodcastFeed* feed, const PodcastEpisode* ep, char* out, size_t size);
int json_serialize_atomic(const JSON_Value* root, const char* path);
int save_episodes_by_id(const char* feed_id, PodcastEpisode* episodes, int count);
void store_episode_file(const char* feed_url, const char* guid, const char* path);

// podcast_subscriptions.c
extern char subscriptions_file[512];
extern PodcastFeed subscriptions[PODCAST_MAX_SUBSCRIPTIONS];
extern int subscription_count;
extern pthread_mutex_t subscriptions_mutex;
extern volatile bool refresh_running;

// podcast_discovery.c
extern char charts_cache_file[512];
extern char charts_country_code[8];
bool is_apple_podcast_country(const char* country);

// podcast_progress.c
extern char progress_file[512];
extern char continue_listening_file[512];
extern ContinueListeningEntry continue_listening[PODCAST_MAX_CONTINUE_LISTENING];
extern int continue_listening_count;
int lock_continue_listening(void);
void unlock_continue_listening(int fd);
void load_progress_file(void);
void save_continue_listening(void);
void load_continue_listening(void);
void validate_continue_listening(void);

// podcast_downloads.c
extern char downloads_file[512];
extern PodcastDownloadItem download_queue[PODCAST_MAX_DOWNLOAD_QUEUE];
extern int download_queue_count;
extern pthread_mutex_t download_mutex;
extern volatile bool download_should_stop;
int Podcast_startDownloads(void);

// External search functions (in podcast_search.c)
extern int podcast_search_itunes(const char* query, PodcastSearchResult* results, int max_results);
extern int podcast_search_lookup_full(const char* itunes_id, char* feed_url, int feed_url_size,
									  char* artwork_url, int artwork_url_size);
extern int podcast_charts_fetch(const char* country_code, PodcastChartItem* top, int* top_count,
								PodcastChartItem* new_items, int* new_count, int max_items);
extern int podcast_charts_filter_premium(PodcastChartItem* items, int count, int max_items);

#endif // __PODCAST_INTERNAL_H__
