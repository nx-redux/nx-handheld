// Finding podcasts: the iTunes search and the Apple top shows chart, each on
// its own thread, with the chart cached for a day.
#include "podcast_internal.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <sys/statvfs.h>

// SDCARD_PATH is defined in platform.h via api.h

// JSON library
#include "../include/parson/parson.h"

// Apple Podcast supported countries (subset of most common ones)
// Full list: https://rss.marketingtools.apple.com/
static const char* apple_podcast_countries[] = {
	"us", "gb", "ca", "au", "nz", "ie",										// English-speaking
	"de", "fr", "es", "it", "nl", "be", "at", "ch", "pt",					// Western Europe
	"se", "no", "dk", "fi",													// Nordic
	"pl", "cz", "hu", "gr", "ru",											// Eastern Europe
	"jp", "kr", "cn", "hk", "tw", "sg", "my", "th", "id", "ph", "vn", "in", // Asia
	"ae", "sa", "il",														// Middle East
	"br", "mx", "ar", "cl", "co", "pe",										// Latin America
	"za", "eg", "ng", "ke", "ma",											// Africa
	NULL};

// Check if country code is supported by Apple Podcast
bool is_apple_podcast_country(const char* country) {
	if (!country)
		return false;
	for (int i = 0; apple_podcast_countries[i] != NULL; i++) {
		if (strcasecmp(country, apple_podcast_countries[i]) == 0) {
			return true;
		}
	}
	return false;
}

char charts_cache_file[512] = "";

// Search
static pthread_t search_thread;
static volatile bool search_running = false;
static volatile bool search_should_stop = false;
static PodcastSearchResult search_results[PODCAST_MAX_SEARCH_RESULTS];
static int search_result_count = 0;
static PodcastSearchStatus search_status = {0};
static char search_query_copy[256] = "";

// Charts
static pthread_t charts_thread;
static volatile bool charts_running = false;
static volatile bool charts_should_stop = false;
static PodcastChartItem top_shows[PODCAST_CHART_FETCH_LIMIT]; // Sized for fetch limit, filtered down to MAX_CHART_ITEMS
static int top_shows_count = 0;
static PodcastChartsStatus charts_status = {0};
char charts_country_code[8] = "us";

// Forward declarations
static void* search_thread_func(void* arg);
static void* charts_thread_func(void* arg);
static void save_charts_cache(void);
static bool load_charts_cache(void);

void Podcast_update(void) {
	// Check for completed async operations
	if (search_status.searching && !search_running) {
		search_status.searching = false;
		search_status.completed = true;
	}
	if (charts_status.loading && !charts_running) {
		charts_status.loading = false;
		charts_status.completed = true;
	}
}

// ============================================================================
// Search API
// ============================================================================

int Podcast_startSearch(const char* query) {
	if (!query || search_running) {
		return -1;
	}

	// Reset status
	memset(&search_status, 0, sizeof(search_status));
	search_status.searching = true;
	search_result_count = 0;

	strncpy(search_query_copy, query, sizeof(search_query_copy) - 1);
	search_query_copy[sizeof(search_query_copy) - 1] = '\0';

	search_should_stop = false;
	search_running = true;

	if (pthread_create(&search_thread, NULL, search_thread_func, NULL) != 0) {
		search_running = false;
		search_status.searching = false;
		snprintf(search_status.error_message, sizeof(search_status.error_message), "Failed to start search");
		return -1;
	}

	pthread_detach(search_thread);
	return 0;
}

static void* search_thread_func(void* arg) {
	(void)arg;
	PWR_pinToCores(CPU_CORE_EFFICIENCY);

	int count = podcast_search_itunes(search_query_copy, search_results, PODCAST_MAX_SEARCH_RESULTS);

	if (search_should_stop) {
		search_running = false;
		return NULL;
	}

	if (count < 0) {
		search_status.result_count = -1;
		snprintf(search_status.error_message, sizeof(search_status.error_message), "Search failed");
	} else {
		search_result_count = count;
		search_status.result_count = count;
	}

	search_running = false;
	return NULL;
}

const PodcastSearchStatus* Podcast_getSearchStatus(void) {
	return &search_status;
}

PodcastSearchResult* Podcast_getSearchResults(int* count) {
	if (count)
		*count = search_result_count;
	return search_results;
}

void Podcast_cancelSearch(void) {
	if (search_running) {
		search_should_stop = true;
		// Wait briefly for thread to notice
		for (int i = 0; i < 10 && search_running; i++) {
			usleep(50000); // 50ms
		}
	}
	search_status.searching = false;
}

// ============================================================================
// Charts API
// ============================================================================

void Podcast_clearChartsCache(void) {
	// Remove the cache file to force refresh
	if (charts_cache_file[0]) {
		unlink(charts_cache_file);
	}
	// Clear in-memory data
	top_shows_count = 0;
	memset(&charts_status, 0, sizeof(charts_status));
}

int Podcast_loadCharts(const char* country_code) {
	if (charts_running) {
		return -1;
	}

	if (country_code) {
		strncpy(charts_country_code, country_code, sizeof(charts_country_code) - 1);
		charts_country_code[sizeof(charts_country_code) - 1] = '\0';
	}

	memset(&charts_status, 0, sizeof(charts_status));

	// Try to load from cache first (daily cache)
	if (load_charts_cache()) {
		// Cache hit - no need to fetch from network
		charts_status.top_shows_count = top_shows_count;
		charts_status.loading = false;
		charts_status.completed = true;
		return 0;
	}

	// Cache miss or expired - fetch from network
	charts_status.loading = true;
	charts_should_stop = false;
	charts_running = true;

	if (pthread_create(&charts_thread, NULL, charts_thread_func, NULL) != 0) {
		charts_running = false;
		charts_status.loading = false;
		snprintf(charts_status.error_message, sizeof(charts_status.error_message), "Failed to load charts");
		return -1;
	}

	pthread_detach(charts_thread);
	return 0;
}

