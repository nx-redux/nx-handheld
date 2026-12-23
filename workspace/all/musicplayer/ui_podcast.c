// The podcast download queue page and the title scroll state every podcast page shares.
#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "../common/defines.h"
#include "../common/api.h"
#include "../common/sdl.h"
#include "../common/ui/ui_buttonhintbar.h"
#include "../common/ui/ui_emptystate.h"
#include "../common/ui/ui_list.h"
#include "ui_list_layout.h"
#include "ui_list_rich.h"
#include "../common/ui/ui_menubar.h"
#include "../common/ui/ui_toast.h"
#include "music_client.h"
#include "podcast.h"
#include "ui_podcast.h"
#include "ui_podcast_internal.h"

// Scroll state for selected item title in lists
ScrollTextState podcast_title_scroll = {0};

// Scroll state for playing screen episode title
ScrollTextState podcast_playing_title_scroll = {0};

// Format download speed for display
static void format_speed(char* buf, int buf_size, int bytes_per_sec) {
	if (bytes_per_sec <= 0) {
		snprintf(buf, buf_size, "0 B/s");
	} else if (bytes_per_sec < 1024) {
		snprintf(buf, buf_size, "%d B/s", bytes_per_sec);
	} else if (bytes_per_sec < 1024 * 1024) {
		snprintf(buf, buf_size, "%.1f KB/s", bytes_per_sec / 1024.0);
	} else {
		snprintf(buf, buf_size, "%.1f MB/s", bytes_per_sec / (1024.0 * 1024.0));
	}
}

// Format ETA for display
static void format_eta(char* buf, int buf_size, int seconds) {
	if (seconds <= 0) {
		buf[0] = '\0';
	} else if (seconds < 60) {
		snprintf(buf, buf_size, "%ds", seconds);
	} else if (seconds < 3600) {
		snprintf(buf, buf_size, "%dm%ds", seconds / 60, seconds % 60);
	} else {
		snprintf(buf, buf_size, "%dh%dm", seconds / 3600, (seconds % 3600) / 60);
	}
}

