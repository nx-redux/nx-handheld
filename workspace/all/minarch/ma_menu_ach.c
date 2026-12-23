// The in-game menu's Achievements page: the sorted, filterable list and an achievement's detail view.

#include "ma_internal.h"
#include "ma_menu_ach.h"
#include "ma_menu.h"
#include "ma_frontend_opts.h"
#include "minarch.h"
#include "config.h"
#include "ra_integration.h"
#include "ra_badges.h"
#include "ui_list.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include <rcheevos/rc_client.h>
#include <time.h>

// Achievement rows, for the detail view to walk
static const rc_client_achievement_t** ach_menu_achievements = NULL; // Flattened array for index lookup
static int ach_menu_count = 0;
static bool ach_filter_locked_only = false; // Y button toggle: show all or locked only

static int ach_compare_unlocked_first(const void* a, const void* b) {
	const rc_client_achievement_t* achA = *(const rc_client_achievement_t**)a;
	const rc_client_achievement_t* achB = *(const rc_client_achievement_t**)b;
	// Unlocked achievements come first
	if (achA->unlocked != achB->unlocked)
		return achB->unlocked - achA->unlocked;
	return 0;
}

// Sort entry: `ach` is the first member, so the comparators below that take a
// `const rc_client_achievement_t**` read it straight from an entry pointer.
typedef struct {
	const rc_client_achievement_t* ach;
	uint32_t subset; // ordinal of the achievement's subset in the list
} AchSortEntry;

static int ach_compare_display_first(const void* a, const void* b) {
	const AchSortEntry* A = (const AchSortEntry*)a;
	const AchSortEntry* B = (const AchSortEntry*)b;
	// Display order is the server's list order (IDs follow creation, not order). rc_client keeps each
	// subset's achievements in one array in that order and the list points into it, so within a
	// subset the address is the position.
	if (A->subset != B->subset)
		return A->subset < B->subset ? -1 : 1;
	if (A->ach != B->ach)
		return (uintptr_t)A->ach < (uintptr_t)B->ach ? -1 : 1;
	return 0;
}

static int ach_compare_display_last(const void* a, const void* b) {
	return -ach_compare_display_first(a, b);
}

static int ach_compare_won_by_most(const void* a, const void* b) {
	const rc_client_achievement_t* achA = *(const rc_client_achievement_t**)a;
	const rc_client_achievement_t* achB = *(const rc_client_achievement_t**)b;
	// Higher rarity (more common) first
	if (achA->rarity != achB->rarity)
		return (achB->rarity - achA->rarity) > 0 ? 1 : -1;
	return 0;
}

static int ach_compare_won_by_least(const void* a, const void* b) {
	return -ach_compare_won_by_most(a, b);
}

static int ach_compare_points_most(const void* a, const void* b) {
	const rc_client_achievement_t* achA = *(const rc_client_achievement_t**)a;
	const rc_client_achievement_t* achB = *(const rc_client_achievement_t**)b;
	return (int)achB->points - (int)achA->points;
}

static int ach_compare_points_least(const void* a, const void* b) {
	return -ach_compare_points_most(a, b);
}

static int ach_compare_title_az(const void* a, const void* b) {
	const rc_client_achievement_t* achA = *(const rc_client_achievement_t**)a;
	const rc_client_achievement_t* achB = *(const rc_client_achievement_t**)b;
	return strcmp(achA->title, achB->title);
}

static int ach_compare_title_za(const void* a, const void* b) {
	return -ach_compare_title_az(a, b);
}

static int ach_compare_type_asc(const void* a, const void* b) {
	const rc_client_achievement_t* achA = *(const rc_client_achievement_t**)a;
	const rc_client_achievement_t* achB = *(const rc_client_achievement_t**)b;
	return (int)achA->type - (int)achB->type;
}

static int ach_compare_type_desc(const void* a, const void* b) {
	return -ach_compare_type_asc(a, b);
}

