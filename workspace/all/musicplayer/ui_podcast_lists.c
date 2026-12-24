// The podcast lists: the main page, Manage Podcasts, Top Shows and Search Results.
#include <stdio.h>

#include "platform.h"
#include "../common/defines.h"
#include "../common/api.h"
#include "../common/sdl.h"
#include "../common/ui/ui_buttonhintbar.h"
#include "../common/ui/ui_emptystate.h"
#include "../common/ui/ui_list.h"
#include "ui_list_rich.h"
#include "../common/ui/ui_listview.h"
#include "../common/ui/ui_loadingoverlay.h"
#include "../common/ui/ui_menubar.h"
#include "../common/ui/ui_richlistview.h"
#include "../common/ui/ui_toast.h"
#include "podcast.h"
#include "ui_podcast.h"
#include "ui_podcast_internal.h"

// Management menu item labels (opened from the context menu)
static const char* podcast_manage_items[] = {
	"Search",
	"Top Shows"};

// --- Section header helper ---
static void render_section_header(SDL_Surface* screen, const char* text, int y) {
	SDL_Surface* surf = GFX_renderText(font.small, text, COLOR_GRAY);
	if (surf) {
		SDL_BlitSurface(surf, NULL, screen, &(SDL_Rect){UI_listTextX(), y});
		SDL_FreeSurface(surf);
	}
}

// --- Rich list item renderer (artwork + title + subtitle using rich pill) ---
// Generic: works for subscriptions, search results, top shows
// Thumbnails are memory-cache only (non-blocking). Lazy loading done by caller.
static ListItemRichPos render_rich_list_item(SDL_Surface* screen, ListLayout* layout,
											 const char* title, const char* subtitle,
											 const char* feed_id, const char* itunes_id,
											 int y, bool selected, int extra_subtitle_width) {
	char truncated[256];

	// Check memory cache only (non-blocking)
	const char* cache_key = (feed_id && feed_id[0]) ? feed_id : (itunes_id && itunes_id[0]) ? itunes_id
																							: NULL;
	SDL_Surface* thumb = cache_key ? find_cached_thumbnail(cache_key) : NULL;
	bool has_image = (thumb != NULL);

	ListItemRichPos pos = UI_renderListItemPillRich(screen, layout, title, subtitle, truncated, y, selected, has_image, extra_subtitle_width);

	if (thumb) {
		SDL_Rect dst = {pos.image_x, pos.image_y, pos.image_size, pos.image_size};
		SDL_BlitScaled(thumb, NULL, screen, &dst);
	}

	// Title (row 1, scrollable when selected) — pass full title, not truncated
	UI_renderListItemText(screen, selected ? &podcast_title_scroll : NULL,
						  title, font.medium,
						  pos.title_x, pos.title_y, pos.text_max_width, selected);

	// Subtitle (row 2)
	if (subtitle && subtitle[0]) {
		SDL_Color sub_color = selected ? UI_getListTextColor(true) : COLOR_GRAY;
		SDL_Surface* s = GFX_renderText(font.small, subtitle, sub_color);
		if (s) {
			SDL_Rect src = {0, 0, s->w > pos.text_max_width ? pos.text_max_width : s->w, s->h};
			SDL_BlitSurface(s, &src, screen, &(SDL_Rect){pos.subtitle_x, pos.subtitle_y});
			SDL_FreeSurface(s);
		}
	}

	return pos;
}

