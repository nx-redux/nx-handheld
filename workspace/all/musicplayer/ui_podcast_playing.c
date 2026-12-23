// The podcast now-playing page and its GPU progress layer.
#include <stdio.h>
#include <string.h>

#include "platform.h"
#include "../common/defines.h"
#include "../common/api.h"
#include "../common/sdl.h"
#include "../common/ui/ui_buttonhintbar.h"
#include "../common/ui/ui_list.h"
#include "../common/ui/ui_menubar.h"
#include "ui_nowplaying.h"
#include "music_client.h"
#include "podcast.h"
#include "ui_podcast.h"
#include "ui_podcast_internal.h"

// Podcast progress GPU state
static int progress_bar_x = 0, progress_bar_y = 0;
static int progress_bar_w = 0, progress_bar_h = 0;
static int progress_time_y = 0;
static int progress_screen_w = 0;
static int progress_duration_ms = 0;
static int progress_last_position_sec = -1;
static bool progress_position_set = false;

// Render now playing screen for podcast (matches radio/music player style)
void render_podcast_playing(SDL_Surface* screen, MusicIndicatorType show_setting,
							int feed_index, int episode_index) {
	GFX_clear(screen);

	int hw = screen->w;
	int hh = screen->h;
	char truncated[256];

	PodcastFeed* feed = Podcast_getSubscription(feed_index);
	PodcastEpisode ep;
	int have_ep = Podcast_getEpisode(feed_index, episode_index, &ep);

	if (!feed || !have_ep) {
		UI_renderMenuBar(screen, "Music Player | Now Playing");
		UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", NULL});
		return;
	}

	// Fetch and render album art background (if available)
	if (feed->artwork_url[0] && feed->feed_id[0]) {
		podcast_fetch_artwork(feed->artwork_url, feed->feed_id);
		if (podcast_artwork && podcast_artwork->w > 0 && podcast_artwork->h > 0) {
			UI_renderArtworkBackdrop(screen, podcast_artwork);
		}
	}

	// === TOP BAR ===
	int top_y = SCALE1(PADDING);
	int edge = UI_listTextX(); // the side margin: where the text starts and ends, both sides

	// Badge
	int badge_h = 0;
	int next_badge_x = edge + UI_renderMediaBadge(screen, "PODCAST", edge, top_y, 0, &badge_h);

	// Playback speed badge (show when not 1x, right after PODCAST badge)
	float pspeed = MusicClient_speed();
	if (pspeed != 1.0f) {
		char speed_label[16];
		snprintf(speed_label, sizeof(speed_label), "%gx", pspeed);
		int speed_x = next_badge_x + SCALE1(4);
		int speed_w = UI_renderMediaBadge(screen, speed_label, speed_x, top_y, 0, NULL);
		if (speed_w > 0)
			next_badge_x = speed_x + speed_w;
	}

	// Episode counter "01 / 67" (like track counter in music player)
	// Show position among downloaded episodes, not total episodes
	int downloaded_total = 0;
	int downloaded_idx = Podcast_getDownloadedPosition(feed_index, episode_index, &downloaded_total);
	char ep_counter[32];
	if (downloaded_idx >= 0 && downloaded_total > 0) {
		snprintf(ep_counter, sizeof(ep_counter), "%02d / %02d", downloaded_idx + 1, downloaded_total);
	} else {
		// Fallback if episode is not downloaded (shouldn't happen in playing state)
		snprintf(ep_counter, sizeof(ep_counter), "%02d / %02d", episode_index + 1, feed->episode_count);
	}
	UI_renderMediaCounter(screen, ep_counter, next_badge_x + SCALE1(8), top_y, badge_h);

	// Hardware status (clock, battery) on right
	GFX_blitHardwareGroup(screen, show_setting);

	// === PODCAST INFO SECTION (like music player artist/title/album) ===
	int info_y = SCALE1(PADDING + 45);
	int max_w_text = hw - 2 * edge;

	// Podcast name (like Artist in music player) - gray, artist font
	GFX_truncateText(font.medium, feed->title, truncated, sizeof(truncated), max_w_text, 0);
	SDL_Surface* podcast_surf = GFX_renderText(font.medium, truncated, COLOR_GRAY);
	if (podcast_surf) {
		SDL_BlitSurface(podcast_surf, NULL, screen, &(SDL_Rect){edge, info_y});
		info_y += podcast_surf->h + SCALE1(2);
		SDL_FreeSurface(podcast_surf);
	} else {
		info_y += SCALE1(18);
	}

	// Episode title (like Title in music player) - white, title font, with scrolling
	const char* title = ep.title[0] ? ep.title : "Unknown Episode";
	int title_y = info_y;

	// Check if text changed and reset scroll state
	if (strcmp(podcast_playing_title_scroll.text, title) != 0) {
		ScrollText_reset(&podcast_playing_title_scroll, title, font.title, max_w_text, true);
	}

	// Activate scroll after delay (this render path bypasses ScrollText_render)
	ScrollText_activateAfterDelay(&podcast_playing_title_scroll);

	// If text needs scrolling, use GPU layer
	if (podcast_playing_title_scroll.needs_scroll) {
		ScrollText_renderGPU_NoBg(&podcast_playing_title_scroll, font.title, COLOR_WHITE, edge, title_y);
	} else {
		// Static text - render to screen surface
		PLAT_clearLayers(LAYER_SCROLLTEXT);
		SDL_Surface* title_surf = GFX_renderText(font.title, title, COLOR_WHITE);
		if (title_surf) {
			SDL_BlitSurface(title_surf, NULL, screen, &(SDL_Rect){edge, title_y, 0, 0});
			SDL_FreeSurface(title_surf);
		}
	}
	info_y += TTF_FontHeight(font.title) + SCALE1(2);

	// Episode description (word-wrapped, up to 4 lines)
	if (ep.description[0]) {
		TTF_Font* desc_font = font.small;
		int max_lines = 4;

		// Strip HTML tags and newlines from description
		char desc_buf[512];
		int di = 0;
		bool in_tag = false;
		for (const char* sp = ep.description; *sp && di < 511; sp++) {
			if (*sp == '<') {
				in_tag = true;
				continue;
			}
			if (*sp == '>') {
				in_tag = false;
				continue;
			}
			if (in_tag)
				continue;
			if (*sp == '\n' || *sp == '\r') {
				desc_buf[di++] = ' ';
				continue;
			}
			if (*sp == '&') {
				if (strncmp(sp, "&amp;", 5) == 0) {
					desc_buf[di++] = '&';
					sp += 4;
				} else if (strncmp(sp, "&lt;", 4) == 0) {
					desc_buf[di++] = '<';
					sp += 3;
				} else if (strncmp(sp, "&gt;", 4) == 0) {
					desc_buf[di++] = '>';
					sp += 3;
				} else if (strncmp(sp, "&quot;", 6) == 0) {
					desc_buf[di++] = '"';
					sp += 5;
				} else if (strncmp(sp, "&apos;", 6) == 0) {
					desc_buf[di++] = '\'';
					sp += 5;
				} else if (strncmp(sp, "&#39;", 5) == 0) {
					desc_buf[di++] = '\'';
					sp += 4;
				} else if (strncmp(sp, "&nbsp;", 6) == 0) {
					desc_buf[di++] = ' ';
					sp += 5;
				} else
					desc_buf[di++] = '&';
				continue;
			}
			desc_buf[di++] = *sp;
		}
		desc_buf[di] = '\0';

		const char* remaining = desc_buf;
		for (int line = 0; line < max_lines && *remaining; line++) {
			int tw;
			GFX_measureText(desc_font, remaining, &tw, NULL);

			if (tw <= max_w_text || line == max_lines - 1) {
				GFX_truncateText(desc_font, remaining, truncated, sizeof(truncated), max_w_text, 0);
				SDL_Surface* d = GFX_renderText(desc_font, truncated, COLOR_GRAY);
				if (d) {
					SDL_BlitSurface(d, NULL, screen, &(SDL_Rect){edge, info_y});
					info_y += d->h;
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
				if (tw > max_w_text)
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
				SDL_BlitSurface(d, NULL, screen, &(SDL_Rect){edge, info_y});
				info_y += d->h;
				SDL_FreeSurface(d);
			}

			remaining = last_break;
			while (*remaining == ' ')
				remaining++;
		}
	}

	// === PROGRESS BAR SECTION (GPU rendered) ===
	int bar_y = hh - SCALE1(35);
	int bar_h = SCALE1(4);
	int bar_margin = edge;
	int bar_w = hw - bar_margin * 2;
	int time_y = bar_y + SCALE1(8);

	// Get duration for GPU rendering
	int duration = MusicClient_duration();

	// Set position for GPU rendering (actual rendering happens in main loop)
	PodcastProgress_setPosition(bar_margin, bar_y, bar_w, bar_h, time_y, hw, duration);
}

// === PODCAST PROGRESS GPU FUNCTIONS ===

void PodcastProgress_setPosition(int bar_x, int bar_y, int bar_w, int bar_h,
								 int time_y, int screen_w, int duration_ms) {
	progress_bar_x = bar_x;
	progress_bar_y = bar_y;
	progress_bar_w = bar_w;
	progress_bar_h = bar_h;
	progress_time_y = time_y;
	progress_screen_w = screen_w;
	progress_duration_ms = duration_ms;
	progress_position_set = true;
}

void PodcastProgress_clear(void) {
	progress_position_set = false;
	progress_last_position_sec = -1;
	PLAT_clearLayers(LAYER_PODCAST_PROGRESS);
}

bool PodcastProgress_needsRefresh(void) {
	if (!progress_position_set)
		return false;
	// Only update when playing, not when paused
	if (MusicClient_snapshot()->state != MUSIC_STATE_PLAYING)
		return false;

	int position_ms = MusicClient_position();
	int position_sec = position_ms / 1000;

	// Only refresh if second changed
	return (position_sec != progress_last_position_sec);
}

void PodcastProgress_renderGPU(void) {
	if (!progress_position_set)
		return;

	int position_ms = MusicClient_position();
	int position_sec = position_ms / 1000;

	// Skip if nothing changed
	if (position_sec == progress_last_position_sec)
		return;

	progress_last_position_sec = position_sec;

	int duration_ms = progress_duration_ms > 0 ? progress_duration_ms : MusicClient_duration();
	int bar_margin = progress_bar_x;

	// Calculate progress bar fill width
	int fill_w = 0;
	if (duration_ms > 0) {
		fill_w = (int)(((int64_t)progress_bar_w * position_ms) / duration_ms); // 64-bit: the product passes 2^31 half an hour in
		if (fill_w > progress_bar_w)
			fill_w = progress_bar_w;
	}

	// Create surface for progress bar + time text
	// Height: bar + gap + time text
	int time_gap = SCALE1(8);
	int time_h = TTF_FontHeight(font.tiny);
	int total_h = progress_bar_h + time_gap + time_h;

	SDL_Surface* combined = SDL_CreateRGBSurfaceWithFormat(0, progress_screen_w, total_h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!combined)
		return;

	SDL_FillRect(combined, NULL, 0); // Transparent background

	UI_drawMediaBar(combined, bar_margin, 0, progress_bar_w, progress_bar_h, fill_w);

	// Render time texts
	char time_cur[16], time_dur[16];
	format_duration(time_cur, position_sec);
	format_duration(time_dur, duration_ms / 1000);

	SDL_Surface* cur_surf = GFX_renderText(font.tiny, time_cur, COLOR_GRAY);
	if (cur_surf) {
		SDL_BlitSurface(cur_surf, NULL, combined, &(SDL_Rect){bar_margin, progress_bar_h + time_gap});
		SDL_FreeSurface(cur_surf);
	}

	SDL_Surface* dur_surf = GFX_renderText(font.tiny, time_dur, COLOR_GRAY);
	if (dur_surf) {
		SDL_BlitSurface(dur_surf, NULL, combined, &(SDL_Rect){progress_screen_w - bar_margin - dur_surf->w, progress_bar_h + time_gap});
		SDL_FreeSurface(dur_surf);
	}

	UI_presentMediaLayer(combined, 0, progress_bar_y, LAYER_PODCAST_PROGRESS);
}