static void ach_sort_achievements(AchSortEntry* entries, int count) {
	int sort_order = CFG_getRAAchievementSortOrder();
	int (*compare)(const void*, const void*) = NULL;

	switch (sort_order) {
	case RA_SORT_UNLOCKED_FIRST:
		compare = ach_compare_unlocked_first;
		break;
	case RA_SORT_DISPLAY_ORDER_FIRST:
		compare = ach_compare_display_first;
		break;
	case RA_SORT_DISPLAY_ORDER_LAST:
		compare = ach_compare_display_last;
		break;
	case RA_SORT_WON_BY_MOST:
		compare = ach_compare_won_by_most;
		break;
	case RA_SORT_WON_BY_LEAST:
		compare = ach_compare_won_by_least;
		break;
	case RA_SORT_POINTS_MOST:
		compare = ach_compare_points_most;
		break;
	case RA_SORT_POINTS_LEAST:
		compare = ach_compare_points_least;
		break;
	case RA_SORT_TITLE_AZ:
		compare = ach_compare_title_az;
		break;
	case RA_SORT_TITLE_ZA:
		compare = ach_compare_title_za;
		break;
	case RA_SORT_TYPE_ASC:
		compare = ach_compare_type_asc;
		break;
	case RA_SORT_TYPE_DESC:
		compare = ach_compare_type_desc;
		break;
	default:
		compare = ach_compare_unlocked_first;
		break;
	}

	if (compare && count > 1) {
		qsort(entries, count, sizeof(AchSortEntry), compare);
	}
}

// One line of the detail view's small print, centred at y; returns the y of the next line.
static int blitTinyCentered(SDL_Surface* dst, const char* text, int y) {
	SDL_Surface* line = GFX_renderText(font.tiny, text, COLOR_LIGHT_TEXT);
	if (!line)
		return y;
	SDL_BlitSurface(line, NULL, dst, &(SDL_Rect){(dst->w / 2) - line->w / 2, y});
	y += line->h + SCALE1(2);
	SDL_FreeSurface(line);
	return y;
}