// Render redesigned podcast main page (continue listening + subscriptions with artwork)
void render_podcast_main_page(SDL_Surface* screen, MusicIndicatorType show_setting,
							  int selected, int* scroll,
							  const char* toast_message, uint32_t toast_time) {
	GFX_clear(screen);

	int hw = screen->w;

	UI_renderMenuBar(screen, "Music Player | Podcasts");

	int cl_count_raw = Podcast_getContinueListeningCount();
	int cl_count = (cl_count_raw > PODCAST_CONTINUE_LISTENING_DISPLAY) ? PODCAST_CONTINUE_LISTENING_DISPLAY : cl_count_raw;
	int sub_count = Podcast_getSubscriptionCount();
	// "Downloads" menu item at the bottom (only when queue is non-empty)
	int dl_queue_count = 0;
	Podcast_getDownloadQueue(&dl_queue_count);
	int has_downloads_item = (dl_queue_count > 0) ? 1 : 0;
	int total = cl_count + sub_count + has_downloads_item;

	// Empty state
	if (total == 0) {
		UI_renderEmptyStateButtons(screen, "No podcasts subscribed", "Press A to manage podcasts", (char*[]){"B", "BACK", "A", "MANAGE", NULL});
		return;
	}

	// Item dimensions (both sections use rich pill height)
	int sub_item_h = SCALE1(PILL_SIZE) * 3 / 2;
	int cl_item_h = sub_item_h;
	int section_header_h = SCALE1(16);
	int section_gap = SCALE1(4); // Gap between section header and first item

	// Calculate total content height and per-item Y positions
	// We'll compute item positions in a flat array
	int item_y[PODCAST_MAX_CONTINUE_LISTENING + PODCAST_MAX_SUBSCRIPTIONS + 4]; // generous
	int content_y = 0;

	ListLayout layout = UI_calcListLayout(screen);
	ListLayout pill_layout = layout; // Keep original PILL_SIZE item_h for pill rendering
	// Start content right after page title pill (no extra margin)
	int base_y = SCALE1(PADDING + PILL_SIZE + 1);
	int hh = screen->h;
	int viewport_h = hh - base_y - SCALE1(PADDING + BUTTON_SIZE + BUTTON_MARGIN + 8);

	content_y = 0;

	// Continue Listening section
	if (cl_count > 0) {
		content_y += section_header_h + section_gap;
		for (int i = 0; i < cl_count; i++) {
			item_y[i] = content_y;
			content_y += cl_item_h;
		}
	}

	// Subscriptions section
	if (sub_count > 0) {
		if (cl_count > 0)
			content_y += SCALE1(18); // Gap between sections
		content_y += section_header_h + section_gap;
		for (int i = 0; i < sub_count; i++) {
			item_y[cl_count + i] = content_y;
			content_y += sub_item_h;
		}
	}

	// Downloads item (at the bottom)
	if (has_downloads_item) {
		if (cl_count > 0 || sub_count > 0)
			content_y += SCALE1(18); // Gap
		item_y[cl_count + sub_count] = content_y;
		content_y += sub_item_h;
	}

	int total_content_h = content_y;

	// Adjust scroll to keep selected item visible
	if (selected >= 0 && selected < total) {
		int sel_y = item_y[selected];
		int sel_h = (selected < cl_count) ? cl_item_h : sub_item_h;

		// For first item in a section, include the section header
		int sel_top = sel_y;
		if (selected == 0 && cl_count > 0) {
			sel_top = 0; // include "Continue Listening" header
		} else if (selected == cl_count && sub_count > 0) {
			sel_top = sel_y - section_header_h - section_gap;
			if (cl_count > 0)
				sel_top -= SCALE1(18); // include gap
		}

		if (sel_top - *scroll < 0) {
			*scroll = sel_top;
		} else if (sel_y + sel_h - *scroll > viewport_h) {
			*scroll = sel_y + sel_h - viewport_h;
		}
	}

	// Clamp scroll
	if (*scroll < 0)
		*scroll = 0;
	if (total_content_h > viewport_h) {
		if (*scroll > total_content_h - viewport_h)
			*scroll = total_content_h - viewport_h;
	} else {
		*scroll = 0;
	}

	// Set clip rect for list area
	SDL_Rect clip = {0, base_y, hw, viewport_h};
	SDL_SetClipRect(screen, &clip);

	int draw_offset = base_y - *scroll;

	// --- Continue Listening section ---
	int cy = 0;
	if (cl_count > 0) {
		int header_screen_y = draw_offset + cy;
		if (header_screen_y + section_header_h > base_y && header_screen_y < base_y + viewport_h) {
			render_section_header(screen, "Continue Listening", header_screen_y);
		}
		cy += section_header_h + section_gap;

		for (int i = 0; i < cl_count; i++) {
			bool is_selected = (i == selected);
			int y = draw_offset + cy;

			if (y + cl_item_h > base_y && y < base_y + viewport_h) {
				ContinueListeningEntry* entry = Podcast_getContinueListening(i);
				if (entry) {
					render_rich_list_item(screen, &pill_layout, entry->episode_title, entry->feed_title,
										  NULL, NULL, y, is_selected, 0);
				}
			}
			cy += cl_item_h;
		}
	}

	// --- Subscriptions section ---
	if (sub_count > 0) {
		if (cl_count > 0)
			cy += SCALE1(18); // Gap between sections
		int header_screen_y = draw_offset + cy;
		if (header_screen_y + section_header_h > base_y && header_screen_y < base_y + viewport_h) {
			render_section_header(screen, "Subscriptions", header_screen_y);
		}
		cy += section_header_h + section_gap;

		PodcastFeed* feeds = Podcast_getSubscriptions(NULL);
		for (int i = 0; i < sub_count; i++) {
			bool is_selected = (cl_count + i == selected);
			int y = draw_offset + cy;

			if (y + sub_item_h > base_y && y < base_y + viewport_h) {
				char ep_str[64];
				snprintf(ep_str, sizeof(ep_str), "%d Episodes", feeds[i].episode_count);

				// Pre-calculate badge width so pill can account for it
				char new_label[16];
				int badge_extra = 0;
				if (feeds[i].new_episode_count > 0) {
					snprintf(new_label, sizeof(new_label), "%d New", feeds[i].new_episode_count);
					int label_w = 0;
					GFX_measureText(font.tiny, new_label, &label_w, NULL);
					badge_extra = SCALE1(4) + label_w + SCALE1(6); // gap + text + pill padding
				}

				ListItemRichPos rpos = render_rich_list_item(screen, &pill_layout, feeds[i].title, ep_str, feeds[i].feed_id, NULL, y, is_selected, badge_extra);

				// Render "N New" badge after subtitle text
				if (feeds[i].new_episode_count > 0) {
					int sub_tw = 0;
					GFX_measureText(font.small, ep_str, &sub_tw, NULL);
					int small_h = TTF_FontHeight(font.small);

					SDL_Surface* new_surf = GFX_renderText(font.tiny, new_label, COLOR_WHITE);
					if (new_surf) {
						int badge_h = new_surf->h + SCALE1(2);
						int badge_w = new_surf->w + SCALE1(6);
						int badge_x = rpos.subtitle_x + sub_tw + SCALE1(4);
						int badge_y = rpos.subtitle_y + (small_h - badge_h) / 2;
						SDL_Rect bg = {badge_x, badge_y, badge_w, badge_h};
						GFX_fillRectColor(screen, &bg, THEME_COLOR2);
						SDL_BlitSurface(new_surf, NULL, screen,
										&(SDL_Rect){badge_x + SCALE1(3), badge_y + SCALE1(1)});
						SDL_FreeSurface(new_surf);
					}
				}
			}
			cy += sub_item_h;
		}
	}

	// --- Downloads item ---
	if (has_downloads_item) {
		if (cl_count > 0 || sub_count > 0)
			cy += SCALE1(18); // Gap
		int dl_idx = cl_count + sub_count;
		bool dl_selected = (dl_idx == selected);
		int y = draw_offset + cy;

		if (y + sub_item_h > base_y && y < base_y + viewport_h) {
			char dl_subtitle[64];
			snprintf(dl_subtitle, sizeof(dl_subtitle), "%d Episode%s", dl_queue_count, dl_queue_count != 1 ? "s" : "");

			char truncated_dl[256];
			ListItemBadgedPos pos = UI_renderListItemPillBadged(screen, &pill_layout, font.medium, font.small, font.tiny, "Downloads", dl_subtitle, truncated_dl, y, dl_selected, 0, 0);

			UI_renderListItemText(screen, dl_selected ? &podcast_title_scroll : NULL,
								  "Downloads", font.medium,
								  pos.text_x, pos.text_y, pos.text_max_width, dl_selected);

			SDL_Surface* sub_surf = GFX_renderText(font.small, dl_subtitle,
												   dl_selected ? UI_getListTextColor(true) : COLOR_GRAY);
			if (sub_surf) {
				int avail_w = pos.text_max_width;
				SDL_Rect src = {0, 0, sub_surf->w > avail_w ? avail_w : sub_surf->w, sub_surf->h};
				SDL_BlitSurface(sub_surf, &src, screen, &(SDL_Rect){pos.subtitle_x, pos.subtitle_y});
				SDL_FreeSurface(sub_surf);
			}
		}
		cy += sub_item_h;
	}

	SDL_SetClipRect(screen, NULL);

	// Button hints — context dependent
	if (has_downloads_item && selected == cl_count + sub_count) {
		// Downloads item selected
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "OPEN", NULL});
	} else if (selected < cl_count) {
		// Continue listening item selected
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "PLAY", NULL});
	} else {
		// Subscription item selected
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "SELECT", NULL});
	}

	// Toast
	UI_renderToast(screen, toast_message, toast_time);
}

