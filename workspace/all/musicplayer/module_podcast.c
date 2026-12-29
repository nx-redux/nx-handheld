#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "platform.h"
#include "../common/defines.h"
#include "module_common.h"
#include "ui_toast.h"
#include "../common/sdl.h"
#include "module_podcast.h"
#include "podcast.h"
#include "music_client.h"
#include "album_art.h"
#include "../common/ui/ui_keyboard.h"
#include "../common/ui/ui_confirmdialog.h"
#include "../common/ui/ui_contextmenu.h"
#include "../common/ui/ui_listview.h"
#include "../common/ui/ui_progressmodal.h"
#include "ui_podcast.h"
#include "ui_radio.h"
#include "ui_main.h"
#include "../common/ui/ui_toast.h"
#include "../common/wifi.h"
#include "background.h"

// Internal states
typedef enum {
	PODCAST_INTERNAL_MENU,
	PODCAST_INTERNAL_MANAGE,
	PODCAST_INTERNAL_TOP_SHOWS,
	PODCAST_INTERNAL_SEARCH_RESULTS,
	PODCAST_INTERNAL_EPISODES,
	PODCAST_INTERNAL_SEEKING,
	PODCAST_INTERNAL_PLAYING,
	PODCAST_INTERNAL_DOWNLOAD_QUEUE
} PodcastInternalState;

// Module state
static int podcast_menu_selected = 0;
static int podcast_menu_scroll = 0;
static char podcast_search_query[256] = "";
static bool podcast_fetch_pending = false; // a Top Shows or search fetch whose end hasn't been drawn yet
static int podcast_episodes_selected = 0;
static int podcast_episodes_scroll = 0;
static int podcast_current_feed_index = -1;
static int podcast_current_episode_index = -1;
static int podcast_queue_selected = 0;
static int podcast_queue_scroll = 0;
static char podcast_toast_message[128] = "";
static uint32_t podcast_toast_time = 0;

// Screen off state
static bool screen_off = false;

// Context-menu item ids
#define PODCAST_CTX_UNSUBSCRIBE 1	   // menu: unsubscribe selected podcast
#define PODCAST_CTX_MANAGE 2		   // menu: manage podcasts
#define PODCAST_CTX_REFRESH_LIST 3	   // top shows: refresh charts
#define PODCAST_CTX_REFRESH_EPISODES 4 // episodes: refresh feed
#define PODCAST_CTX_MARK_PLAYED 5	   // episodes: toggle played
#define PODCAST_CTX_REMOVE_DOWNLOAD 6  // queue: cancel/remove download

static int load_podcast_episode(PodcastFeed* feed, int episode_index) {
	PodcastEpisode episode;
	if (!feed || !Podcast_getEpisode(podcast_current_feed_index, episode_index, &episode))
		return -1;
	return MusicClient_loadPodcast(feed->feed_url, episode.guid);
}

static bool restore_podcast_identity(void) {
	const MusicSnapshotWire* snapshot = MusicClient_snapshot();
	if (snapshot->source != MUSIC_SOURCE_PODCAST || !snapshot->podcast_feed_url[0] ||
		!snapshot->podcast_episode_guid[0])
		return false;

	int feed_index = Podcast_findFeedIndex(snapshot->podcast_feed_url);
	PodcastFeed* feed = Podcast_getSubscription(feed_index);
	if (!feed)
		return false;
	for (int episode_index = 0; episode_index < feed->episode_count; episode_index++) {
		PodcastEpisode episode;
		if (Podcast_getEpisode(feed_index, episode_index, &episode) &&
			strcmp(episode.guid, snapshot->podcast_episode_guid) == 0) {
			podcast_current_feed_index = feed_index;
			podcast_current_episode_index = episode_index;
			podcast_episodes_selected = episode_index;
			return true;
		}
	}
	return false;
}

static void toggle_podcast_playback(void) {
	if (MusicClient_snapshot()->state == MUSIC_STATE_PAUSED)
		MusicClient_play();
	else
		MusicClient_pause();
}

static void clear_and_show_screen_off_hint(SDL_Surface* screen) {
	GFX_clearLayers(LAYER_SCROLLTEXT);
	PLAT_clearLayers(LAYER_BUFFER);
	PLAT_clearLayers(LAYER_PODCAST_PROGRESS);
	PLAT_GPU_Flip();
	GFX_clear(screen);
	render_screen_off_hint(screen);
	GFX_flip(screen);
}

static void return_to_episodes(PodcastInternalState* state, bool* dirty) {
	Podcast_clearArtwork();
	Podcast_reloadContinueListening();
	GFX_clearLayers(LAYER_SCROLLTEXT);
	PLAT_clearLayers(LAYER_BUFFER);
	PLAT_clearLayers(LAYER_PODCAST_PROGRESS);
	PLAT_GPU_Flip();
	ModuleCommon_setAutosleepDisabled(false);
	podcast_episodes_selected = podcast_current_episode_index;
	*state = PODCAST_INTERNAL_EPISODES;
	*dirty = 1;
}

// Ask, then unsubscribe from the feed. Returns whether the user confirmed.
static bool confirm_unsubscribe(SDL_Surface* screen, int feed_index, const char* title) {
	char name[256];
	snprintf(name, sizeof(name), "%s", title);
	bool confirmed = UI_confirmModal(screen, "Unsubscribe?", name, NULL, false, true);
	if (confirmed) {
		Podcast_unsubscribe(feed_index);
		snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Unsubscribed");
		podcast_toast_time = SDL_GetTicks();
	}
	Podcast_clearTitleScroll(); // the dialog took the list's marquee off its layer
	return confirmed;
}