// Render download queue view
void render_podcast_download_queue(SDL_Surface* screen, MusicIndicatorType show_setting,
								   int selected, int* scroll,
								   const char* toast_message, uint32_t toast_time) {
	GFX_clear(screen);

	char truncated[256];

	// Snapshot the queue under the lock (don't iterate the live array while the
	// download thread compacts it).
	static PodcastDownloadItem queue_snap[PODCAST_MAX_DOWNLOAD_QUEUE];
	int queue_count = Podcast_copyDownloadQueue(queue_snap, PODCAST_MAX_DOWNLOAD_QUEUE);
	PodcastDownloadItem* queue = queue_snap;
	const PodcastDownloadProgress* progress = Podcast_getDownloadProgress();

	// Title with completion count
	char count[32] = "";
	if (queue_count > 0)
		snprintf(count, sizeof(count), " (%d/%d)", progress->completed_count, progress->total_items);
	UI_renderMenuBarAt(screen, "Music Player | Downloads", count, NULL, -1, true, false);

	// Empty state
	if (queue_count == 0) {
		UI_renderEmptyState(screen, "No downloads", NULL, NULL);
		UI_renderToast(screen, toast_message, toast_time);
		return;
	}

	// List layout — use taller item height for two-row pills (title + subtitle)
	ListLayout layout = UI_calcListLayout(screen);
	// at most 5 rows, the block (and its margins) sized for what's drawn
	UI_listLayoutSetRowHeight(&layout, UI_listFitRowHeight(layout.avail_bottom - layout.avail_top, SCALE1(PILL_SIZE) * 3 / 2), 5);
	*scroll = UI_scrollKeepClear(selected, *scroll, layout.items_per_page, queue_count); // clear of the fades

	for (int i = 0; i < layout.items_per_page && *scroll + i < queue_count; i++) {
		int idx = *scroll + i;
		PodcastDownloadItem* item = &queue[idx];
		bool is_selected = (idx == selected);

		int y = layout.list_y + i * layout.item_h;

		// Two-layer pill with subtitle
		int badge_width = 0;
		ListItemBadgedPos pos = UI_renderListItemPillBadged(screen, &layout, font.medium, font.small, font.tiny, item->episode_title, item->feed_title, truncated, y, is_selected, badge_width, 0);

		// Title text (row 1)
		UI_renderListItemText(screen, is_selected ? &podcast_title_scroll : NULL,
							  item->episode_title, font.medium,
							  pos.text_x, pos.text_y,
							  pos.text_max_width, is_selected);

		// Subtitle (row 2) — status-dependent
		int small_h = TTF_FontHeight(font.small);
		(void)small_h;

		if (item->status == PODCAST_DOWNLOAD_DOWNLOADING) {
			// The array slot's progress_percent isn't updated during the
			// blocking download; the active item's live progress comes from the
			// stable global (matched by guid).
			int item_pct = (strcmp(item->episode_guid, progress->current_guid) == 0)
							   ? progress->current_percent
							   : item->progress_percent;

			// Progress bar + speed + ETA
			int bar_w = SCALE1(50);
			int bar_h = SCALE1(4);
			int bar_x = pos.subtitle_x;
			int bar_y = pos.subtitle_y + (TTF_FontHeight(font.small) - bar_h) / 2;

			// Bar background
			SDL_Rect bar_bg = {bar_x, bar_y, bar_w, bar_h};
			SDL_FillRect(screen, &bar_bg, SDL_MapRGB(screen->format, 60, 60, 60));

			// Bar fill
			int fill_w = (bar_w * item_pct) / 100;
			if (fill_w > 0) {
				SDL_Rect bar_fill = {bar_x, bar_y, fill_w, bar_h};
				GFX_fillRectColor(screen, &bar_fill, THEME_COLOR2);
			}

			// Speed and ETA text after bar
			char info_str[64];
			char speed_str[32];
			char eta_str[32];
			format_speed(speed_str, sizeof(speed_str), progress->speed_bps);
			format_eta(eta_str, sizeof(eta_str), progress->eta_sec);

			if (eta_str[0]) {
				snprintf(info_str, sizeof(info_str), "%d%%  %s  ETA %s",
						 item_pct, speed_str, eta_str);
			} else {
				snprintf(info_str, sizeof(info_str), "%d%%  %s",
						 item_pct, speed_str);
			}

			SDL_Surface* info_surf = GFX_renderText(font.small, info_str,
													is_selected ? UI_getListTextColor(true) : COLOR_GRAY);
			if (info_surf) {
				int info_x = bar_x + bar_w + SCALE1(6);
				int avail_w = pos.text_max_width - bar_w - SCALE1(6);
				SDL_Rect src = {0, 0, info_surf->w > avail_w ? avail_w : info_surf->w, info_surf->h};
				SDL_BlitSurface(info_surf, &src, screen,
								&(SDL_Rect){info_x, pos.subtitle_y});
				SDL_FreeSurface(info_surf);
			}
		} else if (item->status == PODCAST_DOWNLOAD_PENDING) {
			const char* label = "Queued";
			SDL_Surface* s = GFX_renderText(font.small, label,
											is_selected ? UI_getListTextColor(true) : COLOR_GRAY);
			if (s) {
				SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){pos.subtitle_x, pos.subtitle_y});
				SDL_FreeSurface(s);
			}
		} else if (item->status == PODCAST_DOWNLOAD_FAILED) {
			const char* label = "[Failed]";
			SDL_Color fail_col = is_selected ? UI_getListTextColor(true) : (SDL_Color){200, 80, 80, 255};
			if (item->retry_count > 0) {
				char fail_str[64];
				snprintf(fail_str, sizeof(fail_str), "[Failed after %d retries]", item->retry_count);
				SDL_Surface* s = GFX_renderText(font.small, fail_str, fail_col);
				if (s) {
					int avail_w = pos.text_max_width;
					SDL_Rect src = {0, 0, s->w > avail_w ? avail_w : s->w, s->h};
					SDL_BlitSurface(s, &src, screen, &(SDL_Rect){pos.subtitle_x, pos.subtitle_y});
					SDL_FreeSurface(s);
				}
			} else {
				SDL_Surface* s = GFX_renderText(font.small, label, fail_col);
				if (s) {
					SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){pos.subtitle_x, pos.subtitle_y});
					SDL_FreeSurface(s);
				}
			}
		} else if (item->status == PODCAST_DOWNLOAD_COMPLETE) {
			const char* label = "Complete";
			SDL_Color ok_col = is_selected ? UI_getListTextColor(true) : (SDL_Color){80, 200, 80, 255};
			SDL_Surface* s = GFX_renderText(font.small, label, ok_col);
			if (s) {
				SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){pos.subtitle_x, pos.subtitle_y});
				SDL_FreeSurface(s);
			}
		}
	}

	// Scroll indicators
	UI_renderScrollIndicatorsAt(screen, &layout, *scroll, layout.items_per_page, queue_count);

	char* hint_pairs[16];
	int h = 0;
	hint_pairs[h++] = "B";
	hint_pairs[h++] = "BACK";
	hint_pairs[h] = NULL;
	UI_renderButtonHintBar(screen, hint_pairs);

	// Toast notification
	UI_renderToast(screen, toast_message, toast_time);
}

// Check if podcast title is currently scrolling (list or playing screen)
bool Podcast_isTitleScrolling(void) {
	if (ScrollText_isScrolling(&podcast_title_scroll))
		return true;
	// Only scroll playing title when playing, not when paused
	if (MusicClient_snapshot()->state != MUSIC_STATE_PLAYING)
		return false;
	return ScrollText_isScrolling(&podcast_playing_title_scroll);
}

// Check if title scroll needs a render to transition from delay to active scrolling
// Returns true during the delay phase when text is wider than max_width but scrolling hasn't started
bool Podcast_titleScrollNeedsRender(void) {
	if (ScrollText_needsRender(&podcast_title_scroll))
		return true;
	if (ScrollText_needsRender(&podcast_playing_title_scroll))
		return true;
	return false;
}

// Animate podcast title scroll only (GPU mode, no screen redraw needed)
void Podcast_animateTitleScroll(void) {
	if (ScrollText_isScrolling(&podcast_title_scroll)) {
		ScrollText_animateOnly(&podcast_title_scroll);
	}
	// Only scroll playing title when playing, not when paused
	if (MusicClient_snapshot()->state != MUSIC_STATE_PLAYING)
		return;
	if (ScrollText_isScrolling(&podcast_playing_title_scroll)) {
		ScrollText_renderGPU_NoBg(&podcast_playing_title_scroll,
								  podcast_playing_title_scroll.last_font,
								  podcast_playing_title_scroll.last_color,
								  podcast_playing_title_scroll.last_x,
								  podcast_playing_title_scroll.last_y);
	}
}

// Clear podcast title scroll state (call when selection changes or leaving page)
void Podcast_clearTitleScroll(void) {
	ScrollText_clear(&podcast_title_scroll);
	GFX_clearLayers(LAYER_SCROLLTEXT);
	GFX_resetScrollText(); // Also reset NextUI's internal scroll state
	PLAT_GPU_Flip();	   // Commit the layer clearing to the display
}