static ListView podcast_manage_view;

ListView* PodcastManage_view(void) {
	return &podcast_manage_view;
}

static void podcast_manage_get_row(void* ctx, int i, bool selected, ListViewRow* out) {
	(void)ctx;
	(void)selected;
	out->label = podcast_manage_items[i];
}

// Render the podcast management menu (opened from the context menu)
void render_podcast_manage(SDL_Surface* screen, MusicIndicatorType show_setting,
						   int subscription_count,
						   const char* toast_message, uint32_t toast_time) {
	(void)show_setting;
	(void)subscription_count;
	GFX_clear(screen);

	UI_renderMenuBar(screen, "Music Player | Manage Podcasts");

	ListView* v = &podcast_manage_view;
	v->title = NULL; // menu bar drawn above (caller-owned chrome)
	v->font = font.large;
	v->count = PODCAST_MANAGE_COUNT;
	v->get_row = podcast_manage_get_row;
	v->list_id = v;
	v->hint_pairs = (char*[]){"B", "BACK", "A", "SELECT", NULL};
	UI_listViewRender(v, screen);

	UI_renderToast(screen, toast_message, toast_time);
}

// --- Top Shows and Search Results: thumbnail rows of shows to subscribe to ---

static UIRichListView top_shows_view = {.ellipsis = true, .glide = true, .marquee = true};
static UIRichListView search_view = {.ellipsis = true, .glide = true, .marquee = true};