static int OptionAchievements_showDetail(int i) {
	if (!ach_menu_achievements || i < 0 || i >= ach_menu_count) {
		return MENU_CALLBACK_NOP;
	}

	const rc_client_achievement_t* ach = ach_menu_achievements[i];
	if (!ach || !ach->title) {
		return MENU_CALLBACK_NOP;
	}

	GFX_setMode(MODE_MAIN);
	bool dirty = true;
	int show_detail = 1;

	// Content renders onto this transparent canvas first so its total height
	// is known, then the canvas is blitted vertically centered on screen.
	SDL_Surface* detail_canvas = SDL_CreateRGBSurfaceWithFormat(
		0, screen->w, screen->h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!detail_canvas) {
		GFX_setMode(MODE_MENU);
		return i;
	}

	while (show_detail) {
		GFX_startFrame();
		PAD_poll();

		// Check for input
		if (PAD_justPressed(BTN_B)) {
			show_detail = 0;
		} else if (PAD_justPressed(BTN_X)) {
			// Toggle mute for this achievement
			RA_toggleAchievementMute(ach->id);
			dirty = true;
		} else if (PAD_justPressed(BTN_LEFT) || PAD_justRepeated(BTN_LEFT)) {
			// Navigate to previous achievement (with wrap-around)
			i = (i - 1 + ach_menu_count) % ach_menu_count;
			ach = ach_menu_achievements[i];
			dirty = true;
		} else if (PAD_justPressed(BTN_RIGHT) || PAD_justRepeated(BTN_RIGHT)) {
			// Navigate to next achievement (with wrap-around)
			i = (i + 1) % ach_menu_count;
			ach = ach_menu_achievements[i];
			dirty = true;
		}

		PWR_update(&dirty, NULL, Menu_beforeSleep, Menu_afterSleep);
		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			bool is_muted = RA_isAchievementMuted(ach->id);

			GFX_clear(screen);
			SDL_FillRect(detail_canvas, NULL,
						 SDL_MapRGBA(detail_canvas->format, 0, 0, 0, 0));

			// Layout: badge icon centered at top, then title, then details.
			// Everything is drawn onto the canvas starting at y=0; once the
			// total height is known the canvas is centered vertically.
			int badge_size = SCALE1(64); // 64px badge
			int content_y = 0;
			int center_x = detail_canvas->w / 2;

			// Badge icon centered at top
			SDL_Surface* badge = RA_Badges_get(RA_getGameId(), ach->badge_name, !ach->unlocked);
			if (badge) {
				SDL_Rect badge_src = {0, 0, badge->w, badge->h};
				SDL_Rect badge_dst = {
					center_x - badge_size / 2,
					content_y,
					badge_size, badge_size};
				SDL_BlitScaled(badge, &badge_src, detail_canvas, &badge_dst);
				content_y += badge_size + SCALE1(6);
			}

			// Title centered - wrap to max 2 lines with ellipsis if needed, between the side margins
			int max_text_width = screen->w - 2 * UI_listTextX();
			content_y = GFX_blitWrappedText(font.medium, ach->title, max_text_width, 2, COLOR_WHITE, detail_canvas, content_y);
			content_y += SCALE1(2); // Spacing after title

			// Description - unlimited lines
			content_y = GFX_blitWrappedText(font.small, ach->description, max_text_width, 0, COLOR_WHITE, detail_canvas, content_y);
			content_y += SCALE1(4); // Spacing after description

			// Points (singular/plural) - use tiny font like other metadata
			char points_str[32];
			if (ach->points == 1) {
				snprintf(points_str, sizeof(points_str), "1 point");
			} else {
				snprintf(points_str, sizeof(points_str), "%u points", ach->points);
			}
			content_y = blitTinyCentered(detail_canvas, points_str, content_y);

			// Unlock time or progress (smaller font, gray)
			if (ach->unlocked && ach->unlock_time > 0) {
				struct tm* tm_info = localtime(&ach->unlock_time);
				char time_buf[64];
				strftime(time_buf, sizeof(time_buf), "Unlocked %B %d %Y, %I:%M%p", tm_info);
				content_y = blitTinyCentered(detail_canvas, time_buf, content_y);
			} else if (ach->measured_progress[0]) {
				char progress_buf[64];
				snprintf(progress_buf, sizeof(progress_buf), "Progress: %s", ach->measured_progress);
				content_y = blitTinyCentered(detail_canvas, progress_buf, content_y);
			}

			// Unlock rate/rarity (smaller font, gray)
			if (ach->rarity > 0) {
				char rarity_buf[32];
				snprintf(rarity_buf, sizeof(rarity_buf), "%.2f%% unlock rate", ach->rarity);
				content_y = blitTinyCentered(detail_canvas, rarity_buf, content_y);
			}

			// Type tag
			const char* type_str = NULL;
			switch (ach->type) {
			case RC_CLIENT_ACHIEVEMENT_TYPE_MISSABLE:
				type_str = "[Missable]";
				break;
			case RC_CLIENT_ACHIEVEMENT_TYPE_PROGRESSION:
				type_str = "[Progression]";
				break;
			case RC_CLIENT_ACHIEVEMENT_TYPE_WIN:
				type_str = "[Win Condition]";
				break;
			default:
				break;
			}
			if (type_str) {
				content_y = blitTinyCentered(detail_canvas, type_str, content_y);
			}

			// Muted status below other info with gap before title
			if (is_muted) {
				SDL_Surface* mute_text = GFX_renderText(font.tiny, "MUTED: Will not show in notifications", COLOR_LIGHT_TEXT);
				if (mute_text) {
					SDL_BlitSurface(mute_text, NULL, detail_canvas, &(SDL_Rect){center_x - mute_text->w / 2, content_y + SCALE1(4)});
					content_y += SCALE1(4) + mute_text->h;
					SDL_FreeSurface(mute_text);
				}
			}

			// Blit the finished block vertically centered between the top of
			// the screen and the button hint bar
			{
				int avail_h = screen->h - SCALE1(PADDING + BUTTON_SIZE + BUTTON_MARGIN);
				int dest_y = (avail_h - content_y) / 2;
				if (dest_y < SCALE1(PADDING))
					dest_y = SCALE1(PADDING);
				SDL_BlitSurface(detail_canvas,
								&(SDL_Rect){0, 0, detail_canvas->w, content_y},
								screen, &(SDL_Rect){0, dest_y});
			}

			// Button hints - update based on current mute state
			char* hints[] = {"B", "BACK", "X", is_muted ? "UNMUTE" : "MUTE", NULL};
			UI_renderButtonHintBar(screen, hints);
			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_delay();
		}
	}

	SDL_FreeSurface(detail_canvas);
	GFX_setMode(MODE_MENU);
	// Return the current index so caller can update selection
	return i;
}

