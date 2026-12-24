// The podcast episodes page: a feed's info area and its episodes.
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "platform.h"
#include "../common/defines.h"
#include "../common/utils.h"
#include "../common/api.h"
#include "../common/sdl.h"
#include "../common/ui/ui_buttonhintbar.h"
#include "../common/ui/ui_list.h"
#include "ui_list_rich.h"
#include "../common/ui/ui_menubar.h"
#include "../common/ui/ui_toast.h"
#include "mp_icons.h"
#include "podcast.h"
#include "ui_podcast.h"
#include "ui_podcast_internal.h"

// Format duration as HH:MM:SS or MM:SS; "--:--" for unknown
void format_duration(char* buf, int seconds) {
	if (seconds <= 0) {
		strcpy(buf, "--:--");
		return;
	}
	format_time(buf, seconds);
}

// Format progress/duration pair as "MM:SS/MM:SS" or "H:MM:SS/H:MM:SS"
// When hours is 0, omits hours prefix (e.g., "01:52" not "0:01:52")
static void format_duration_pair(char* buf, int progress_sec, int duration_sec) {
	int p_h = progress_sec / 3600, p_m = (progress_sec % 3600) / 60, p_s = progress_sec % 60;
	int d_h = duration_sec / 3600, d_m = (duration_sec % 3600) / 60, d_s = duration_sec % 60;
	char p_buf[16], d_buf[16];
	if (p_h > 0)
		snprintf(p_buf, 16, "%d:%02d:%02d", p_h, p_m, p_s);
	else
		snprintf(p_buf, 16, "%02d:%02d", p_m, p_s);
	if (d_h > 0)
		snprintf(d_buf, 16, "%d:%02d:%02d", d_h, d_m, d_s);
	else
		snprintf(d_buf, 16, "%02d:%02d", d_m, d_s);
	snprintf(buf, 32, "%s/%s", p_buf, d_buf);
}

// Format date as relative time or date string
static void format_date(char* buf, uint32_t timestamp) {
	if (timestamp == 0) {
		strcpy(buf, "");
		return;
	}

	time_t now = time(NULL);
	time_t pub = (time_t)timestamp;
	int days = (now - pub) / (24 * 3600);
	if (days < 0)
		days = 0; // future pub date (timezone-less feed / wrong RTC) → "Today"

	if (days == 0) {
		strcpy(buf, "Today");
	} else if (days == 1) {
		strcpy(buf, "Yesterday");
	} else if (days < 7) {
		sprintf(buf, "%d days ago", days);
	} else if (days < 30) {
		sprintf(buf, "%d weeks ago", days / 7);
	} else {
		struct tm* tm = localtime(&pub);
		strftime(buf, 32, "%b %d", tm);
	}
}