// The row's artwork if it is already decoded; render_show_list fetches the visible rows' a frame at a time.
static void top_show_row(void* ctx, int i, UIRichListRow* out) {
	PodcastChartItem* item = &((PodcastChartItem*)ctx)[i];
	out->title = item->title;
	out->spans[0] = (UIRichSpan){item->author, COLOR_GRAY};
	out->thumb = item->itunes_id[0] ? find_cached_thumbnail(item->itunes_id) : NULL;
}

static void search_result_row(void* ctx, int i, UIRichListRow* out) {
	PodcastSearchResult* result = &((PodcastSearchResult*)ctx)[i];
	out->title = result->title;
	out->spans[0] = (UIRichSpan){result->author, COLOR_GRAY};
	out->thumb = result->itunes_id[0] ? find_cached_thumbnail(result->itunes_id) : NULL;
}

UIRichListView* PodcastTopShows_view(void) {
	UIRichListView* v = &top_shows_view;
	int count = 0;
	PodcastChartItem* items = Podcast_getTopShows(&count);
	v->get_row = top_show_row;
	v->ctx = items;
	v->list_id = items;
	v->count = count;
	return v;
}

UIRichListView* PodcastSearch_view(void) {
	UIRichListView* v = &search_view;
	int count = 0;
	PodcastSearchResult* results = Podcast_getSearchResults(&count);
	v->get_row = search_result_row;
	v->ctx = results;
	v->list_id = results;
	v->count = count;
	return v;
}