int OptionAchievements_openMenu(MenuList* list, int i) {
	if (!RA_isGameLoaded()) {
		if (RA_isGameUnknown())
			Menu_message("RetroAchievements doesn't recognize\nthis game file. Use a supported\ndump listed on retroachievements.org.", (char*[]){"B", "BACK", NULL});
		else
			Menu_message("No game loaded for achievements", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}

	uint32_t unlocked, total;
	RA_getAchievementSummary(&unlocked, &total);

	if (total == 0) {
		Menu_message("This game has no achievements yet", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}

	const rc_client_achievement_list_t* ach_list = (const rc_client_achievement_list_t*)RA_createAchievementList(
		RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);

	if (!ach_list) {
		Menu_message("Failed to load achievements", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}

	// Count total achievements across all buckets and build flattened array
	int total_achievements = 0;
	for (uint32_t b = 0; b < ach_list->num_buckets; b++) {
		total_achievements += ach_list->buckets[b].num_achievements;
	}

	if (total_achievements == 0) {
		RA_destroyAchievementList(ach_list);
		// This can happen with unsupported game versions where pseudo-achievements
		// are counted in the summary but not available in the achievement list
		Menu_message("Achievement list not available", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}

	// Create flattened array of all achievement pointers
	const rc_client_achievement_t** all_achievements = calloc(total_achievements, sizeof(rc_client_achievement_t*));
	AchSortEntry* sort_entries = calloc(total_achievements, sizeof(AchSortEntry));
	// Allocate filtered array once (max size = all achievements)
	const rc_client_achievement_t** filtered = calloc(total_achievements, sizeof(rc_client_achievement_t*));
	if (!all_achievements || !sort_entries || !filtered) {
		free(all_achievements);
		free(sort_entries);
		free(filtered);
		RA_destroyAchievementList(ach_list);
		Menu_message("Failed to load achievements", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}
	int idx = 0;
	uint32_t subset = 0;
	for (uint32_t b = 0; b < ach_list->num_buckets && idx < total_achievements; b++) {
		const rc_client_achievement_bucket_t* bucket = &ach_list->buckets[b];
		// buckets come subset by subset (subset_id is 0 when the game has only one)
		if (b > 0 && bucket->subset_id != ach_list->buckets[b - 1].subset_id)
			subset++;
		for (uint32_t a = 0; a < bucket->num_achievements && idx < total_achievements; a++) {
			sort_entries[idx].ach = bucket->achievements[a];
			sort_entries[idx++].subset = subset;
		}
	}

	// Sort achievements according to settings
	ach_sort_achievements(sort_entries, idx);
	for (int j = 0; j < idx; j++)
		all_achievements[j] = sort_entries[j].ach;
	free(sort_entries);

	// Custom menu loop with X (mute) and Y (filter) support
	bool dirty = true;
	bool filter_dirty = true; // Rebuild filtered list when this is set
	int show_menu = 1;
	int selected = 0;
	int start = 0;
	int max_visible = (screen->h - ((SCALE1(PADDING + PILL_SIZE) * 2) + SCALE1(BUTTON_SIZE))) / SCALE1(BUTTON_SIZE);

	int filtered_count = 0;

	// Hide the "Unknown Emulator" warning when hardcore mode is disabled.
	// Show it when enabled so users understand why they only get softcore unlocks.
	// Note: We intentionally show "Unsupported Game Version" so users know to find a supported ROM.
	bool hide_unknown_emulator = !CFG_getRAHardcoreMode();

	while (show_menu) {
		GFX_startFrame();
		PAD_poll();

		// Rebuild filtered list only when filter changes
		if (filter_dirty) {
			filtered_count = 0;
			for (int j = 0; j < total_achievements; j++) {
				// Skip "Unknown Emulator" warning when hardcore mode is disabled
				if (hide_unknown_emulator && all_achievements[j]->id == RA_UNKNOWN_EMULATOR_ACHIEVEMENT_ID) {
					continue;
				}
				if (!ach_filter_locked_only || !all_achievements[j]->unlocked) {
					filtered[filtered_count++] = all_achievements[j];
				}
			}

			if (filtered_count == 0) {
				if (ach_filter_locked_only) {
					// No locked achievements when filter is on - revert filter
					ach_filter_locked_only = false;
					continue; // Will rebuild with filter off
				}
				// No achievements at all after filtering - exit menu
				free(all_achievements);
				free(filtered);
				RA_destroyAchievementList(ach_list);
				ach_menu_achievements = NULL;
				ach_menu_count = 0;
				Menu_message("No achievements found", (char*[]){"B", "BACK", NULL});
				return MENU_CALLBACK_NOP;
			}

			// Store for detail view
			ach_menu_achievements = filtered;
			ach_menu_count = filtered_count;

			// Reset scroll position when filter changes
			if (selected >= filtered_count)
				selected = filtered_count - 1;
			if (selected < 0)
				selected = 0;
			start = 0;

			filter_dirty = false;
			dirty = true;
		}

		int end = MIN(start + max_visible, filtered_count);

		if (PAD_justRepeated(BTN_UP)) {
			selected--;
			if (selected < 0) {
				selected = filtered_count - 1;
				start = MAX(0, filtered_count - max_visible);
			} else if (selected < start) {
				start--;
			}
			dirty = true;
		} else if (PAD_justRepeated(BTN_DOWN)) {
			selected++;
			if (selected >= filtered_count) {
				selected = 0;
				start = 0;
			} else if (selected >= end) {
				start++;
			}
			dirty = true;
		} else if (PAD_justRepeated(BTN_LEFT)) {
			// Page up (move up by max_visible items)
			selected -= max_visible;
			if (selected < 0) {
				selected = 0;
				start = 0;
			} else {
				start = selected;
			}
			dirty = true;
		} else if (PAD_justRepeated(BTN_RIGHT)) {
			// Page down (move down by max_visible items)
			selected += max_visible;
			if (selected >= filtered_count) {
				selected = filtered_count - 1;
				start = MAX(0, filtered_count - max_visible);
			} else {
				start = MIN(selected, MAX(0, filtered_count - max_visible));
			}
			dirty = true;
		} else if (PAD_justPressed(BTN_B)) {
			show_menu = 0;
		} else if (PAD_justPressed(BTN_A)) {
			// Show detail view (returns updated index after navigation)
			selected = OptionAchievements_showDetail(selected);
			// Adjust scroll position if needed
			if (selected < start) {
				start = selected;
			} else if (selected >= start + max_visible) {
				start = selected - max_visible + 1;
			}
			dirty = true;
		} else if (PAD_justPressed(BTN_X)) {
			// Toggle mute for selected achievement
			if (filtered_count > 0) {
				const rc_client_achievement_t* ach = filtered[selected];
				RA_toggleAchievementMute(ach->id);
				dirty = true;
			}
		} else if (PAD_justPressed(BTN_Y)) {
			// Toggle filter: All <-> Locked Only
			ach_filter_locked_only = !ach_filter_locked_only;
			selected = 0;
			start = 0;
			filter_dirty = true;
		}

		PWR_update(&dirty, NULL, Menu_beforeSleep, Menu_afterSleep);
		if (UI_statusBarChanged())
			dirty = true;

		if (dirty) {
			end = MIN(start + max_visible, filtered_count);

			GFX_clear(screen);
			GFX_blitHardwareGroup(screen, 0);

			// the rows' pills 6 dp from each side of the screen, their badge, title and ">" on the side margin
			int ox = UI_listPillX();
			int mw = screen->w - UI_listEdgeInset() - ox;
			int row_height = SCALE1(BUTTON_SIZE);
			int selected_row = selected - start;
			int opt_pad = UI_listTextX() - ox;

			// Status text at top, aligned with hardware pill (not part of centered content)
			char status_text[64];
			snprintf(status_text, sizeof(status_text), "%u/%u unlocked", unlocked, total);
			SDL_Surface* status_surface = GFX_renderText(font.tiny, status_text, COLOR_WHITE);
			if (status_surface) {
				SDL_BlitSurface(status_surface, NULL, screen, &(SDL_Rect){
																  (screen->w - status_surface->w) / 2,
																  SCALE1(PADDING) + (SCALE1(PILL_SIZE) - status_surface->h) / 2 // Vertically centered with pill
															  });
				SDL_FreeSurface(status_surface);
			}

			// Calculate vertical centering for list only
			int top_margin = SCALE1(PADDING + PILL_SIZE);	 // Below hardware pill / status text
			int bottom_margin = SCALE1(PADDING + PILL_SIZE); // Above button hints
			int available_height = screen->h - top_margin - bottom_margin;

			// Content: just the visible rows
			int visible_rows = MIN(end - start, filtered_count);
			int list_height = visible_rows * row_height;

			// Center list vertically in available space
			int oy = top_margin + (available_height - list_height) / 2;

			// Draw achievement list rows
			for (int j = start, row = 0; j < end && j < filtered_count; j++, row++) {
				const rc_client_achievement_t* ach = filtered[j];
				bool is_muted = RA_isAchievementMuted(ach->id);
				bool is_selected = (row == selected_row);
				SDL_Color text_color = COLOR_WHITE;

				if (is_selected) {
					// the full-width pill; the text pill goes over it
					GFX_blitPillLight(ASSET_BUTTON, screen, &(SDL_Rect){ox, oy + SCALE1(row * BUTTON_SIZE), mw, row_height});
				}

				int arrow_width = 0;
				SDL_Surface* arrow = GFX_renderText(font.small, ">", COLOR_WHITE);
				if (arrow) {
					arrow_width = arrow->w;
					SDL_BlitSurface(arrow, NULL, screen, &(SDL_Rect){ox + mw - arrow->w - opt_pad, oy + SCALE1((row * BUTTON_SIZE) + 3)});
					SDL_FreeSurface(arrow);
				}

				int badge_display_size = SCALE1(BUTTON_SIZE - 4); // Badge sized to fit in row
				int mute_width = 0;
				if (is_muted) {
					GFX_measureText(font.tiny, "[M]", &mute_width, NULL);
					mute_width += SCALE1(4); // spacing
				}
				// The selected row's text pill without its title: badge + spacing + mute indicator + padding.
				// The title gets what is left of the row before the ">".
				int pill_base = opt_pad + badge_display_size + SCALE1(6) + mute_width + opt_pad;
				char title[256];
				GFX_fitTextCached(font.small, ach->title, title, sizeof(title), mw - opt_pad - arrow_width - pill_base, 0, NULL);
				int title_width = 0;
				GFX_measureText(font.small, title, &title_width, NULL);

				if (is_selected) {
					int pill_width = pill_base + title_width;

					GFX_blitPillDark(ASSET_BUTTON, screen, &(SDL_Rect){ox, oy + SCALE1(row * BUTTON_SIZE), pill_width, row_height});
					text_color = uintToColour(THEME_COLOR5_255);

					SDL_Surface* badge = RA_Badges_get(RA_getGameId(), ach->badge_name, !ach->unlocked);
					if (badge) {
						SDL_Rect badge_src = {0, 0, badge->w, badge->h};
						SDL_Rect badge_dst = {
							ox + opt_pad,
							oy + SCALE1(row * BUTTON_SIZE) + (row_height - badge_display_size) / 2,
							badge_display_size, badge_display_size};
						SDL_BlitScaled(badge, &badge_src, screen, &badge_dst);
					}

					SDL_Surface* title_text = GFX_renderText(font.small, title, text_color);
					if (title_text) {
						SDL_BlitSurface(title_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6), oy + SCALE1((row * BUTTON_SIZE) + 1)});
						SDL_FreeSurface(title_text);
					}

					if (is_muted) {
						SDL_Surface* mute_text = GFX_renderText(font.tiny, "[M]", text_color);
						if (mute_text) {
							SDL_BlitSurface(mute_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6) + title_width + SCALE1(4), oy + SCALE1((row * BUTTON_SIZE) + 3)});
							SDL_FreeSurface(mute_text);
						}
					}
				} else {
					// unselected: no pills
					SDL_Surface* badge = RA_Badges_get(RA_getGameId(), ach->badge_name, !ach->unlocked);
					if (badge) {
						SDL_Rect badge_src = {0, 0, badge->w, badge->h};
						SDL_Rect badge_dst = {
							ox + opt_pad,
							oy + SCALE1(row * BUTTON_SIZE) + (row_height - badge_display_size) / 2,
							badge_display_size, badge_display_size};
						SDL_BlitScaled(badge, &badge_src, screen, &badge_dst);
					}

					SDL_Surface* title_text = GFX_renderText(font.small, title, COLOR_WHITE);
					if (title_text) {
						SDL_BlitSurface(title_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6), oy + SCALE1((row * BUTTON_SIZE) + 1)});
						SDL_FreeSurface(title_text);
					}

					if (is_muted) {
						SDL_Surface* mute_text = GFX_renderText(font.tiny, "[M]", COLOR_WHITE);
						if (mute_text) {
							SDL_BlitSurface(mute_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6) + title_width + SCALE1(4), oy + SCALE1((row * BUTTON_SIZE) + 3)});
							SDL_FreeSurface(mute_text);
						}
					}
				}
			}

			// Button hints at bottom with dynamic Y button text
			char* hints[] = {"Y", ach_filter_locked_only ? "SHOW ALL" : "SHOW LOCKED", "X", "MUTE", NULL};
			UI_renderButtonHintBar(screen, hints);

			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_delay();
		}
	}

	// Cleanup
	free(all_achievements);
	free(filtered); // This was assigned to ach_menu_achievements
	ach_menu_achievements = NULL;
	ach_menu_count = 0;
	RA_destroyAchievementList(ach_list);

	return MENU_CALLBACK_NOP;
}