// Subscribing: a thread fetches the feed and its picture into its job, the main
// thread joins it and adds the subscription. The fetches cannot be stopped, so B
// leaves the thread to end alone: whichever side loses the swap of state frees
// the job, and the main thread does not touch it after an abandon.
enum { SUBSCRIBE_RUNNING, // 0: Podcast_fetchFeed's stop flag
	   SUBSCRIBE_DONE,
	   SUBSCRIBE_ABANDONED };

typedef struct {
	int state; // atomic; the rest is the thread's until the join
	char feed_url[PODCAST_MAX_URL];
	char itunes_id[32];
	PodcastFetchedFeed fetched;
	const char* error; // NULL: ready to be added
} SubscribeJob;

static void subscribe_job_free(SubscribeJob* job) {
	Podcast_freeFetchedFeed(&job->fetched);
	free(job);
}

static bool subscribe_end(SubscribeJob* job, int end) {
	int running = SUBSCRIBE_RUNNING;
	return __atomic_compare_exchange_n(&job->state, &running, end, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

static void* subscribe_thread(void* arg) {
	SubscribeJob* job = arg;
	job->error = Podcast_fetchFeed(&job->fetched, job->feed_url, job->itunes_id, &job->state);
	if (!subscribe_end(job, SUBSCRIBE_DONE))
		subscribe_job_free(job);
	return NULL;
}

typedef struct {
	SubscribeJob* job;
	bool cancelled;
} SubscribePage;

static bool subscribe_poll(void* ctx, UIProgressFrame* f) {
	const SubscribePage* page = ctx;
	if (page->cancelled || __atomic_load_n(&page->job->state, __ATOMIC_ACQUIRE) == SUBSCRIBE_DONE)
		return true;
	f->tool = "Music Player | Podcasts";
	f->status = "Subscribing...";
	f->cancellable = true;
	return false;
}

static void subscribe_cancel(void* ctx) {
	((SubscribePage*)ctx)->cancelled = true;
}

// Returns the toast's text, "" when cancelled.
static const char* subscribe_run(SDL_Surface* screen, const char* feed_url, const char* itunes_id) {
	SubscribeJob* job = calloc(1, sizeof(*job));
	if (!job)
		return "Out of memory";
	snprintf(job->feed_url, sizeof(job->feed_url), "%s", feed_url);
	snprintf(job->itunes_id, sizeof(job->itunes_id), "%s", itunes_id);
	pthread_t thread;
	if (pthread_create(&thread, NULL, subscribe_thread, job) != 0) {
		subscribe_job_free(job);
		return "Subscribe failed";
	}

	UI_clearToast();
	SubscribePage page = {.job = job};
	bool finished = UI_runProgressLoop(screen, subscribe_poll, subscribe_cancel, &page, NULL);
	if (!finished && subscribe_end(job, SUBSCRIBE_ABANDONED)) {
		pthread_detach(thread);
		return "";
	}
	pthread_join(thread, NULL);
	const char* message = "";
	if (finished) {
		message = job->error ? job->error : "Subscribed!";
		if (!job->error)
			Podcast_addFetchedFeed(&job->fetched);
	}
	subscribe_job_free(job);
	return message;
}

// Subscribe by feed address, or by iTunes ID when feed_url is empty.
static void subscribe(SDL_Surface* screen, const char* feed_url, const char* itunes_id) {
	if (Podcast_getSubscriptionCount() >= PODCAST_MAX_SUBSCRIPTIONS)
		snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Limit of %d podcasts reached", PODCAST_MAX_SUBSCRIPTIONS);
	else
		snprintf(podcast_toast_message, sizeof(podcast_toast_message), "%s", subscribe_run(screen, feed_url, itunes_id));
	podcast_toast_time = SDL_GetTicks();
}

// Whether the downloads look different from the last call. Entering a page
// always draws it, so the pages can share the one signature.
static bool download_view_changed(void) {
	static uint32_t last_signature;
	uint32_t signature = Podcast_getDownloadSignature();
	bool changed = signature != last_signature;
	last_signature = signature;
	return changed;
}

ModuleExitReason PodcastModule_run(SDL_Surface* screen) {
	Podcast_init();

	// Auto-check for new episodes once per app session
	static bool auto_refreshed = false;
	if (!auto_refreshed && Wifi_isConnected() && Podcast_getSubscriptionCount() > 0) {
		Podcast_startRefreshAll();
		auto_refreshed = true;
	}

	PodcastInternalState state = PODCAST_INTERNAL_MENU;
	int menu_dl_count = -1; // download queue length the main page was last drawn with
	bool dirty = true;
	IndicatorType show_setting = INDICATOR_NONE;

	screen_off = false;
	ModuleCommon_resetScreenOffHint();
	ModuleCommon_recordInputTime();
	podcast_toast_message[0] = '\0';
	podcast_menu_selected = 0;
	podcast_menu_scroll = 0;

	// Re-enter playing state by stable feed URL + episode GUID, never by the
	// catalog indices from the previous UI process.
	MusicClient_update();
	if (Background_getActive() == BG_PODCAST && MusicClient_isPodcastActive() &&
		restore_podcast_identity()) {
		ModuleCommon_setAutosleepDisabled(true);
		state = PODCAST_INTERNAL_PLAYING;
	}

	while (1) {
		GFX_startFrame();
		PAD_poll();

		// Handle global input (skip if screen off or hint active)
		if (!screen_off && !ModuleCommon_isScreenOffHintActive()) {
			int app_state_for_help;
			switch (state) {
			case PODCAST_INTERNAL_MENU:
				app_state_for_help = 30;
				break;
			case PODCAST_INTERNAL_MANAGE:
				app_state_for_help = 31;
				break;
			case PODCAST_INTERNAL_TOP_SHOWS:
				app_state_for_help = 33;
				break;
			case PODCAST_INTERNAL_SEARCH_RESULTS:
				app_state_for_help = 34;
				break;
			case PODCAST_INTERNAL_EPISODES:
				app_state_for_help = 35;
				break;
			case PODCAST_INTERNAL_SEEKING:
				app_state_for_help = 37;
				break;
			case PODCAST_INTERNAL_PLAYING:
				app_state_for_help = 37;
				break;
			case PODCAST_INTERNAL_DOWNLOAD_QUEUE:
				app_state_for_help = 35;
				break;
			default:
				app_state_for_help = 30;
				break;
			}

			// Context menu for the current page
			ContextMenuItem ctx_items[4];
			int ctx_count = 0;
			switch (state) {
			case PODCAST_INTERNAL_MENU: {
				int cl_raw = Podcast_getContinueListeningCount();
				int cl = (cl_raw > PODCAST_CONTINUE_LISTENING_DISPLAY) ? PODCAST_CONTINUE_LISTENING_DISPLAY : cl_raw;
				int subs = Podcast_getSubscriptionCount();
				if (podcast_menu_selected >= cl && podcast_menu_selected < cl + subs)
					ContextMenu_addItem(ctx_items, &ctx_count, "Unsubscribe", PODCAST_CTX_UNSUBSCRIBE);
				ContextMenu_addItem(ctx_items, &ctx_count, "Manage Podcasts", PODCAST_CTX_MANAGE);
				break;
			}
			case PODCAST_INTERNAL_TOP_SHOWS:
				ContextMenu_addItem(ctx_items, &ctx_count, "Refresh List", PODCAST_CTX_REFRESH_LIST);
				break;
			case PODCAST_INTERNAL_EPISODES: {
				PodcastFeed* feed = Podcast_getSubscription(podcast_current_feed_index);
				if (feed) {
					ContextMenu_addItem(ctx_items, &ctx_count, "Refresh Episodes", PODCAST_CTX_REFRESH_EPISODES);
					if (feed->episode_count > 0)
						ContextMenu_addItem(ctx_items, &ctx_count, "Mark Played/Unplayed", PODCAST_CTX_MARK_PLAYED);
				}
				break;
			}
			case PODCAST_INTERNAL_DOWNLOAD_QUEUE: {
				int qc = 0;
				Podcast_getDownloadQueue(&qc);
				if (qc > 0)
					ContextMenu_addItem(ctx_items, &ctx_count, "Remove Download", PODCAST_CTX_REMOVE_DOWNLOAD);
				break;
			}
			case PODCAST_INTERNAL_PLAYING:
				ContextMenu_addItem(ctx_items, &ctx_count, "Playback Controls", CTX_ID_CONTROLS);
				break;
			default: // MANAGE, SEARCH_RESULTS, SEEKING
				break;
			}
			ContextMenu_addItem(ctx_items, &ctx_count, "Quit App", CTX_ID_QUIT);

			GlobalInputResult global = ModuleCommon_handleGlobalInput(screen, &show_setting, app_state_for_help,
																	  ctx_items, ctx_count);
			if (global.should_quit) {
				Podcast_cleanupCatalog();
				return MODULE_EXIT_QUIT;
			}
			if (global.context_id > 0) {
				switch (global.context_id) {
				case PODCAST_CTX_UNSUBSCRIBE: {
					int cl_raw = Podcast_getContinueListeningCount();
					int cl = (cl_raw > PODCAST_CONTINUE_LISTENING_DISPLAY) ? PODCAST_CONTINUE_LISTENING_DISPLAY : cl_raw;
					int subs = Podcast_getSubscriptionCount();
					if (podcast_menu_selected >= cl && podcast_menu_selected < cl + subs) {
						int sub_idx = podcast_menu_selected - cl;
						PodcastFeed* feed = Podcast_getSubscription(sub_idx);
						if (feed && confirm_unsubscribe(screen, sub_idx, feed->title)) {
							cl_raw = Podcast_getContinueListeningCount();
							cl = (cl_raw > PODCAST_CONTINUE_LISTENING_DISPLAY) ? PODCAST_CONTINUE_LISTENING_DISPLAY : cl_raw;
							int total = cl + Podcast_getSubscriptionCount();
							if (total == 0)
								podcast_menu_selected = 0;
							else if (podcast_menu_selected >= total)
								podcast_menu_selected = total - 1;
						}
					}
					break;
				}
				case PODCAST_CTX_MANAGE:
					UI_listViewReset(PodcastManage_view(), PODCAST_MANAGE_COUNT, PodcastManage_view());
					podcast_toast_message[0] = '\0';
					Podcast_clearTitleScroll();
					UI_clearToast();
					state = PODCAST_INTERNAL_MANAGE;
					break;
				case PODCAST_CTX_REFRESH_LIST:
					if (!Wifi_ensureConnected(screen, show_setting)) {
						strncpy(podcast_toast_message, "Internet connection required", sizeof(podcast_toast_message) - 1);
						podcast_toast_time = SDL_GetTicks();
					} else {
						Podcast_clearChartsCache();
						Podcast_loadCharts(NULL);
						podcast_fetch_pending = true;
						UI_richListViewReset(PodcastTopShows_view(), 0, NULL);
						strncpy(podcast_toast_message, "Refreshing...", sizeof(podcast_toast_message) - 1);
						podcast_toast_time = SDL_GetTicks();
					}
					break;
				case PODCAST_CTX_REFRESH_EPISODES:
					if (Podcast_isRefreshing()) {
						snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Already refreshing...");
						podcast_toast_time = SDL_GetTicks();
					} else if (!Wifi_ensureConnected(screen, show_setting)) {
						snprintf(podcast_toast_message, sizeof(podcast_toast_message), "No network connection");
						podcast_toast_time = SDL_GetTicks();
					} else {
						Podcast_startRefreshFeed(podcast_current_feed_index);
						snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Checking for new episodes...");
						podcast_toast_time = SDL_GetTicks();
					}
					break;
				case PODCAST_CTX_MARK_PLAYED: {
					PodcastFeed* feed = Podcast_getSubscription(podcast_current_feed_index);
					PodcastEpisode ep;
					if (feed && Podcast_getEpisode(podcast_current_feed_index, podcast_episodes_selected, &ep)) {
						// Toggle played status through the playback owner. The UI only
						// reloads its display cache after the owner persists the change.
						bool played = ep.progress_sec != -1;
						if (MusicClient_markPodcastPlayed(feed->feed_url, ep.guid, played) == 0) {
							Podcast_reloadProgress();
							Podcast_reloadContinueListening();
							snprintf(podcast_toast_message, sizeof(podcast_toast_message),
									 played ? "Marked as played" : "Marked as unplayed");
						}
						podcast_toast_time = SDL_GetTicks();
					}
					break;
				}
				case PODCAST_CTX_REMOVE_DOWNLOAD: {
					int qc = 0;
					PodcastDownloadItem* queue = Podcast_getDownloadQueue(&qc);
					if (podcast_queue_selected >= 0 && podcast_queue_selected < qc) {
						PodcastDownloadItem* sel = &queue[podcast_queue_selected];
						if (Podcast_cancelEpisodeDownload(sel->feed_url, sel->episode_guid) == 0) {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Download removed");
						} else {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Remove failed");
						}
						podcast_toast_time = SDL_GetTicks();
						int new_count = 0;
						Podcast_getDownloadQueue(&new_count);
						if (podcast_queue_selected >= new_count && new_count > 0) {
							podcast_queue_selected = new_count - 1;
						}
						Podcast_clearTitleScroll();
					}
					break;
				}
				}
				dirty = 1;
			}
			if (global.input_consumed) {
				if (global.dirty)
					dirty = 1;
				GFX_sync();
				continue;
			}
		}

		// SELECT on the list pages: screen off while audio plays (the playing
		// page has its own screen-off handling)
		if (state != PODCAST_INTERNAL_PLAYING && state != PODCAST_INTERNAL_SEEKING &&
			ModuleCommon_screenOffOnSelect(screen)) {
			dirty = 1;
			continue;
		}

		// =========================================
		// PODCAST MENU STATE (unified: continue listening + subscriptions)
		// =========================================
		if (state == PODCAST_INTERNAL_MENU) {
			Podcast_update();

			// Check for background refresh completion
			if (Podcast_checkRefreshCompleted()) {
				Podcast_saveSubscriptions();
				dirty = 1;
			}

			int cl_count_raw = Podcast_getContinueListeningCount();
			int cl_count = (cl_count_raw > PODCAST_CONTINUE_LISTENING_DISPLAY) ? PODCAST_CONTINUE_LISTENING_DISPLAY : cl_count_raw;
			int sub_count = Podcast_getSubscriptionCount();
			// "Downloads" item at the bottom (only visible when there are queued items)
			int dl_queue_count = 0;
			Podcast_getDownloadQueue(&dl_queue_count);
			int has_downloads_item = (dl_queue_count > 0) ? 1 : 0;
			int total = cl_count + sub_count + has_downloads_item;

			// Clamp selection if items changed (e.g. download queue emptied)
			if (podcast_menu_selected >= total && total > 0) {
				podcast_menu_selected = total - 1;
			}

			if (dl_queue_count != menu_dl_count) {
				menu_dl_count = dl_queue_count;
				dirty = 1;
			}
			if (Podcast_isTitleScrolling())
				Podcast_animateTitleScroll();
			if (Podcast_titleScrollNeedsRender())
				dirty = 1;
			if (Podcast_loadPendingThumbnails())
				dirty = 1;

			if (PAD_justRepeated(BTN_UP) && total > 0) {
				podcast_menu_selected = (podcast_menu_selected > 0) ? podcast_menu_selected - 1 : total - 1;
				Podcast_clearTitleScroll();
				dirty = 1;
			} else if (PAD_justRepeated(BTN_DOWN) && total > 0) {
				podcast_menu_selected = (podcast_menu_selected < total - 1) ? podcast_menu_selected + 1 : 0;
				Podcast_clearTitleScroll();
				dirty = 1;
			} else if (PAD_justPressed(BTN_A) && total > 0) {
				if (has_downloads_item && podcast_menu_selected == cl_count + sub_count) {
					// Downloads item — open download queue
					podcast_queue_selected = 0;
					podcast_queue_scroll = 0;
					Podcast_clearTitleScroll();
					podcast_toast_message[0] = '\0';
					UI_clearToast();
					state = PODCAST_INTERNAL_DOWNLOAD_QUEUE;
					dirty = 1;
				} else if (podcast_menu_selected < cl_count) {
					// Continue Listening item — play directly
					ContinueListeningEntry* cl_entry = Podcast_getContinueListening(podcast_menu_selected);
					if (cl_entry) {
						int fi = Podcast_findFeedIndex(cl_entry->feed_url);
						if (fi >= 0) {
							PodcastFeed* feed = Podcast_getSubscription(fi);
							// Find episode index by guid
							int ep_idx = -1;
							if (feed) {
								for (int e = 0; e < feed->episode_count; e++) {
									PodcastEpisode ep;
									if (Podcast_getEpisode(fi, e, &ep) && strcmp(ep.guid, cl_entry->episode_guid) == 0) {
										ep_idx = e;
										break;
									}
								}
							}
							if (feed && ep_idx >= 0 && Podcast_episodeFileExists(feed, ep_idx)) {
								podcast_current_feed_index = fi;
								podcast_current_episode_index = ep_idx;
								int load_result = load_podcast_episode(feed, ep_idx);
								if (load_result >= 0) {
									Podcast_clearTitleScroll();
									ModuleCommon_recordInputTime();
									if (load_result == 1) {
										state = PODCAST_INTERNAL_SEEKING;
									} else {
										MusicClient_play();
										state = PODCAST_INTERNAL_PLAYING;
									}
									// Update continue listening (move to top)
									Podcast_updateContinueListening(feed->feed_url, feed->feed_id,
																	cl_entry->episode_guid, cl_entry->episode_title,
																	feed->title, feed->artwork_url);
								} else {
									snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Failed to play");
									podcast_toast_time = SDL_GetTicks();
								}
							} else {
								snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Episode not available");
								podcast_toast_time = SDL_GetTicks();
							}
						} else {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Podcast not found");
							podcast_toast_time = SDL_GetTicks();
						}
					}
				} else {
					// Subscription item — go to episodes
					podcast_current_feed_index = podcast_menu_selected - cl_count;
					podcast_episodes_selected = 0;
					podcast_episodes_scroll = 0;
					Podcast_clearTitleScroll();
					podcast_toast_message[0] = '\0';
					UI_clearToast();
					state = PODCAST_INTERNAL_EPISODES;
				}
				dirty = 1;
			} else if (PAD_justPressed(BTN_A) && total == 0) {
				// Empty state advertises A/MANAGE. Manage/unsubscribe otherwise
				// live in the context menu (MENU tap).
				UI_listViewReset(PodcastManage_view(), PODCAST_MANAGE_COUNT, PodcastManage_view());
				podcast_toast_message[0] = '\0';
				Podcast_clearTitleScroll();
				UI_clearToast();
				state = PODCAST_INTERNAL_MANAGE;
				dirty = 1;
			} else if (PAD_justPressed(BTN_B)) {
				podcast_toast_message[0] = '\0';
				Podcast_clearTitleScroll();
				UI_clearToast();
				if (MusicClient_isPodcastActive() || Podcast_isDownloading()) {
					Podcast_saveSubscriptions();
				} else {
					Podcast_cleanupCatalog();
				}
				return MODULE_EXIT_TO_MENU;
			}
		}
		// =========================================
		// MANAGE STATE
		// =========================================
		else if (state == PODCAST_INTERNAL_MANAGE) {
			Podcast_update();

			// The ListView owns navigation; the module switches on actions.
			ListView* v = PodcastManage_view();
			ListViewAction act = UI_listViewHandleInput(v);
			if (act.type == LISTVIEW_ACTIVATED) {
				switch (act.index) {
				case PODCAST_MANAGE_SEARCH: {
					if (!Wifi_ensureConnected(screen, show_setting)) {
						strncpy(podcast_toast_message, "Internet connection required", sizeof(podcast_toast_message) - 1);
						podcast_toast_time = SDL_GetTicks();
						dirty = 1;
						break;
					}
					char* query = UIKeyboard_openEx("Search podcasts", NULL, "Search");
					PAD_poll();
					PAD_reset();
					SDL_Delay(100);
					PAD_poll();
					PAD_reset();
					if (query && query[0]) {
						strncpy(podcast_search_query, query, sizeof(podcast_search_query) - 1);
						Podcast_startSearch(podcast_search_query);
						podcast_fetch_pending = true;
						UI_richListViewReset(PodcastSearch_view(), 0, NULL);
						podcast_toast_message[0] = '\0';
						state = PODCAST_INTERNAL_SEARCH_RESULTS;
					}
					if (query)
						free(query);
					dirty = 1;
					break;
				}
				case PODCAST_MANAGE_TOP_SHOWS:
					if (!Wifi_ensureConnected(screen, show_setting)) {
						strncpy(podcast_toast_message, "Internet connection required", sizeof(podcast_toast_message) - 1);
						podcast_toast_time = SDL_GetTicks();
						dirty = 1;
						break;
					}
					Podcast_loadCharts(NULL);
					podcast_fetch_pending = true;
					UI_richListViewReset(PodcastTopShows_view(), 0, NULL);
					podcast_toast_message[0] = '\0';
					state = PODCAST_INTERNAL_TOP_SHOWS;
					dirty = 1;
					break;
				}
			} else if (act.type == LISTVIEW_BACK) {
				podcast_toast_message[0] = '\0';
				UI_clearToast();
				state = PODCAST_INTERNAL_MENU;
				dirty = 1;
			}
			if (UI_listViewBusy(v))
				dirty = 1;
		}
		// =========================================
		// TOP SHOWS STATE
		// =========================================
		else if (state == PODCAST_INTERNAL_TOP_SHOWS) {
			Podcast_update();
			const PodcastChartsStatus* chart_status = Podcast_getChartsStatus();
			// redraw while the fetch runs and once when it ends, even one that ended before a frame saw it loading
			if (chart_status->loading) {
				dirty = 1;
			} else if (podcast_fetch_pending) {
				podcast_fetch_pending = false;
				dirty = 1;
			}
			UIRichListView* v = PodcastTopShows_view();

			if (!chart_status->loading) {
				int count = v->count;
				ListViewAction act = UI_richListViewHandleInput(v);
				int sel = v->selected;
				if (act.type == LISTVIEW_ACTIVATED) {
					PodcastChartItem* items = Podcast_getTopShows(&count);
					if (sel < count) {
						bool already_subscribed = Podcast_isSubscribedByItunesId(items[sel].itunes_id);
						if (already_subscribed) {
							int sub_count = 0;
							PodcastFeed* feeds = Podcast_getSubscriptions(&sub_count);
							for (int si = 0; si < sub_count; si++) {
								if (feeds[si].itunes_id[0] && strcmp(feeds[si].itunes_id, items[sel].itunes_id) == 0) {
									confirm_unsubscribe(screen, si, items[sel].title);
									break;
								}
							}
						} else {
							ScrollText_clear(&v->marquee_state);
							Podcast_clearTitleScroll();
							subscribe(screen, "", items[sel].itunes_id);
						}
					}
					dirty = 1;
				}
			}

			if (UI_richListViewBusy(v) || UIPodcast_showArtPending())
				dirty = 1;

			if (PAD_justPressed(BTN_B)) {
				ScrollText_clear(&v->marquee_state);
				Podcast_clearTitleScroll();
				podcast_toast_message[0] = '\0';
				UI_clearToast();
				state = PODCAST_INTERNAL_MANAGE;
				dirty = 1;
			}
		}
		// =========================================
		// SEARCH RESULTS STATE
		// =========================================
		else if (state == PODCAST_INTERNAL_SEARCH_RESULTS) {
			Podcast_update();
			const PodcastSearchStatus* search_status = Podcast_getSearchStatus();
			if (search_status->searching) {
				dirty = 1;
			} else if (podcast_fetch_pending) {
				podcast_fetch_pending = false;
				dirty = 1;
			}
			UIRichListView* v = PodcastSearch_view();

			if (!search_status->searching) {
				int count = v->count;
				ListViewAction act = UI_richListViewHandleInput(v);
				int sel = v->selected;
				if (act.type == LISTVIEW_ACTIVATED) {
					PodcastSearchResult* results = Podcast_getSearchResults(&count);
					if (sel < count) {
						bool already_subscribed = results[sel].feed_url[0] &&
												  Podcast_isSubscribed(results[sel].feed_url);
						if (already_subscribed) {
							int sub_count = 0;
							PodcastFeed* feeds = Podcast_getSubscriptions(&sub_count);
							for (int si = 0; si < sub_count; si++) {
								if (strcmp(feeds[si].feed_url, results[sel].feed_url) == 0) {
									confirm_unsubscribe(screen, si, results[sel].title);
									break;
								}
							}
						} else {
							ScrollText_clear(&v->marquee_state);
							Podcast_clearTitleScroll();
							subscribe(screen, results[sel].feed_url, results[sel].itunes_id);
						}
					}
					dirty = 1;
				}
			}

			if (UI_richListViewBusy(v) || UIPodcast_showArtPending())
				dirty = 1;

			if (PAD_justPressed(BTN_B)) {
				ScrollText_clear(&v->marquee_state);
				Podcast_clearTitleScroll();
				Podcast_cancelSearch();
				podcast_toast_message[0] = '\0';
				UI_clearToast();
				state = PODCAST_INTERNAL_MANAGE;
				dirty = 1;
			}
		}
		// =========================================
		// EPISODES STATE
		// =========================================
		else if (state == PODCAST_INTERNAL_EPISODES) {
			PodcastFeed* feed = Podcast_getSubscription(podcast_current_feed_index);
			int count = feed ? feed->episode_count : 0;

			// Check if refresh just completed
			if (Podcast_checkRefreshCompleted()) {
				feed = Podcast_getSubscription(podcast_current_feed_index);
				count = feed ? feed->episode_count : 0;
				Podcast_invalidateEpisodeCache();
				if (feed && feed->new_episode_count > 0) {
					snprintf(podcast_toast_message, sizeof(podcast_toast_message),
							 "%d new episode%s found!", feed->new_episode_count,
							 feed->new_episode_count > 1 ? "s" : "");
				} else {
					snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Already up to date");
				}
				podcast_toast_time = SDL_GetTicks();
				Podcast_saveSubscriptions();
				dirty = 1;
			}

			if (download_view_changed())
				dirty = 1;

			if (Podcast_isTitleScrolling())
				Podcast_animateTitleScroll();
			if (Podcast_titleScrollNeedsRender())
				dirty = 1;

			if (PAD_justRepeated(BTN_UP) && count > 0) {
				podcast_episodes_selected = (podcast_episodes_selected > 0) ? podcast_episodes_selected - 1 : count - 1;
				Podcast_clearTitleScroll();
				dirty = 1;
			} else if (PAD_justRepeated(BTN_DOWN) && count > 0) {
				podcast_episodes_selected = (podcast_episodes_selected < count - 1) ? podcast_episodes_selected + 1 : 0;
				Podcast_clearTitleScroll();
				dirty = 1;
			} else if (PAD_justPressed(BTN_A) && count > 0 && feed) {
				podcast_current_episode_index = podcast_episodes_selected;
				PodcastEpisode ep;

				if (Podcast_getEpisode(podcast_current_feed_index, podcast_current_episode_index, &ep)) {
					int dl_progress = 0;
					int dl_status = Podcast_getEpisodeDownloadStatus(feed->feed_url, ep.guid, &dl_progress);

					if (dl_status == PODCAST_DOWNLOAD_DOWNLOADING || dl_status == PODCAST_DOWNLOAD_PENDING) {
						// Cancel download
						if (Podcast_cancelEpisodeDownload(feed->feed_url, ep.guid) == 0) {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Download cancelled");
						} else {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Cancel failed");
						}
						podcast_toast_time = SDL_GetTicks();
					} else if (Podcast_episodeFileExists(feed, podcast_current_episode_index)) {
						int load_result = load_podcast_episode(feed, podcast_current_episode_index);
						if (load_result >= 0) {
							// Clear new flag only when actually playing
							Podcast_clearNewFlag(podcast_current_feed_index, podcast_current_episode_index);
							Podcast_clearTitleScroll();
							ModuleCommon_recordInputTime();
							// Update continue listening
							Podcast_updateContinueListening(feed->feed_url, feed->feed_id,
															ep.guid, ep.title, feed->title, feed->artwork_url);
							if (load_result == 1) {
								// Has saved progress — seeking, show player UI while waiting
								state = PODCAST_INTERNAL_SEEKING;
							} else {
								// No saved progress — play immediately
								MusicClient_play();
								state = PODCAST_INTERNAL_PLAYING;
							}
						} else {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Failed to play");
							podcast_toast_time = SDL_GetTicks();
						}
					} else {
						if (!Wifi_ensureConnected(screen, show_setting)) {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "No network connection");
							podcast_toast_time = SDL_GetTicks();
						} else if (Podcast_queueDownload(feed, podcast_current_episode_index) == 0) {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Downloading...");
							podcast_toast_time = SDL_GetTicks();
						} else {
							snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Download failed");
							podcast_toast_time = SDL_GetTicks();
						}
					}
				}
				dirty = 1;
			} else if (PAD_justPressed(BTN_B)) {
				Podcast_clearTitleScroll();
				podcast_toast_message[0] = '\0';
				UI_clearToast();
				state = PODCAST_INTERNAL_MENU;
				dirty = 1;
			}
		}
		// =========================================
		// DOWNLOAD QUEUE STATE
		// =========================================
		else if (state == PODCAST_INTERNAL_DOWNLOAD_QUEUE) {
			static int prev_queue_count = -1;
			int queue_count = 0;
			Podcast_getDownloadQueue(&queue_count);

			// Detect items removed by background download thread
			if (prev_queue_count >= 0 && queue_count < prev_queue_count) {
				Podcast_clearTitleScroll();
				if (podcast_queue_selected >= queue_count && queue_count > 0) {
					podcast_queue_selected = queue_count - 1;
				}
				dirty = 1;
			}
			prev_queue_count = queue_count;

			if (download_view_changed())
				dirty = 1;

			if (Podcast_isTitleScrolling())
				Podcast_animateTitleScroll();
			if (Podcast_titleScrollNeedsRender())
				dirty = 1;

			if (PAD_justRepeated(BTN_UP) && queue_count > 0) {
				podcast_queue_selected = (podcast_queue_selected > 0) ? podcast_queue_selected - 1 : queue_count - 1;
				Podcast_clearTitleScroll();
				dirty = 1;
			} else if (PAD_justRepeated(BTN_DOWN) && queue_count > 0) {
				podcast_queue_selected = (podcast_queue_selected < queue_count - 1) ? podcast_queue_selected + 1 : 0;
				Podcast_clearTitleScroll();
				dirty = 1;
			} else if (PAD_justPressed(BTN_B)) {
				Podcast_clearTitleScroll();
				podcast_toast_message[0] = '\0';
				UI_clearToast();
				state = PODCAST_INTERNAL_MENU;
				dirty = 1;
			}

		}
		// =========================================
		// SEEKING STATE (resuming to saved position)
		// =========================================
		else if (state == PODCAST_INTERNAL_SEEKING) {
			ModuleCommon_setAutosleepDisabled(true);

			if (MusicClient_play() == 0) {
				// The owner applies any saved position before starting playback.
				UI_renderToast(screen, "", 0); // Clear the "Resuming..." toast
				ModuleCommon_recordInputTime();
				state = PODCAST_INTERNAL_PLAYING;
				dirty = 1;
			} else if (PAD_justPressed(BTN_B)) {
				// Cancel seeking — stop and go back
				return_to_episodes(&state, &dirty);
				continue;
			}

			dirty = 1; // Keep refreshing to show seeking status
		}
		// =========================================
		// PLAYING STATE
		// =========================================
		else if (state == PODCAST_INTERNAL_PLAYING) {
			ModuleCommon_setAutosleepDisabled(true);

			// Screen off hint or screen off: A still toggles play/pause
			// (the waking frame ends here so its A press doesn't also toggle)
			if (screen_off || ModuleCommon_isScreenOffHintActive()) {
				DarkScreenAction action = ModuleCommon_handleDarkScreenInput(screen, &screen_off);
				if (action == DARK_SCREEN_WAKE)
					dirty = 1;
				else if (action == DARK_SCREEN_TOGGLE)
					toggle_podcast_playback();
				if (ModuleCommon_processScreenOffHintTimeout()) {
					screen_off = true;
					GFX_clear(screen);
					GFX_flip(screen);
				}
				// Poll async search/charts completion
				Podcast_update();
				GFX_sync();
				continue;
			} else {
				// START tap: leave the app and keep the episode playing (the quit
				// modal's "Yes"). Polled every frame so Start + Vol is never a tap.
				if (PAD_tappedStart(SDL_GetTicks())) {
					Podcast_cleanupCatalog();
					return MODULE_EXIT_QUIT;
				}

				if (PAD_justPressed(BTN_A)) {
					toggle_podcast_playback();
					ModuleCommon_recordInputTime();
					dirty = 1;
				} else if (PAD_justPressed(BTN_B)) {
					if (MusicClient_snapshot()->state == MUSIC_STATE_PLAYING) {
						// Playing — let audio continue in background
						Podcast_clearArtwork();
						GFX_clearLayers(LAYER_SCROLLTEXT);
						PLAT_clearLayers(LAYER_BUFFER);
						PLAT_clearLayers(LAYER_PODCAST_PROGRESS);
						PLAT_GPU_Flip();
						podcast_episodes_selected = podcast_current_episode_index;
						state = PODCAST_INTERNAL_EPISODES;
						dirty = 1;
					} else {
						// Paused — stop and go back normally
						return_to_episodes(&state, &dirty);
						continue;
					}
				} else if (PAD_tappedSelect(SDL_GetTicks())) {
					ModuleCommon_startScreenOffHint();
					clear_and_show_screen_off_hint(screen);
					continue;
				} else if (PAD_justRepeated(BTN_LEFT)) {
					int pos_ms = MusicClient_position();
					MusicClient_seek(pos_ms - 10000 < 0 ? 0 : pos_ms - 10000);
					ModuleCommon_recordInputTime();
					dirty = 1;
				} else if (PAD_justRepeated(BTN_RIGHT)) {
					int pos_ms = MusicClient_position();
					int dur_ms = MusicClient_duration();
					MusicClient_seek(pos_ms + 30000 > dur_ms ? dur_ms : pos_ms + 30000);
					ModuleCommon_recordInputTime();
					dirty = 1;
				} else if (PAD_justPressed(BTN_UP)) {
					float speed = MusicClient_speed();
					speed += 0.25f;
					if (speed > 2.0f)
						speed = 2.0f;
					if (MusicClient_setSpeed(speed) == 0) {
						snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Speed: %gx", speed);
						podcast_toast_time = SDL_GetTicks();
					}
					ModuleCommon_recordInputTime();
					dirty = 1;
				} else if (PAD_justPressed(BTN_DOWN)) {
					float speed = MusicClient_speed();
					speed -= 0.25f;
					if (speed < 0.5f)
						speed = 0.5f;
					if (MusicClient_setSpeed(speed) == 0) {
						snprintf(podcast_toast_message, sizeof(podcast_toast_message), "Speed: %gx", speed);
						podcast_toast_time = SDL_GetTicks();
					}
					ModuleCommon_recordInputTime();
					dirty = 1;
				}

				Podcast_update();
				if (Podcast_isTitleScrolling())
					Podcast_animateTitleScroll();
				if (Podcast_titleScrollNeedsRender())
					dirty = 1;
				// The episode artwork downloads in the background and is
				// drawn once it lands on disk.
				if (UIPodcast_artworkLanded())
					dirty = 1;

				// Progress persistence and completion belong to the owner. The UI
				// only follows its stopped snapshot and refreshes its catalog cache.
				if (MusicClient_snapshot()->state == MUSIC_STATE_STOPPED) {
					Podcast_reloadProgress();
					return_to_episodes(&state, &dirty);
					continue;
				}

				// GPU progress bar update (updates every second without full redraw)
				if (PodcastProgress_needsRefresh()) {
					PodcastProgress_renderGPU();
				}

				// Auto screen-off
				if (MusicClient_isPodcastActive() && ModuleCommon_checkAutoScreenOffTimeout()) {
					clear_and_show_screen_off_hint(screen);
					continue;
				}
			}
		}

		// Handle power management
		if (!screen_off && !ModuleCommon_isScreenOffHintActive()) {
			ModuleCommon_PWR_update(&dirty, &show_setting);
		}

		UI_tickToast(podcast_toast_message, podcast_toast_time, &dirty);

		// Render
		if ((dirty || (state == PODCAST_INTERNAL_MANAGE && UI_listViewBusy(PodcastManage_view()))) && !screen_off) {
			if (ModuleCommon_isScreenOffHintActive()) {
				GFX_clear(screen);
				render_screen_off_hint(screen);
			} else {
				switch (state) {
				case PODCAST_INTERNAL_MENU:
					render_podcast_main_page(screen, show_setting, podcast_menu_selected, &podcast_menu_scroll,
											 podcast_toast_message, podcast_toast_time);
					break;
				case PODCAST_INTERNAL_MANAGE:
					render_podcast_manage(screen, show_setting, Podcast_getSubscriptionCount(),
										  podcast_toast_message, podcast_toast_time);
					break;
				case PODCAST_INTERNAL_TOP_SHOWS:
					render_podcast_top_shows(screen, show_setting, podcast_toast_message, podcast_toast_time);
					break;
				case PODCAST_INTERNAL_SEARCH_RESULTS:
					render_podcast_search_results(screen, show_setting, podcast_toast_message, podcast_toast_time);
					break;
				case PODCAST_INTERNAL_EPISODES:
					render_podcast_episodes(screen, show_setting, podcast_current_feed_index, podcast_episodes_selected,
											&podcast_episodes_scroll, podcast_toast_message, podcast_toast_time);
					break;
				case PODCAST_INTERNAL_SEEKING:
					render_podcast_playing(screen, show_setting, podcast_current_feed_index, podcast_current_episode_index);
					// Overlay "Resuming..." text
					{
						PodcastEpisode seek_ep;
						int have_seek_ep = Podcast_getEpisode(podcast_current_feed_index, podcast_current_episode_index, &seek_ep);
						char seek_msg[64];
						if (have_seek_ep && seek_ep.progress_sec > 0) {
							int m = seek_ep.progress_sec / 60;
							int s = seek_ep.progress_sec % 60;
							snprintf(seek_msg, sizeof(seek_msg), "Resuming at %d:%02d...", m, s);
						} else {
							snprintf(seek_msg, sizeof(seek_msg), "Resuming...");
						}
						UI_renderToast(screen, seek_msg, SDL_GetTicks());
					}
					break;
				case PODCAST_INTERNAL_PLAYING:
					render_podcast_playing(screen, show_setting, podcast_current_feed_index, podcast_current_episode_index);
					break;
				case PODCAST_INTERNAL_DOWNLOAD_QUEUE:
					render_podcast_download_queue(screen, show_setting, podcast_queue_selected, &podcast_queue_scroll,
												  podcast_toast_message, podcast_toast_time);
					break;
				}
			}

			GFX_flip(screen);
			dirty = 0;
		} else if (!screen_off) {
			if (state == PODCAST_INTERNAL_MANAGE)
				UI_listViewTickIdle(PodcastManage_view());
			else if (state == PODCAST_INTERNAL_TOP_SHOWS)
				UI_richListViewTickIdle(PodcastTopShows_view());
			else if (state == PODCAST_INTERNAL_SEARCH_RESULTS)
				UI_richListViewTickIdle(PodcastSearch_view());
			GFX_sync();
		}
	}
}