static void render_show_list(SDL_Surface* screen, UIRichListView* v, bool subscribed,
							 const char* toast_message, uint32_t toast_time) {
	char* hints[] = {"B", "BACK", "A", subscribed ? "UNSUBSCRIBE" : "SUBSCRIBE", NULL};
	v->hint_pairs = hints;
	UI_richListViewRender(v, screen);
	v->hint_pairs = NULL;

	UI_renderToast(screen, toast_message, toast_time);
}

// Render Top Shows list
void render_podcast_top_shows(SDL_Surface* screen, MusicIndicatorType show_setting,
							  const char* toast_message, uint32_t toast_time) {
	(void)show_setting;
	GFX_clear(screen);

	UI_renderMenuBar(screen, "Music Player | Top Shows");

	const PodcastChartsStatus* status = Podcast_getChartsStatus();

	// Loading state
	if (status->loading) {
		UI_renderLoadingOverlay(screen, "Loading...", NULL);
		return;
	}

	UIRichListView* v = PodcastTopShows_view();
	PodcastChartItem* items = v->ctx;

	// Empty state
	if (v->count == 0) {
		const char* msg = status->error_message[0] ? status->error_message : "No shows available";
		UI_renderEmptyState(screen, msg, NULL, NULL);
		v->input_pending = false; // the list isn't drawn, so nothing else clears it: the page would never idle
		return;
	}

	bool subscribed = v->selected < v->count && items[v->selected].itunes_id[0] &&
					  Podcast_isSubscribedByItunesId(items[v->selected].itunes_id);
	render_show_list(screen, v, subscribed, toast_message, toast_time);

	// Lazy fetch: fetch one uncached artwork per frame for visible items
	int thumb_size = UI_richListViewThumbSize(v->style, screen);
	int rows = UI_richListViewPageRows(v->style, screen);
	for (int i = v->scroll; i < v->scroll + rows && i < v->count; i++) {
		if (artwork_fetch_one(items[i].itunes_id, items[i].artwork_url, thumb_size))
			break;
	}
}

// Render search results
void render_podcast_search_results(SDL_Surface* screen, MusicIndicatorType show_setting,
								   const char* toast_message, uint32_t toast_time) {
	(void)show_setting;
	GFX_clear(screen);

	UI_renderMenuBar(screen, "Music Player | Search Results");

	const PodcastSearchStatus* status = Podcast_getSearchStatus();

	// Searching state
	if (status->searching) {
		UI_renderLoadingOverlay(screen, "Searching...", NULL);
		return;
	}

	UIRichListView* v = PodcastSearch_view();
	PodcastSearchResult* results = v->ctx;

	// Empty/error state
	if (v->count == 0) {
		const char* msg = status->error_message[0] ? status->error_message : "No results found";
		UI_renderEmptyState(screen, msg, NULL, NULL);
		v->input_pending = false; // the list isn't drawn, so nothing else clears it: the page would never idle
		return;
	}

	bool subscribed = v->selected < v->count && results[v->selected].feed_url[0] &&
					  Podcast_isSubscribed(results[v->selected].feed_url);
	render_show_list(screen, v, subscribed, toast_message, toast_time);

	// Lazy fetch: fetch one uncached artwork per frame for visible items
	int thumb_size = UI_richListViewThumbSize(v->style, screen);
	int rows = UI_richListViewPageRows(v->style, screen);
	for (int i = v->scroll; i < v->scroll + rows && i < v->count; i++) {
		if (artwork_fetch_one(results[i].itunes_id, results[i].artwork_url, thumb_size))
			break;
	}
}