// Render episode list for a feed
void render_podcast_episodes(SDL_Surface* screen, MusicIndicatorType show_setting,
							 int feed_index, int selected, int* scroll,
							 const char* toast_message, uint32_t toast_time) {
	GFX_clear(screen);

	int hw = screen->w;
	char truncated[256];

	PodcastFeed* feed = Podcast_getSubscription(feed_index);
	if (!feed) {
		UI_renderMenuBar(screen, "Music Player | Episodes");
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		return;
	}

	int count = feed->episode_count;

	UI_renderMenuBar(screen, "Music Player | Episodes");

	// Viewport (below fixed header, above buttons)
	int base_y = SCALE1(PADDING + PILL_SIZE + BUTTON_MARGIN);
	int viewport_h = screen->h - base_y - SCALE1(PADDING + BUTTON_SIZE + BUTTON_MARGIN + 8);
	int pad = UI_listTextX(); // the side margin, both sides

	// Content dimensions (info area + episodes — all scrollable together)
	int info_area_h = SCALE1(PILL_SIZE) * 9 / 2 - base_y;
	int item_h = SCALE1(PILL_SIZE) * 3 / 2;
	// First episode sits at bottom of viewport when scroll=0
	int episodes_start = viewport_h - item_h;
	int total_content_h = episodes_start + count * item_h;

	// Empty state — show info without scrolling
	if (count == 0) {
		// Render info area at fixed position
		int img_pad = SCALE1(2);
		int img_size = info_area_h - img_pad * 2;
		SDL_Surface* header_art = get_episode_header_art(feed->feed_id, img_size);
		bool has_art = (header_art != NULL);
		if (has_art) {
			SDL_Rect art_dst = {pad, base_y + img_pad, img_size, img_size};
			SDL_BlitScaled(header_art, NULL, screen, &art_dst);
		}
		int text_x = has_art ? (pad + img_size + SCALE1(8)) : pad;
		int text_max_w = hw - text_x - pad;
		int ty = base_y + img_pad;
		GFX_truncateText(font.medium, feed->title, truncated, sizeof(truncated), text_max_w, 0);
		SDL_Surface* t = GFX_renderText(font.medium, truncated, COLOR_WHITE);
		if (t) {
			SDL_BlitSurface(t, NULL, screen, &(SDL_Rect){text_x, ty});
			ty += t->h + SCALE1(1);
			SDL_FreeSurface(t);
		}
		if (feed->author[0]) {
			GFX_truncateText(font.small, feed->author, truncated, sizeof(truncated), text_max_w, 0);
			SDL_Surface* a = GFX_renderText(font.small, truncated, COLOR_GRAY);
			if (a) {
				SDL_BlitSurface(a, NULL, screen, &(SDL_Rect){text_x, ty});
				SDL_FreeSurface(a);
			}
		}
		int center_y = base_y + info_area_h + (viewport_h - info_area_h) / 2;
		const char* msg = "No episodes available";
		SDL_Surface* text = GFX_renderText(font.medium, msg, COLOR_WHITE);
		if (text) {
			SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){(hw - text->w) / 2, center_y});
			SDL_FreeSurface(text);
		}
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		return;
	}

	// Scroll adjustment: keep selected episode visible
	// When selected == 0 (first item or wrapped to top), show info area
	{
		int sel_y = episodes_start + selected * item_h;
		int sel_bottom = sel_y + item_h;

		if (selected == 0) {
			*scroll = 0;
		} else {
			if (sel_bottom - *scroll > viewport_h)
				*scroll = sel_bottom - viewport_h;
			if (sel_y < *scroll)
				*scroll = sel_y;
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

	int draw_offset = base_y - *scroll;

	// Set clip rect for scrollable area
	SDL_Rect clip = {0, base_y, hw, viewport_h};
	SDL_SetClipRect(screen, &clip);

	// === Info Area (content_y = 0, scrolls with episodes) ===
	{
		int info_sy = draw_offset; // screen y of info area top
		if (info_sy + info_area_h > base_y && info_sy < base_y + viewport_h) {
			int img_pad = SCALE1(2);
			int img_size = info_area_h - img_pad * 2;
			SDL_Surface* header_art = get_episode_header_art(feed->feed_id, img_size);
			bool has_art = (header_art != NULL);

			if (has_art) {
				SDL_Rect art_dst = {pad, info_sy + img_pad, img_size, img_size};
				SDL_BlitScaled(header_art, NULL, screen, &art_dst);
			}

			int text_x = has_art ? (pad + img_size + SCALE1(8)) : pad;
			int text_max_w = hw - text_x - pad;
			int ty = info_sy + img_pad;
			int info_bottom = info_sy + info_area_h;

			// Title (medium font, white)
			{
				GFX_truncateText(font.medium, feed->title, truncated, sizeof(truncated), text_max_w, 0);
				SDL_Surface* t = GFX_renderText(font.medium, truncated, COLOR_WHITE);
				if (t) {
					SDL_BlitSurface(t, NULL, screen, &(SDL_Rect){text_x, ty});
					ty += t->h + SCALE1(1);
					SDL_FreeSurface(t);
				}
			}

			// Author (small font, gray)
			if (feed->author[0]) {
				GFX_truncateText(font.small, feed->author, truncated, sizeof(truncated), text_max_w, 0);
				SDL_Surface* a = GFX_renderText(font.small, truncated, COLOR_GRAY);
				if (a) {
					SDL_BlitSurface(a, NULL, screen, &(SDL_Rect){text_x, ty});
					ty += a->h + SCALE1(2);
					SDL_FreeSurface(a);
				}
			}

			// Description (tiny font, gray, word-wrapped up to 3 lines)
			if (feed->description[0]) {
				TTF_Font* desc_font = font.tiny;
				char desc_buf[512];
				int di;
				for (di = 0; di < 511 && feed->description[di] && feed->description[di] != '\n' && feed->description[di] != '\r'; di++)
					desc_buf[di] = feed->description[di];
				desc_buf[di] = '\0';

				int desc_line_h = TTF_FontHeight(desc_font);
				const char* remaining = desc_buf;
				int max_lines = 3;

				for (int line = 0; line < max_lines && *remaining; line++) {
					if (ty + desc_line_h > info_bottom)
						break;

					int tw;
					GFX_measureText(desc_font, remaining, &tw, NULL);

					if (tw <= text_max_w || line == max_lines - 1) {
						GFX_truncateText(desc_font, remaining, truncated, sizeof(truncated), text_max_w, 0);
						SDL_Surface* d = GFX_renderText(desc_font, truncated, COLOR_GRAY);
						if (d) {
							SDL_BlitSurface(d, NULL, screen, &(SDL_Rect){text_x, ty});
							ty += d->h;
							SDL_FreeSurface(d);
						}
						break;
					}

					const char* p = remaining;
					const char* last_break = remaining;
					while (*p) {
						while (*p && *p != ' ')
							p++;
						int seg_len = p - remaining;
						char measure[512];
						if (seg_len >= 512)
							seg_len = 511;
						memcpy(measure, remaining, seg_len);
						measure[seg_len] = '\0';
						GFX_measureText(desc_font, measure, &tw, NULL);
						if (tw > text_max_w)
							break;
						last_break = p;
						while (*p == ' ')
							p++;
					}

					if (last_break == remaining)
						break;

					int line_len = last_break - remaining;
					char line_buf[512];
					if (line_len >= 512)
						line_len = 511;
					memcpy(line_buf, remaining, line_len);
					line_buf[line_len] = '\0';

					SDL_Surface* d = GFX_renderText(desc_font, line_buf, COLOR_GRAY);
					if (d) {
						SDL_BlitSurface(d, NULL, screen, &(SDL_Rect){text_x, ty});
						ty += d->h;
						SDL_FreeSurface(d);
					}

					remaining = last_break;
					while (*remaining == ' ')
						remaining++;
				}
			}
		}
	}

	// === Episodes (pixel-based positioning) ===
	ListLayout layout;
	layout.item_h = item_h;
	layout.max_width = hw - UI_listEdgeInset() - UI_listPillX(); // the pill as far in from each side

	// Check download status of selected episode for button hints
	int selected_download_status = -1;
	int selected_progress = 0;
	bool selected_is_downloaded = false;
	bool selected_is_resumable = false;
	if (selected < count) {
		PodcastEpisode sel_ep;
		if (Podcast_getEpisode(feed_index, selected, &sel_ep)) {
			selected_download_status = Podcast_getEpisodeDownloadStatus(feed->feed_url, sel_ep.guid, &selected_progress);
			selected_is_downloaded = Podcast_episodeFileExists(feed, selected);
			selected_is_resumable = (sel_ep.progress_sec > 0);
		}
	}

	for (int i = 0; i < count; i++) {
		int ep_cy = episodes_start + i * item_h; // content y
		int y = draw_offset + ep_cy;			 // screen y

		// Skip if entirely outside viewport
		if (y + item_h <= base_y || y >= base_y + viewport_h)
			continue;

		PodcastEpisode ep;
		if (!Podcast_getEpisode(feed_index, i, &ep))
			continue;

		bool is_selected = (i == selected);

		// Check episode download status
		int dl_progress = 0;
		int dl_status = Podcast_getEpisodeDownloadStatus(feed->feed_url, ep.guid, &dl_progress);

		// Determine badge info
		bool is_downloaded = Podcast_episodeFileExists(feed, i);
		bool is_played = (ep.progress_sec == -1);
		bool has_progress = (ep.progress_sec > 0);

		// Badge icons: complete icon if played, download icon if not downloaded
		int badge_icon_size = SCALE1(14);
		int num_badges = 0;
		if (is_played)
			num_badges++;
		if (!is_downloaded)
			num_badges++;
		int badge_width = num_badges > 0 ? num_badges * badge_icon_size : 0;

		// Two-layer capsule pill with subtitle inside
		ListItemBadgedPos pos = UI_renderListItemPillBadged(screen, &layout, font.medium, font.small, font.tiny, ep.title, NULL, truncated, y, is_selected, badge_width, 0);

		// Title text (row 1)
		UI_renderListItemText(screen, is_selected ? &podcast_title_scroll : NULL,
							  ep.title, font.medium,
							  pos.text_x, pos.text_y,
							  pos.text_max_width, is_selected);

		// Render badge icons
		if (num_badges > 0) {
			int bx = pos.badge_x;
			int by = y + (layout.item_h - badge_icon_size) / 2;
			if (is_played) {
				SDL_Surface* icon = Icons_getComplete(false);
				if (icon) {
					SDL_Rect src = {0, 0, icon->w, icon->h};
					SDL_Rect dst = {bx, by, badge_icon_size, badge_icon_size};
					SDL_BlitScaled(icon, &src, screen, &dst);
					bx += badge_icon_size + SCALE1(2);
				}
			}
			if (!is_downloaded) {
				SDL_Surface* icon = Icons_getDownload(false);
				if (icon) {
					SDL_Rect src = {0, 0, icon->w, icon->h};
					SDL_Rect dst = {bx, by, badge_icon_size, badge_icon_size};
					SDL_BlitScaled(icon, &src, screen, &dst);
				}
			}
		}

		// Subtitle (row 2)
		int small_h = TTF_FontHeight(font.small);
		int subtitle_x_offset = 0;

		// Render "New" badge pill if episode is new
		if (ep.is_new) {
			SDL_Surface* new_surf = GFX_renderText(font.tiny, "New", COLOR_WHITE);
			if (new_surf) {
				int badge_h = new_surf->h + SCALE1(2);
				int badge_w = new_surf->w + SCALE1(6);
				int badge_y = pos.subtitle_y + (small_h - badge_h) / 2;
				// Draw theme-colored pill background
				SDL_Rect bg = {pos.subtitle_x, badge_y, badge_w, badge_h};
				GFX_fillRectColor(screen, &bg, THEME_COLOR2);
				// Draw text centered in pill
				SDL_BlitSurface(new_surf, NULL, screen,
								&(SDL_Rect){pos.subtitle_x + SCALE1(3), badge_y + SCALE1(1)});
				SDL_FreeSurface(new_surf);
				subtitle_x_offset = badge_w + SCALE1(4);
			}
		}

		if (dl_status == PODCAST_DOWNLOAD_DOWNLOADING) {
			int bar_w = SCALE1(50);
			int bar_h = SCALE1(4);
			int bar_x = pos.subtitle_x + subtitle_x_offset;
			int bar_y = pos.subtitle_y + (small_h - bar_h) / 2;
			SDL_Rect bar_bg = {bar_x, bar_y, bar_w, bar_h};
			SDL_FillRect(screen, &bar_bg, SDL_MapRGB(screen->format, 60, 60, 60));
			int fill_w = (bar_w * dl_progress) / 100;
			if (fill_w > 0) {
				SDL_Rect bar_fill = {bar_x, bar_y, fill_w, bar_h};
				GFX_fillRectColor(screen, &bar_fill, THEME_COLOR2);
			}
		} else if (dl_status == PODCAST_DOWNLOAD_PENDING) {
			SDL_Surface* queued_surf = GFX_renderText(font.small, "Queued",
													  is_selected ? UI_getListTextColor(true) : COLOR_GRAY);
			if (queued_surf) {
				int avail_w = pos.text_max_width - subtitle_x_offset;
				SDL_Rect src = {0, 0, queued_surf->w > avail_w ? avail_w : queued_surf->w, queued_surf->h};
				SDL_BlitSurface(queued_surf, &src, screen,
								&(SDL_Rect){pos.subtitle_x + subtitle_x_offset, pos.subtitle_y});
				SDL_FreeSurface(queued_surf);
			}
		} else if (has_progress && ep.duration_sec > 0) {
			char progress_str[64];
			format_duration_pair(progress_str, ep.progress_sec, ep.duration_sec);
			char date_str[32];
			format_date(date_str, ep.pub_date);
			if (date_str[0]) {
				char combined[96];
				snprintf(combined, sizeof(combined), "%s | %s", progress_str, date_str);
				strcpy(progress_str, combined);
			}
			SDL_Surface* s = GFX_renderText(font.small, progress_str,
											is_selected ? UI_getListTextColor(true) : COLOR_GRAY);
			if (s) {
				int avail_w = pos.text_max_width - subtitle_x_offset;
				SDL_Rect src = {0, 0, s->w > avail_w ? avail_w : s->w, s->h};
				SDL_BlitSurface(s, &src, screen,
								&(SDL_Rect){pos.subtitle_x + subtitle_x_offset, pos.subtitle_y});
				SDL_FreeSurface(s);
			}
		} else {
			char subtitle_str[64] = {0};
			if (ep.duration_sec > 0) {
				format_duration(subtitle_str, ep.duration_sec);
			}
			char date_str[32];
			format_date(date_str, ep.pub_date);
			if (date_str[0]) {
				if (subtitle_str[0]) {
					char combined[96];
					snprintf(combined, sizeof(combined), "%s | %s", subtitle_str, date_str);
					strcpy(subtitle_str, combined);
				} else {
					strcpy(subtitle_str, date_str);
				}
			}
			if (subtitle_str[0]) {
				SDL_Surface* sub_surf = GFX_renderText(font.small, subtitle_str,
													   is_selected ? UI_getListTextColor(true) : COLOR_GRAY);
				if (sub_surf) {
					int avail_w = pos.text_max_width - subtitle_x_offset;
					SDL_Rect src = {0, 0, sub_surf->w > avail_w ? avail_w : sub_surf->w, sub_surf->h};
					SDL_BlitSurface(sub_surf, &src, screen,
									&(SDL_Rect){pos.subtitle_x + subtitle_x_offset, pos.subtitle_y});
					SDL_FreeSurface(sub_surf);
				}
			}
		}
	}

	SDL_SetClipRect(screen, NULL);

	const char* action_label =
		(selected_download_status == PODCAST_DOWNLOAD_DOWNLOADING ||
		 selected_download_status == PODCAST_DOWNLOAD_PENDING)
			? "CANCEL"
		: selected_is_downloaded ? (selected_is_resumable ? "RESUME" : "PLAY")
								 : "DOWNLOAD";
	UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", (char*)action_label, NULL});

	// Toast notification
	UI_renderToast(screen, toast_message, toast_time);
}