// Save charts to cache file
static void save_charts_cache(void) {
	JSON_Value* root = json_value_init_object();
	JSON_Object* obj = json_value_get_object(root);

	// Save timestamp and country
	json_object_set_number(obj, "timestamp", (double)time(NULL));
	json_object_set_string(obj, "country", charts_country_code);

	// Save top shows
	JSON_Value* top_arr_val = json_value_init_array();
	JSON_Array* top_arr = json_value_get_array(top_arr_val);
	for (int i = 0; i < top_shows_count; i++) {
		JSON_Value* item_val = json_value_init_object();
		JSON_Object* item = json_value_get_object(item_val);
		json_object_set_string(item, "itunes_id", top_shows[i].itunes_id);
		json_object_set_string(item, "title", top_shows[i].title);
		json_object_set_string(item, "author", top_shows[i].author);
		json_object_set_string(item, "artwork_url", top_shows[i].artwork_url);
		json_object_set_string(item, "genre", top_shows[i].genre);
		json_object_set_string(item, "feed_url", top_shows[i].feed_url);
		json_array_append_value(top_arr, item_val);
	}
	json_object_set_value(obj, "top_shows", top_arr_val);

	json_serialize_atomic(root, charts_cache_file);
	json_value_free(root);
}

// Load charts from cache if valid (within 24 hours and same country)
// Returns true if cache was loaded successfully
static bool load_charts_cache(void) {
	JSON_Value* root = json_parse_file(charts_cache_file);
	if (!root) {
		return false;
	}

	JSON_Object* obj = json_value_get_object(root);
	if (!obj) {
		json_value_free(root);
		return false;
	}

	// Check timestamp - cache valid for 24 hours
	double timestamp = json_object_get_number(obj, "timestamp");
	time_t now = time(NULL);
	time_t cache_age = now - (time_t)timestamp;
	if (cache_age > 24 * 60 * 60) { // 24 hours in seconds
		json_value_free(root);
		return false;
	}

	// Check country matches
	const char* cached_country = json_object_get_string(obj, "country");
	if (!cached_country || strcmp(cached_country, charts_country_code) != 0) {
		json_value_free(root);
		return false;
	}

	// Load top shows
	JSON_Array* top_arr = json_object_get_array(obj, "top_shows");
	if (top_arr) {
		top_shows_count = 0;
		int count = json_array_get_count(top_arr);
		for (int i = 0; i < count && top_shows_count < PODCAST_MAX_CHART_ITEMS; i++) {
			JSON_Object* item = json_array_get_object(top_arr, i);
			if (!item)
				continue;

			PodcastChartItem* show = &top_shows[top_shows_count];
			memset(show, 0, sizeof(PodcastChartItem));

			const char* s;
			if ((s = json_object_get_string(item, "itunes_id")))
				strncpy(show->itunes_id, s, sizeof(show->itunes_id) - 1);
			if ((s = json_object_get_string(item, "title")))
				strncpy(show->title, s, PODCAST_MAX_TITLE - 1);
			if ((s = json_object_get_string(item, "author")))
				strncpy(show->author, s, PODCAST_MAX_AUTHOR - 1);
			if ((s = json_object_get_string(item, "artwork_url")))
				strncpy(show->artwork_url, s, PODCAST_MAX_URL - 1);
			if ((s = json_object_get_string(item, "genre")))
				strncpy(show->genre, s, PODCAST_MAX_GENRE - 1);
			if ((s = json_object_get_string(item, "feed_url")))
				strncpy(show->feed_url, s, PODCAST_MAX_URL - 1);

			top_shows_count++;
		}
	}

	json_value_free(root);
	return (top_shows_count > 0);
}

static void* charts_thread_func(void* arg) {
	(void)arg;
	PWR_pinToCores(CPU_CORE_EFFICIENCY);

	int top_count = 0;
	// Fetch more items than needed to have buffer after filtering premium podcasts
	int result = podcast_charts_fetch(charts_country_code, top_shows, &top_count,
									  NULL, NULL, PODCAST_CHART_FETCH_LIMIT);

	if (charts_should_stop) {
		charts_running = false;
		return NULL;
	}

	if (result < 0) {
		snprintf(charts_status.error_message, sizeof(charts_status.error_message), "Failed to fetch charts");
	} else {
		// Filter out premium podcasts and those without feed URLs
		top_count = podcast_charts_filter_premium(top_shows, top_count, PODCAST_MAX_CHART_ITEMS);

		top_shows_count = top_count;
		charts_status.top_shows_count = top_count;

		// Save to cache after successful fetch (only filtered results are saved)
		save_charts_cache();
	}

	charts_running = false;
	charts_status.loading = false;
	charts_status.completed = true;
	return NULL;
}

const PodcastChartsStatus* Podcast_getChartsStatus(void) {
	return &charts_status;
}

PodcastChartItem* Podcast_getTopShows(int* count) {
	if (count)
		*count = top_shows_count;
	return top_shows;
}
