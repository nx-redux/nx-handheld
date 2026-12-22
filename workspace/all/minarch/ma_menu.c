#include "ma_internal.h"
#include "ma_emutime.h"
#include "netplay.h"
#include "utils.h"
#include "shot_link.h"
#include "arcade_names.h"
#include "core_netplay.h"
#include "gbalink.h"
#include "ui_confirmdialog.h"
#include "config.h"
#include "ui_list.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ui_list_layout.h"
#include "settings_rows.h" // the Settings app's rows (../settings)
#include "ma_menu.h"
#include "ma_png.h"
#include "ma_present.h"
#include "ma_frontend_opts.h"
#include "ma_saves.h"
#include "ma_save_paths.h"
#include "ma_game.h"
#include "ma_config.h"
#include "ma_core.h"
#include "ma_video.h"
#include "ma_rewind.h"
#include "minarch.h"
#include "ra_integration.h"
#include "ra_badges.h"
#include "notification.h"
#include "netplay_helper.h"
#include <rcheevos/rc_client.h>
#include <SDL2/SDL_image.h>

// Achievement menu state (stored so on_confirm handler can access achievement data)
static const rc_client_achievement_list_t* ach_menu_list = NULL;
static const rc_client_achievement_t** ach_menu_achievements = NULL; // Flattened array for index lookup
static int ach_menu_count = 0;
static bool ach_filter_locked_only = false; // Y button toggle: show all or locked only


#define MENU_ITEM_COUNT 5
#define MENU_SLOT_COUNT 8

enum {
	ITEM_CONT,
	ITEM_SAVE,
	ITEM_LOAD,
	ITEM_OPTS,
	ITEM_QUIT,
};

#define MENU_MAX_DISCS 64 // floppy sets run past 10 disks

// TODO: I don't love how overloaded this has become
static struct {
	SDL_Surface* bitmap;
	char* items[MENU_ITEM_COUNT];
	char* disc_paths[MENU_MAX_DISCS];
	char minui_dir[MAX_PATH];
	char slot_path[MAX_PATH];
	char base_path[MAX_PATH];
	char bmp_path[MAX_PATH];
	char txt_path[MAX_PATH];
	int disc;
	int total_discs;
	int slot;
	int save_exists;
	int preview_exists;
} menu = {
	.bitmap = NULL,
	.disc = -1,
	.total_discs = 0,
	.save_exists = 0,
	.preview_exists = 0,

	.items = {
		[ITEM_CONT] = "Continue",
		[ITEM_SAVE] = "Save",
		[ITEM_LOAD] = "Load",
		[ITEM_OPTS] = "Options",
		[ITEM_QUIT] = "Quit",
	}};

static bool menuDiscCb(const char* disc_path, int index, void* ctx) {
	(void)index;
	(void)ctx;
	if (menu.total_discs >= MENU_MAX_DISCS)
		return false;
	char* path = strdup(disc_path);
	if (!path)
		return false;
	menu.disc_paths[menu.total_discs] = path;
	if (exactMatch((char*)disc_path, game.path))
		menu.disc = menu.total_discs;
	menu.total_discs += 1;
	return true;
}

// Point menu.disc at the disc that is actually running. Called after every
// Game_changeDisc (success or not) so the disc markers written by the next
// save name the loaded disc.
static void Menu_syncDiscIndex(void) {
	int idx = SavePaths_discIndex(menu.disc_paths, menu.total_discs, game.path);
	if (idx >= 0)
		menu.disc = idx;
}

static void initFrontendVersionDesc(void);

void Menu_init(void) {
	initFrontendVersionDesc();
	// A crash during bind capture can leave the OSD suppress flag behind;
	// /tmp survives until reboot, so clear it on every launch
	unlink(OSD_SUPPRESS_PATH);

	SDL_FillRect(screen, NULL, SDL_MapRGBA(screen->format, 0, 0, 0, 0));

	char emu_name[MAX_PATH]; // getEmuName requires MAX_PATH buffers
	getEmuName(game.path, emu_name);
	// A netplay client on the host's save keeps its slot markers beside its
	// isolated states (see Core_open), so NextUI never lists them as its own.
	const char* netplay_saves = getenv("NETPLAY_SAVES_DIR");
	if (netplay_saves && netplay_saves[0]) {
		snprintf(menu.minui_dir, sizeof(menu.minui_dir), "%s/minui", netplay_saves);
		mkdir_p(menu.minui_dir);
	} else {
		char resume_tag[MAX_PATH]; // native PICO-8 keeps its markers apart from fake08's
		ROM_resumeTag(emu_name, resume_tag, sizeof(resume_tag));
		snprintf(menu.minui_dir, sizeof(menu.minui_dir), "%s/.minui/%s", SHARED_USERDATA_PATH, resume_tag);
		mkdir(menu.minui_dir, 0755);
	}

	// always sanitized/outer name, to keep main UI from having to inspect archives
	snprintf(menu.slot_path, sizeof(menu.slot_path), "%s/%s.txt", menu.minui_dir, game.name);

	if (simple_mode)
		menu.items[ITEM_OPTS] = "Reset";

	if (game.m3u_path[0]) {
		strcpy(menu.base_path, game.m3u_path);
		char* tmp = strrchr(menu.base_path, '/');
		if (tmp)
			tmp[1] = '\0';
		M3U_forEachDisc(game.m3u_path, menuDiscCb, NULL);
	}
}
void Menu_quit(void) {
	for (int i = 0; i < menu.total_discs; i++) {
		free(menu.disc_paths[i]);
		menu.disc_paths[i] = NULL;
	}
	menu.total_discs = 0;
}
void Menu_beforeSleep() {
	SRAM_write();
	RTC_write();
	if (Multiplayer_isActive()) {
		// No state, no auto-resume: a netplay session can't be resumed, and
		// serializing flycast stops its emulator, which silently ends GGPO.
		// Sleeping (or powering off) in a core-run session is leaving it: tell
		// the other player now, and quit to the list on wake.
		if (CoreNetplay_isActive()) {
			CoreNetplay_byeSend(CORE_NETPLAY_BYE_PORT);
			quit = 1;
		}
	} else {
		State_autosave();
		// a netplay client's autosave holds the host's data in /tmp: nothing
		// NextUI should resume into
		if (prefixMatch(SDCARD_PATH, game.path) && Menu_netplaySavesMode() != NETPLAY_SAVES_COPY)
			putFile(AUTO_RESUME_PATH, game.path + strlen(SDCARD_PATH));
	}

	PWR_setCPUSpeed(CPU_SPEED_MENU);
}
NetplaySavesMode Menu_netplaySavesMode(void) {
	return SavePaths_netplayMode(getenv("NETPLAY_ROLE"), getenv("NETPLAY_SAVES_DIR"));
}
// A session on the device's own save (link sessions, the lockstep host) writes
// that save but never an auto-resume state, so the one from before the session
// would resume the game to before it, and the next in-game save would then
// undo the session (a trade, say). Drop it, and the markers that point at it,
// as the session starts so a crash or flat battery mid-session is covered too.
// Manual slots (0-8) are never touched.
void Menu_dropAutoResumeForSession(void) {
	if (Menu_netplaySavesMode() != NETPLAY_SAVES_REAL)
		return;

	char removed[MAX_PATH] = "";
	char path[MAX_PATH];
	// a truncated path could name a manual slot: leave the state alone then
	if (State_getSlotPath(AUTO_RESUME_SLOT, path) != 0)
		LOG_error("Netplay: auto-resume state path too long for %s, state kept\n", game.name);
	else if (unlink(path) == 0)
		strcat(removed, " state");
	snprintf(path, sizeof(path), "%s/%s.%d.bmp", menu.minui_dir, game.name, AUTO_RESUME_SLOT);
	if (unlink(path) == 0)
		strcat(removed, " preview");
	snprintf(path, sizeof(path), "%s/%s.%d.txt", menu.minui_dir, game.name, AUTO_RESUME_SLOT);
	if (unlink(path) == 0)
		strcat(removed, " disc-marker");
	// the RESUME slot file only when it points at the auto slot just removed
	if (exists(menu.slot_path) && getInt(menu.slot_path) == AUTO_RESUME_SLOT && unlink(menu.slot_path) == 0)
		strcat(removed, " slot-file");
	if (exists(AUTO_RESUME_PATH)) {
		char marker[MAX_PATH];
		getFile(AUTO_RESUME_PATH, marker, sizeof(marker));
		if (SavePaths_autoResumeIsGame(marker, game.path, SDCARD_PATH) && unlink(AUTO_RESUME_PATH) == 0)
			strcat(removed, " auto_resume.txt");
	}
	LOG_info("Netplay: session on the real save, dropped auto-resume for %s:%s\n", game.name, removed[0] ? removed : " (none)");
}
void Menu_afterSleep() {
	// a netplay client never writes it (Menu_beforeSleep), so never drops it
	if (Menu_netplaySavesMode() != NETPLAY_SAVES_COPY)
		unlink(AUTO_RESUME_PATH);
	setOverclock(overclock);
	EmuTime_reset();
}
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

static int OptionAchievements_showDetail(MenuList* list, int i) {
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
			SDL_Surface* points_text = GFX_renderText(font.tiny, points_str, COLOR_LIGHT_TEXT);
			if (points_text) {
				SDL_BlitSurface(points_text, NULL, detail_canvas, &(SDL_Rect){center_x - points_text->w / 2, content_y});
				content_y += points_text->h + SCALE1(2);
				SDL_FreeSurface(points_text);
			}

			// Unlock time or progress (smaller font, gray)
			if (ach->unlocked && ach->unlock_time > 0) {
				struct tm* tm_info = localtime(&ach->unlock_time);
				char time_buf[64];
				strftime(time_buf, sizeof(time_buf), "Unlocked %B %d %Y, %I:%M%p", tm_info);
				SDL_Surface* time_text = GFX_renderText(font.tiny, time_buf, COLOR_LIGHT_TEXT);
				if (time_text) {
					SDL_BlitSurface(time_text, NULL, detail_canvas, &(SDL_Rect){center_x - time_text->w / 2, content_y});
					content_y += time_text->h + SCALE1(2);
					SDL_FreeSurface(time_text);
				}
			} else if (ach->measured_progress[0]) {
				char progress_buf[64];
				snprintf(progress_buf, sizeof(progress_buf), "Progress: %s", ach->measured_progress);
				SDL_Surface* progress_text = GFX_renderText(font.tiny, progress_buf, COLOR_LIGHT_TEXT);
				if (progress_text) {
					SDL_BlitSurface(progress_text, NULL, detail_canvas, &(SDL_Rect){center_x - progress_text->w / 2, content_y});
					content_y += progress_text->h + SCALE1(2);
					SDL_FreeSurface(progress_text);
				}
			}

			// Unlock rate/rarity (smaller font, gray)
			if (ach->rarity > 0) {
				char rarity_buf[32];
				snprintf(rarity_buf, sizeof(rarity_buf), "%.2f%% unlock rate", ach->rarity);
				SDL_Surface* rarity_text = GFX_renderText(font.tiny, rarity_buf, COLOR_LIGHT_TEXT);
				if (rarity_text) {
					SDL_BlitSurface(rarity_text, NULL, detail_canvas, &(SDL_Rect){center_x - rarity_text->w / 2, content_y});
					content_y += rarity_text->h + SCALE1(2);
					SDL_FreeSurface(rarity_text);
				}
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
				SDL_Surface* type_text = GFX_renderText(font.tiny, type_str, COLOR_LIGHT_TEXT);
				if (type_text) {
					SDL_BlitSurface(type_text, NULL, detail_canvas, &(SDL_Rect){center_x - type_text->w / 2, content_y});
					content_y += type_text->h + SCALE1(2);
					SDL_FreeSurface(type_text);
				}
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

static int OptionAchievements_openMenu(MenuList* list, int i) {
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

	// Clean up any previous achievement list
	if (ach_menu_list) {
		RA_destroyAchievementList(ach_menu_list);
		ach_menu_list = NULL;
	}
	if (ach_menu_achievements) {
		free(ach_menu_achievements);
		ach_menu_achievements = NULL;
	}
	ach_menu_count = 0;

	// Create achievement list grouped by lock state
	ach_menu_list = (const rc_client_achievement_list_t*)RA_createAchievementList(
		RC_CLIENT_ACHIEVEMENT_CATEGORY_CORE, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_LOCK_STATE);

	if (!ach_menu_list) {
		Menu_message("Failed to load achievements", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}

	// Count total achievements across all buckets and build flattened array
	int total_achievements = 0;
	for (uint32_t b = 0; b < ach_menu_list->num_buckets; b++) {
		total_achievements += ach_menu_list->buckets[b].num_achievements;
	}

	if (total_achievements == 0) {
		RA_destroyAchievementList(ach_menu_list);
		ach_menu_list = NULL;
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
		RA_destroyAchievementList(ach_menu_list);
		ach_menu_list = NULL;
		Menu_message("Failed to load achievements", (char*[]){"B", "BACK", NULL});
		return MENU_CALLBACK_NOP;
	}
	int idx = 0;
	uint32_t subset = 0;
	for (uint32_t b = 0; b < ach_menu_list->num_buckets && idx < total_achievements; b++) {
		const rc_client_achievement_bucket_t* bucket = &ach_menu_list->buckets[b];
		// buckets come subset by subset (subset_id is 0 when the game has only one)
		if (b > 0 && bucket->subset_id != ach_menu_list->buckets[b - 1].subset_id)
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
				RA_destroyAchievementList(ach_menu_list);
				ach_menu_list = NULL;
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
			selected = OptionAchievements_showDetail(NULL, selected);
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
					// Gray pill background for full row width (like MENU_FIXED selected)
					GFX_blitPillLight(ASSET_BUTTON, screen, &(SDL_Rect){ox, oy + SCALE1(row * BUTTON_SIZE), mw, row_height});
				}

				// Draw ">" on the right side (always white)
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
					// White pill for the text area with icon (like MENU_FIXED selected text pill)
					int pill_width = pill_base + title_width;

					GFX_blitPillDark(ASSET_BUTTON, screen, &(SDL_Rect){ox, oy + SCALE1(row * BUTTON_SIZE), pill_width, row_height});
					text_color = uintToColour(THEME_COLOR5_255);

					// Badge icon inside the white pill
					SDL_Surface* badge = RA_Badges_get(RA_getGameId(), ach->badge_name, !ach->unlocked);
					if (badge) {
						SDL_Rect badge_src = {0, 0, badge->w, badge->h};
						SDL_Rect badge_dst = {
							ox + opt_pad,
							oy + SCALE1(row * BUTTON_SIZE) + (row_height - badge_display_size) / 2,
							badge_display_size, badge_display_size};
						SDL_BlitScaled(badge, &badge_src, screen, &badge_dst);
					}

					// Title text
					SDL_Surface* title_text = GFX_renderText(font.small, title, text_color);
					if (title_text) {
						SDL_BlitSurface(title_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6), oy + SCALE1((row * BUTTON_SIZE) + 1)});
						SDL_FreeSurface(title_text);
					}

					// Mute indicator inside the pill
					if (is_muted) {
						SDL_Surface* mute_text = GFX_renderText(font.tiny, "[M]", text_color);
						if (mute_text) {
							SDL_BlitSurface(mute_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6) + title_width + SCALE1(4), oy + SCALE1((row * BUTTON_SIZE) + 3)});
							SDL_FreeSurface(mute_text);
						}
					}
				} else {
					// Unselected row - just badge + title + mute indicator, no pills

					// Badge icon
					SDL_Surface* badge = RA_Badges_get(RA_getGameId(), ach->badge_name, !ach->unlocked);
					if (badge) {
						SDL_Rect badge_src = {0, 0, badge->w, badge->h};
						SDL_Rect badge_dst = {
							ox + opt_pad,
							oy + SCALE1(row * BUTTON_SIZE) + (row_height - badge_display_size) / 2,
							badge_display_size, badge_display_size};
						SDL_BlitScaled(badge, &badge_src, screen, &badge_dst);
					}

					// Title text (theme color for unselected)
					SDL_Surface* title_text = GFX_renderText(font.small, title, COLOR_WHITE);
					if (title_text) {
						SDL_BlitSurface(title_text, NULL, screen, &(SDL_Rect){ox + opt_pad + badge_display_size + SCALE1(6), oy + SCALE1((row * BUTTON_SIZE) + 1)});
						SDL_FreeSurface(title_text);
					}

					// Mute indicator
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
	if (ach_menu_list) {
		RA_destroyAchievementList(ach_menu_list);
		ach_menu_list = NULL;
	}

	return MENU_CALLBACK_NOP;
}

// Frontend hint: the release tag ("NX Redux (v1.8.0)") when version.txt has
// one, otherwise the compiled-in date+hash that identifies dev builds.
static char frontend_version_desc[64] = "NX Redux (" BUILD_DATE " " BUILD_HASH ")";
static void initFrontendVersionDesc(void) {
	char version_path[MAX_PATH];
	snprintf(version_path, sizeof(version_path), "%sversion.txt", ROOT_SYSTEM_PATH);
	FILE* f = fopen(version_path, "r");
	if (!f)
		return;
	char line[64];
	char tag[64] = {0};
	int line_num = 0;
	while (fgets(line, sizeof(line), f) && line_num < 3) {
		line_num++;
		if (line_num == 3) {
			int len = (int)strlen(line);
			while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
				line[--len] = '\0';
			strncpy(tag, line, sizeof(tag) - 1);
		}
	}
	fclose(f);
	if (tag[0] && strcmp(tag, "untagged") != 0)
		snprintf(frontend_version_desc, sizeof(frontend_version_desc), "NX Redux (%s)", tag);
}

// options_menu index of Achievements (Save Changes follows it, or takes its
// place while RA is off)
#define OPTIONS_RA_INDEX 6
static MenuList options_menu = {
	.type = MENU_LIST,
	.title = "Options",
	.items = (MenuItem[]){
		{"Frontend", frontend_version_desc, .on_confirm = OptionFrontend_openMenu},
		// Core options that apply without a core restart; the full set (incl.
		// restart-only options) lives in the pre-launch editor (options.elf)
		{"Core Options", (char*)core.version, .on_confirm = OptionEmulator_openMenu},
		{"Shaders", .on_confirm = OptionShaders_openMenu},
		{"Cheats", .on_confirm = OptionCheats_openMenu},
		{"Controls", .on_confirm = OptionControls_openMenu},
		{"Shortcuts", .on_confirm = OptionShortcuts_openMenu},
		{"Achievements", .on_confirm = OptionAchievements_openMenu},
		{"Save Changes", .on_confirm = OptionSaveChanges_openMenu},
		{NULL},
		{NULL},
	}};

// Track the index of Save Changes menu item (changes based on RA visibility)
static int save_changes_index = OPTIONS_RA_INDEX + 1;

// Update options menu visibility based on RA enable state
void Options_updateVisibility(void) {
	if (CFG_getRAEnable()) {
		// RA enabled: Achievements, then Save Changes
		options_menu.items[OPTIONS_RA_INDEX].name = "Achievements";
		options_menu.items[OPTIONS_RA_INDEX].on_confirm = OptionAchievements_openMenu;
		options_menu.items[OPTIONS_RA_INDEX + 1].name = "Save Changes";
		options_menu.items[OPTIONS_RA_INDEX + 1].on_confirm = OptionSaveChanges_openMenu;
		save_changes_index = OPTIONS_RA_INDEX + 1;
	} else {
		// RA disabled: hide Achievements, move Save Changes up
		options_menu.items[OPTIONS_RA_INDEX].name = "Save Changes";
		options_menu.items[OPTIONS_RA_INDEX].desc = NULL;
		options_menu.items[OPTIONS_RA_INDEX].on_confirm = OptionSaveChanges_openMenu;
		options_menu.items[OPTIONS_RA_INDEX + 1].name = NULL;
		options_menu.items[OPTIONS_RA_INDEX + 1].on_confirm = NULL;
		save_changes_index = OPTIONS_RA_INDEX;
	}
}

void OptionSaveChanges_updateDesc(void) {
	options_menu.items[save_changes_index].desc = getSaveDesc();
}

// Update the Achievements menu item to show count (only when RA enabled)
static char ach_desc_buffer[64] = {0};
void OptionAchievements_updateDesc(void) {
	if (!CFG_getRAEnable())
		return;

	if (RA_isGameLoaded()) {
		uint32_t unlocked, total;
		RA_getAchievementSummary(&unlocked, &total);
		if (total > 0) {
			snprintf(ach_desc_buffer, sizeof(ach_desc_buffer), "%u / %u unlocked", unlocked, total);
			options_menu.items[OPTIONS_RA_INDEX].desc = ach_desc_buffer;
			return;
		}
		options_menu.items[OPTIONS_RA_INDEX].desc = (char*)"No achievements yet";
		return;
	}
	options_menu.items[OPTIONS_RA_INDEX].desc = RA_isGameUnknown() ? (char*)"Game not recognized" : NULL;
}

// Arcade zips without a map.txt alias get the title the launcher shows for them
// (.system/res/arcade/<TAG>.txt, keyed by the Roms folder's tag), so the menu
// says "Metal Slug 6" rather than "mslug6". Leaves name alone otherwise. The
// table is only read for .zip/.7z files, once per game: the answer is cached by
// ROM path, so later menu opens don't re-parse it (FBN.txt has ~8000 lines).
static void getArcadeTitle(const char* path, char* name) {
	static char cached_path[MAX_PATH];
	static char cached_title[MAX_PATH]; // "" = the table has no title for it
	if (!ArcadeNames_isArcadeFile(baseName(path)))
		return;
	if (strcmp(cached_path, path) != 0) {
		cached_title[0] = '\0';
		char tag[MAX_PATH];
		getEmuName(path, tag);
		char table_path[MAX_PATH];
		snprintf(table_path, sizeof(table_path), "%s/arcade/%s.txt", RES_PATH, ArcadeNames_tableTag(tag));
		ArcadeNames* names = ArcadeNames_load(table_path);
		const char* title = ArcadeNames_get(names, baseName(path));
		if (title && strcmp(title, ".") != 0)
			snprintf(cached_title, sizeof(cached_title), "%s", title);
		ArcadeNames_free(names);
		snprintf(cached_path, sizeof(cached_path), "%s", path);
	}
	if (cached_title[0])
		snprintf(name, MAX_PATH, "%s", cached_title);
}


// ---- Options pages: the Settings app's rows (../settings/settings_rows) ----
//
// Every options page (Options, Frontend, Core Options, Shaders, Cheats, Controls, Shortcuts, Save Changes) draws its
// MenuItems as Settings rows and takes their input: a value row changes through A (a switch flips, segments or a
// stepped value start editing with LEFT / RIGHT, a longer list opens the picker), X opens the help card when the
// description doesn't fit under the row. A binding page (MENU_INPUT) keeps A to set and X to clear.

// The page drawn and its rows, rebuilt from the MenuItems before every draw
typedef struct {
	MenuList* list;
	SettingsPage page;
	SettingItem* rows;
	int cap;
	char (*descs)[1024]; // a row's description, its line breaks inside a sentence joined (SR_helpFlow)
	char (*shorts)[256]; // its first sentence
	int editing;		 // the row being edited (-1 none)
	SDL_Rect sel_rect;	 // the selected row's plate, for the help card
	bool info_cut;		 // its description doesn't fit under it
} MenuRows;

static int menu_value_count(char** values) {
	int n = 0;
	while (values && values[n])
		n++;
	return n;
}

static bool menu_rows_grow(MenuRows* m, int count) {
	if (count + 1 <= m->cap)
		return true;
	int cap = count + 16;
	SettingItem* rows = realloc(m->rows, (size_t)cap * sizeof(*rows));
	if (!rows)
		return false;
	m->rows = rows;
	char (*descs)[1024] = realloc(m->descs, (size_t)cap * sizeof(*descs));
	if (!descs)
		return false;
	m->descs = descs;
	char (*shorts)[256] = realloc(m->shorts, (size_t)cap * sizeof(*shorts));
	if (!shorts)
		return false;
	m->shorts = shorts;
	m->cap = cap;
	return true;
}

// Marks a binding page's rows: X clears them (Menu_options does it), so a description that doesn't fit gets no card
static void menu_x_clears(void) {}

// Row i from MenuItem i: a value row (CYCLE over its values), a binding (its button as a value), a row that opens a
// page (›), an action, or a plain row. Its description: the whole one under the row when it fits there, else in the X
// card with its first sentence under the row; one that only repeats the name, none.
static void menu_row(MenuRows* m, int i, bool waiting) {
	MenuList* list = m->list;
	MenuItem* mi = &list->items[i];
	SettingItem* r = &m->rows[i];
	memset(r, 0, sizeof(*r));
	r->name = mi->name;
	r->visible = 1;
	const char* desc = mi->full && mi->full[0] ? mi->full : mi->desc;
	if (desc && desc[0] && !SR_descRedundant(mi->name, desc)) {
		// the texts carry hard line breaks for a full-width layout: a sentence reflows to the row's width
		snprintf(m->descs[i], sizeof(m->descs[i]), "%s", desc);
		SR_helpFlow(m->descs[i]);
		r->desc = m->descs[i];
		if (SR_descFirstSentence(r->desc, m->shorts[i], sizeof(m->shorts[i])))
			r->desc_short = m->shorts[i];
	}
	if (list->type == MENU_INPUT)
		r->on_clear = menu_x_clears;

	if (waiting) {
		r->type = ITEM_STATIC;
		snprintf(r->display_text, sizeof(r->display_text), "...");
	} else if (mi->values && mi->values != button_labels) {
		r->type = ITEM_CYCLE;
		r->labels = (const char**)mi->values;
		r->label_count = menu_value_count(mi->values);
		r->current_idx = mi->value >= 0 && mi->value < r->label_count ? mi->value : 0;
	} else if (mi->values == button_labels) {
		r->type = ITEM_STATIC;
		int n = menu_value_count(mi->values);
		snprintf(r->display_text, sizeof(r->display_text), "%s",
				 mi->value >= 0 && mi->value < n ? PAD_buttonLabel(mi->values[mi->value]) : "");
	} else if (mi->submenu || mi->on_confirm || (list->on_confirm && list->type != MENU_LIST))
		r->type = ITEM_SUBMENU; // opens a page (a category, a list's own page)
	else if (list->on_confirm)
		r->type = ITEM_BUTTON; // a list action (Save Changes)
	else
		r->type = ITEM_STATIC;
}

// Every row and the page: before a draw. Between draws the input only asks about the selected row (menu_row).
static void menu_rows_build(MenuRows* m, int count, int selected, bool await_input) {
	for (int i = 0; i < count; i++)
		menu_row(m, i, await_input && i == selected);
	SettingsPage* p = &m->page;
	p->title = m->list->title;
	p->items = m->rows;
	p->item_count = count;
	p->max_items = count;
	p->selected = selected;
	p->dynamic_start = -1;
	// a titled list's desc covers the whole page: its description over the rows
	p->desc = m->list->title && m->list->desc && m->list->desc[0] ? m->list->desc : NULL;
}

// The page without its hint bar (a modal's backdrop too): on solid black (no game behind an options page, as Settings
// draws), the title, the rows
static void menu_draw_page(SDL_Surface* dst, void* ctx) {
	MenuRows* m = ctx;
	MenuList* list = m->list;
	GFX_clear(dst);
	SDL_FillRect(dst, NULL, SDL_MapRGBA(dst->format, 0, 0, 0, 255)); // opaque: covers the game's layer under it
	// A page inside Options names it: "Options | Core Options"; the Options page itself is plain "Options". A list
	// without a title shows its desc there.
	if (list->title && strcmp(list->title, "Options") != 0)
		UI_renderMenuBarPage(dst, "Options", list->title);
	else
		UI_renderMenuBar(dst, list->title ? list->title : (list->desc ? list->desc : ""));
	bool titled = (list->title && list->title[0]) || (list->desc && list->desc[0]);
	int top = SettingsRows_listTop(dst, titled);
	SettingsRows_render(dst, &m->page, top, UI_buttonHintBarTop(dst->h), m->editing, &m->sel_rect, &m->info_cut);
}

// MenuItem i's value set to choice idx and its change handler run (the row's or the list's)
static void menu_set_value(MenuList* list, int i, int idx) {
	MenuItem* item = &list->items[i];
	if (item->value == idx)
		return;
	item->value = idx;
	if (item->on_change)
		item->on_change(list, i);
	else if (list->on_change)
		list->on_change(list, i);
}

// The X help card: the selected row's whole description
static void menu_help(MenuRows* m, const SettingItem* row) {
	SettingsRows_help(screen, menu_draw_page, m, &m->sel_rect, row->name, row->desc);
}

// The index of the row whose MenuItem has key (-1 none)
static int menu_find_key(MenuItem* items, int count, const char* key) {
	for (int i = 0; key && i < count; i++)
		if (items[i].key && strcmp(items[i].key, key) == 0)
			return i;
	return -1;
}

int Menu_options(MenuList* list) {
	MenuItem* items = list->items;
	int type = list->type;

	bool dirty = true;
	int show_options = 1;
	IndicatorType show_settings = INDICATOR_NONE;
	int await_input = 0;

	MenuRows m = {.list = list, .editing = -1};
	int count;
	for (count = 0; items[count].name; count++)
		;
	int selected = 0;

	OptionSaveChanges_updateDesc();
	OptionAchievements_updateDesc();
	// a sleep or power-off from the picker or the help card saves the game as this loop's own does
	SettingsRows_setSleepHooks(Menu_beforeSleep, Menu_afterSleep);
	if (menu_rows_grow(&m, count))
		menu_rows_build(&m, count, selected, false);
	else
		show_options = 0;

	int defer_menu = false;
	while (show_options) {
		if (await_input) {
			defer_menu = true;
			list->on_confirm(list, selected);

			selected += 1;
			if (selected >= count)
				selected = 0;
			dirty = true;
			await_input = false;
		}

		GFX_startFrame();
		PAD_poll();

		// the selected row as it stands, for the control its input asks about
		MenuItem* item = count > 0 ? &items[selected] : NULL;
		SettingItem* row = count > 0 ? &m.rows[selected] : NULL;
		if (row)
			menu_row(&m, selected, false);
		bool value_row = item && item->values && item->values != button_labels;
		int n_values = value_row ? menu_value_count(item->values) : 0;
		// a change handler may rebuild the rows (the Shaders page shows Shader settings and the slots by the count):
		// the selection and the edit follow the row's key
		int sel_before = selected;
		const char* sel_key = item ? item->key : NULL;

		if (m.editing >= 0) {
			// editing: LEFT / RIGHT step (L1 / R1 by 10) and apply at once, stopping at the ends; A or B ends; X still
			// opens the help card
			int step = 0;
			if (PAD_justRepeated(BTN_RIGHT) || PAD_justRepeated(BTN_R1))
				step = PAD_justRepeated(BTN_R1) ? 10 : 1;
			else if (PAD_justRepeated(BTN_LEFT) || PAD_justRepeated(BTN_L1))
				step = PAD_justRepeated(BTN_L1) ? -10 : -1;
			if (step && value_row) {
				menu_set_value(list, selected, settings_index_step_clamped(item->value, step, n_values));
				dirty = true;
			}
			if (PAD_justPressed(BTN_A) || PAD_justPressed(BTN_B)) {
				m.editing = -1;
				dirty = true;
			} else if (PAD_justPressed(BTN_X) && m.info_cut && row && row->desc) {
				menu_help(&m, row);
				dirty = true;
			}
		} else if (PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN)) {
			bool up = PAD_justRepeated(BTN_UP);
			if (up != (bool)PAD_justRepeated(BTN_DOWN)) {
				selected += up ? -1 : 1;
				if (selected < 0)
					selected = count - 1;
				if (selected >= count)
					selected = 0;
				dirty = true;
			}
		} else if (PAD_justPressed(BTN_B)) {
			show_options = 0;
		} else if (PAD_justPressed(BTN_A) && item) {
			int result = MENU_CALLBACK_NOP;
			// a value row with its own A (Shaders preset: the live preview) keeps it
			SRControl ctrl = value_row ? SettingsRows_control(screen, row) : SR_NONE;
			SRPadA pa = value_row && !item->on_confirm ? SR_padA(row, ctrl) : SR_A_OWN;
			if (pa == SR_A_FLIP)
				menu_set_value(list, selected, (item->value + 1) % (n_values > 0 ? n_values : 1));
			else if (pa == SR_A_EDIT)
				m.editing = selected;
			else if (pa == SR_A_PICK) {
				int idx = SettingsRows_pick(screen, menu_draw_page, &m, item->name, (const char* const*)item->values,
											n_values, item->value);
				if (idx >= 0)
					menu_set_value(list, selected, idx);
			} else if (item->on_confirm)
				result = item->on_confirm(list, selected); // item-specific action, eg. Save for all games
			else if (item->submenu)
				result = Menu_options(item->submenu); // drill down, eg. main options menu
			else if (list->on_confirm) {
				if (item->values == button_labels)
					await_input = 1; // button binding
				else
					result = list->on_confirm(list, selected); // list-specific action, eg. a category's page
			}
			if (result == MENU_CALLBACK_EXIT)
				show_options = 0;
			else {
				if (result == MENU_CALLBACK_NEXT_ITEM) {
					selected += 1;
					if (selected >= count)
						selected = 0;
				}
				dirty = true;
			}
		} else if (PAD_justPressed(BTN_X) && item) {
			if (type == MENU_INPUT) { // a binding: X clears it
				item->value = 0;
				if (item->on_change)
					item->on_change(list, selected);
				else if (list->on_change)
					list->on_change(list, selected);
				selected += 1;
				if (selected >= count)
					selected = 0;
				dirty = true;
			} else if (m.info_cut && row && row->desc) { // the "?": the whole description
				menu_help(&m, row);
				dirty = true;
			}
		}

		if (!defer_menu)
			PWR_update(&dirty, &show_settings, Menu_beforeSleep, Menu_afterSleep);

		// defer_menu suppresses power handling while the just-bound button (and
		// any held MENU modifier) is released. Clear it once input has settled
		// — keying off BTN_MENU alone left it stuck on forever when the user
		// bound a plain button without holding MENU, disabling sleep/power for
		// the rest of the options session.
		if (defer_menu && !PAD_anyPressed())
			defer_menu = false;

		// recount after a handler rebuilt the rows (a row past the new end has a NULL name), then put the selection
		// (and the edit) back on the row it was on
		items = list->items;
		for (count = 0; items[count].name; count++)
			;
		bool same_row = sel_key && selected < count && items[selected].key && strcmp(items[selected].key, sel_key) == 0;
		if (sel_key && selected == sel_before && !same_row) {
			int moved = menu_find_key(items, count, sel_key);
			if (moved >= 0) {
				if (m.editing == selected)
					m.editing = moved;
				selected = moved;
			}
		}
		if (selected >= count)
			selected = count - 1;
		if (selected < 0)
			selected = 0;
		if (m.editing >= count)
			m.editing = -1;
		if (!menu_rows_grow(&m, count))
			break;

		if (dirty) {
			menu_rows_build(&m, count, selected, await_input);
			menu_draw_page(screen, &m);

			// Bottom bar
			if (type == MENU_INPUT)
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "X", "CLEAR", "A", "SET", NULL});
			else {
				const char* hints[12];
				SettingItem* sel = count > 0 ? &m.rows[selected] : NULL;
				SR_hints(sel, sel ? SettingsRows_control(screen, sel) : SR_NONE, m.editing >= 0, m.info_cut, false,
						 "BACK", hints, (int)(sizeof(hints) / sizeof(hints[0])));
				UI_renderButtonHintBar(screen, (char**)hints);
			}

			GFX_flip(screen);
			dirty = false;
		} else {
			GFX_delay();
		}
	}

	free(m.rows);
	free(m.descs);
	free(m.shorts);
	return 0;
}

void Menu_initState(void) {
	if (exists(menu.slot_path))
		menu.slot = getInt(menu.slot_path);
	// The slot file may point at a hidden slot: RESUME_SLOT_DEFAULT (8) or the
	// AUTO_RESUME_SLOT (9) that a plain quit writes to. Neither is user-visible
	// in the Save/Load menu, so snap back to a regular slot (0-7) for the UI.
	// A corrupt slot file can also yield a negative value.
	if (menu.slot < 0 || menu.slot >= MENU_SLOT_COUNT)
		menu.slot = 0;

	menu.save_exists = 0;
	menu.preview_exists = 0;
}
void Menu_updateState(void) {
	int last_slot = state_slot;
	state_slot = menu.slot;

	char save_path[MAX_PATH];
	State_getPath(save_path);

	state_slot = last_slot;

	// always sanitized/outer name, to keep main UI from having to inspect archives
	snprintf(menu.bmp_path, sizeof(menu.bmp_path), "%s/%s.%d.bmp", menu.minui_dir, game.name, menu.slot);
	snprintf(menu.txt_path, sizeof(menu.txt_path), "%s/%s.%d.txt", menu.minui_dir, game.name, menu.slot);

	menu.save_exists = exists(save_path);
	menu.preview_exists = menu.save_exists && exists(menu.bmp_path);
}

typedef struct {
	char* pixels;		  // raw GL capture (ABGR8888), or NULL when surface is set
	SDL_Surface* surface; // ready-to-save surface the worker owns, or NULL
	char* path;
	int w;
	int h;
} SaveImageArgs;

// Wraps a raw GL-capture pixel buffer (ABGR8888, GFX_GL_screenCapture's format)
// in an SDL_Surface converted to `format`. Frees the intermediate raw surface;
// caller still owns (and must free) `pixels`.
static SDL_Surface* rawCaptureToSurface(unsigned char* pixels, int w, int h, Uint32 format) {
	SDL_Surface* rawSurface = SDL_CreateRGBSurfaceWithFormatFrom(
		pixels, w, h, 32, w * 4, SDL_PIXELFORMAT_ABGR8888);
	SDL_Surface* converted = rawSurface ? SDL_ConvertSurfaceFormat(rawSurface, format, 0) : NULL;
	SDL_FreeSurface(rawSurface);
	return converted;
}
int save_screenshot_thread(void* data) {
	PWR_pinHelperThread(); // minarch_cpu_affinity=big -> SLOW set (no-op otherwise)
	SaveImageArgs* args = (SaveImageArgs*)data;
	SDL_Surface* converted = args->surface ? args->surface
										   : rawCaptureToSurface(args->pixels, args->w, args->h, SDL_PIXELFORMAT_ARGB8888);

	if (converted && converted->format->format != SDL_PIXELFORMAT_ARGB8888) {
		SDL_Surface* argb = SDL_ConvertSurfaceFormat(converted, SDL_PIXELFORMAT_ARGB8888, 0);
		SDL_FreeSurface(converted);
		converted = argb;
	}
	if (!converted) {
		SDL_Log("Failed to convert screenshot surface: %s", SDL_GetError());
	} else if (PNG_saveRGB(args->path, converted->pixels, converted->w, converted->h, converted->pitch) != 0) {
		// zlib's fastest level: ~0.15 s for a 1280x720 frame where SDL_image took ~0.8 s (Smart Pro S)
		SDL_Log("Failed to save PNG: %s", args->path);
	}
	SDL_FreeSurface(converted);
	free(args->path);
	free(args->pixels);
	free(args);
	return 0;
}
SDL_Thread* screenshotsavethread;
// Hands `pixels` or `surface` (ownership passes here) to the PNG-save worker
// after any previous save finishes. Without memory for the hand-off the image
// is dropped; without a thread it is saved inline.
static void Menu_startImageSave(unsigned char* pixels, SDL_Surface* surface, int w, int h, const char* png_path) {
	SaveImageArgs* args = malloc(sizeof(SaveImageArgs));
	char* path = SDL_strdup(png_path);
	if (!args || !path) {
		SDL_Log("Out of memory saving %s", png_path);
		free(args);
		free(path);
		free(pixels);
		SDL_FreeSurface(surface);
		return;
	}
	args->pixels = pixels;
	args->surface = surface;
	args->w = w;
	args->h = h;
	args->path = path;
	Menu_waitScreenshotSave();
	screenshotsavethread = SDL_CreateThread(save_screenshot_thread, "SaveScreenshotThread", args);
	if (!screenshotsavethread)
		save_screenshot_thread(args); // frees args
}
// GL-captures the current frame, without notifications, and returns it as a converted SDL_Surface
// (caller owns and must SDL_FreeSurface it), or NULL on capture failure.
SDL_Surface* Menu_captureScreenSurface(Uint32 pixel_format) {
	Present_stop();
	int cw, ch;
	unsigned char* pixels = GFX_GL_screenCaptureClean(&cw, &ch); // no toasts baked into the picture
	if (!pixels)
		return NULL;
	SDL_Surface* converted = rawCaptureToSurface(pixels, cw, ch, pixel_format);
	free(pixels);
	return converted;
}
// GL-captures the current frame, without notifications, and hands it to the background PNG-save
// worker at `png_path`; waits for any previous save to finish first.
bool Menu_queueScreenshotSave(const char* png_path) {
	Present_stop();
	int cw, ch;
	unsigned char* pixels = GFX_GL_screenCaptureClean(&cw, &ch);
	if (!pixels) {
		SDL_Log("Failed to capture screenshot");
		return false;
	}
	Menu_startImageSave(pixels, NULL, cw, ch, png_path);
	return true;
}
// Hands a copy of `surface` to the background PNG-save worker at `png_path`.
// The in-game menu runs at a capped CPU clock, and a shader's scanlines or
// LCD grid leave no flat runs for the encoder, so saving the full-screen slot
// preview inline stalled Save for several seconds with a shader on.
static void Menu_queueSurfaceSave(SDL_Surface* surface, const char* png_path) {
	SDL_Surface* copy = SDL_ConvertSurface(surface, surface->format, 0);
	if (!copy) {
		SDL_Log("Failed to copy screenshot surface: %s", SDL_GetError());
		return;
	}
	Menu_startImageSave(NULL, copy, copy->w, copy->h, png_path);
}
// Blocks until a queued PNG save has finished writing, so its file can be read.
void Menu_waitScreenshotSave(void) {
	SDL_WaitThread(screenshotsavethread, NULL);
	screenshotsavethread = NULL;
}
void Menu_screenshot(void) {
	char rom_name[MAX_PATH]; // getDisplayName/getAlias can write up to MAX_PATH
	getDisplayName(game.alt_name, rom_name);
	getAlias(game.path, rom_name);

	time_t now = time(NULL);
	struct tm* t = localtime(&now);
	char buffer[100];
	strftime(buffer, sizeof(buffer), "%Y-%m-%d-%H-%M-%S", t);

	// Images/Screenshots, beside the L2+R2 daemon's shots, so the Image Viewer lists them
	mkdir_p(SCREENSHOTS_PATH);

	char png_path[MAX_PATH];
	if (snprintf(png_path, sizeof(png_path), "%s/%s.%s.png", SCREENSHOTS_PATH, rom_name, buffer) >= (int)sizeof(png_path))
		return; // a cut name would lose the .png
	// remember the game, for the Image Viewer's "Use as Game Art" (shot_link.h)
	if (Menu_queueScreenshotSave(png_path))
		ShotLink_write(png_path, game.path);

	// Show notification if enabled
	if (CFG_getNotifyScreenshot()) {
		Notification_push(NOTIFICATION_SETTING, "Screenshot saved", NULL);
	}
}
// X on Quit skips the autosave below, so it is only offered when there is one to skip.
static bool Menu_canAutosaveQuit(void) {
	// Block save states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return false;
	return core.serialize_size && core.serialize_size(); // core cannot save states otherwise
}
// Quit with A auto-saves to the hidden auto-resume slot with a switcher
// screenshot and repoints the .minui slot file at it, so RESUME always returns
// to the exact quit moment (parity with DC.pak's quit behavior). Without this,
// a bare quit leaves the switcher pointing at a stale (or no) state.
// Quitting from the menu: the screen as shown stays up while minarch exits
// and nextui starts on it (HELD_FRAME_PATH), instead of a fade to black. A BMP:
// encoding the PNG took ~0.3 s.
static void Menu_holdScreenForQuit(void) {
	// the display flips between two buffers, the one read back holding the frame
	// before (the previous item highlighted): show this one in both first
	GFX_flip(screen);
	GFX_flip(screen);
	SDL_Surface* shown = GFX_captureRendererToSurface();
	if (!shown)
		return;
	if (SDL_SaveBMP(shown, HELD_FRAME_BMP) == 0)
		putFile(HELD_FRAME_PATH, HELD_FRAME_BMP);
	SDL_FreeSurface(shown);
}
static void Menu_autosaveQuit(void) {
	if (!Menu_canAutosaveQuit())
		return;
	// leaving: the menu's low clock would only slow the save and the teardown
	PWR_setCPUSpeed(CPU_SPEED_PERFORMANCE);

	// disc path marker for multi-disc games, matching Menu_saveState
	if (menu.total_discs && menu.disc >= 0) {
		char txt_path[MAX_PATH];
		snprintf(txt_path, sizeof(txt_path), "%s/%s.%d.txt", menu.minui_dir, game.name, AUTO_RESUME_SLOT);
		char* disc_path = menu.disc_paths[menu.disc];
		putFile(txt_path, disc_path + strlen(menu.base_path));
	}

	// switcher screenshot for the auto slot; the menu is open, so menu.bitmap
	// holds the frame the user quit on. Encoded in the background (~0.3 s)
	// while minarch winds down; main waits for it before exiting
	if (menu.bitmap) {
		char bmp_path[MAX_PATH];
		snprintf(bmp_path, sizeof(bmp_path), "%s/%s.%d.bmp", menu.minui_dir, game.name, AUTO_RESUME_SLOT);
		Menu_queueSurfaceSave(menu.bitmap, bmp_path);
	}

	// only repoint RESUME at the auto slot if the state actually wrote —
	// minarch exits right after this, so state_slot needs no restoring
	state_slot = AUTO_RESUME_SLOT;
	if (State_write())
		putInt(menu.slot_path, AUTO_RESUME_SLOT);
}

const char* Menu_slotPreviewPath(void) {
	return menu.bmp_path;
}

void Menu_saveState(void) {
	// Block save states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return;

	Menu_updateState();

	if (menu.total_discs && menu.disc >= 0) {
		char* disc_path = menu.disc_paths[menu.disc];
		putFile(menu.txt_path, disc_path + strlen(menu.base_path));
	}

	// if already in menu use menu.bitmap instead for saving screenshots otherwise create new one on the fly
	if (newScreenshot) {
		Menu_queueScreenshotSave(menu.bmp_path);
		newScreenshot = 0;
	} else if (menu.bitmap) {
		Menu_queueSurfaceSave(menu.bitmap, menu.bmp_path);
	}

	state_slot = menu.slot;
	putInt(menu.slot_path, menu.slot);
	int success = State_write();

	// Show notification if enabled
	if (CFG_getNotifyManualSave()) {
		char msg[NOTIFICATION_MAX_MESSAGE];
		// User-facing slots are 1-8 (internal 0-7)
		snprintf(msg, sizeof(msg), success ? "State Saved - Slot %d" : "Save Failed - Slot %d", menu.slot + 1);
		Notification_push(NOTIFICATION_SAVE_STATE, msg, NULL);
	}
}
void Menu_loadState(void) {
	// Block load states during multiplayer - causes connection breaks
	if (Multiplayer_isActive())
		return;

	Menu_updateState();

	if (menu.save_exists) {
		int disc_changed = 0;
		if (menu.total_discs && menu.disc >= 0) {
			char slot_disc_name[MAX_PATH];
			slot_disc_name[0] = '\0'; // getFile writes nothing if the .txt is missing
			getFile(menu.txt_path, slot_disc_name, MAX_PATH);

			char slot_disc_path[MAX_PATH];
			if (slot_disc_name[0] == '/')
				snprintf(slot_disc_path, sizeof(slot_disc_path), "%s", slot_disc_name);
			else
				snprintf(slot_disc_path, sizeof(slot_disc_path), "%s%s", menu.base_path, slot_disc_name);

			char* disc_path = menu.disc_paths[menu.disc];
			if (!exactMatch(slot_disc_path, disc_path)) {
				int changed = Game_changeDisc(slot_disc_path);
				Menu_syncDiscIndex();
				if (!changed) {
					// wrong disc and no way to swap it - loading the state
					// anyway would silently mix disc and save
					Notification_push(NOTIFICATION_LOAD_STATE, "Load Failed - Wrong Disc", NULL);
					return;
				}
				disc_changed = 1;
			}
		}

		state_slot = menu.slot;
		putInt(menu.slot_path, menu.slot);
		int success;
		if (disc_changed) {
			// The pre-load state belongs to the disc that was just ejected.
			State_invalidateUndo();
			success = State_read();
		} else {
			success = State_readWithUndo();
		}
		// after a failed load the game plays on from where it was, unless its disc changed
		if (success || disc_changed)
			Rewind_on_state_change();

		// Show notification if enabled
		if (CFG_getNotifyLoad()) {
			char msg[NOTIFICATION_MAX_MESSAGE];
			// User-facing slots are 1-8 (internal 0-7)
			snprintf(msg, sizeof(msg), success ? "State Loaded - Slot %d" : "Load Failed - Slot %d", menu.slot + 1);
			Notification_push(NOTIFICATION_LOAD_STATE, msg, NULL);
		}
	}
}

void Menu_undoLoadState(void) {
	// Deserializing state during multiplayer breaks the active connection.
	if (Multiplayer_isActive())
		return;

	int success = State_undoLoad();

	// Hardcore mode emits its own achievement notification.
	if (CFG_getNotifyLoad() && !RA_isHardcoreModeActive()) {
		Notification_push(NOTIFICATION_LOAD_STATE,
						  success ? "Load State Undone" : "Nothing To Undo", NULL);
	}
}

// During any netplay session MENU only asks whether to leave: states, rewind
// and fast-forward are off anyway, and a menu left open stalls the other player.
// minarch's own engines pause both sides cleanly, so their dialog simply waits;
// a session the core runs itself (flycast GGPO) can't pause, the other
// player's game just waits for this one, so no answer within the grace ends
// the session (leaves), well before the core's disconnect timeout.
typedef struct {
	uint32_t start;
	uint32_t grace_ms;
	int seconds_left; // -1: no countdown
	bool menu_down;	  // MENU pressed while the dialog is up
} LeaveNetplayCtx;

static void leaveNetplay_render(SDL_Surface* dst, void* data) {
	LeaveNetplayCtx* ctx = data;
	char subtitle[128];
	if (ctx->seconds_left >= 0)
		snprintf(subtitle, sizeof(subtitle), "The other player is waiting: %d s left.", ctx->seconds_left);
	else
		snprintf(subtitle, sizeof(subtitle), "Leaving ends the netplay session.");
	UI_renderConfirmDialogHints(dst, "Leave netplay?", subtitle, (char*[]){"B", "CONTINUE", "A", "LEAVE", NULL});
}

static int leaveNetplay_handle(void* data) {
	LeaveNetplayCtx* ctx = data;
	if (Netplay_isConnected())
		Netplay_pollWhilePaused(); // keep the lockstep link alive, as the full menu did
	if (CoreNetplay_byePoll()) {   // the other player left meanwhile
		CoreNetplay_markEnded();
		return 1;
	}
	if (PAD_justPressed(BTN_A))
		return 1;
	if (PAD_justPressed(BTN_B))
		return 0;
	// MENU continues on its release: the game opens this dialog on a MENU
	// release (ma_input.c), so closing on the press let that same press's
	// release reopen it at once.
	if (PAD_justPressed(BTN_MENU))
		ctx->menu_down = true;
	if (ctx->menu_down && PAD_justReleased(BTN_MENU))
		return 0;
	if (ctx->seconds_left >= 0) {
		int left = CoreNetplay_leaveSecondsLeft(ctx->start, SDL_GetTicks(), ctx->grace_ms);
		if (left != ctx->seconds_left) {
			ctx->seconds_left = left;
			return UI_MODAL_DIRTY;
		}
	}
	return UI_MODAL_CONTINUE;
}

// true = leave the session (and the game)
static bool Menu_leaveNetplay(void) {
	// A GBA link peer waits too (GBALink_setPaused), for as long as its pause
	// lasts (GBALINK_PEER_PAUSE_MAX_MS / SIOLS_HOLD_MAX_US, 10 s past its grace).
	bool timed = CoreNetplay_isActive() || GBALink_isConnected();
	uint32_t grace = CoreNetplay_isActive() ? CORE_NETPLAY_LEAVE_GRACE_MS : GBALINK_LEAVE_GRACE_MS;
	LeaveNetplayCtx ctx = {SDL_GetTicks(), grace, timed ? (int)(grace / 1000) : -1};
	UI_ModalOpts opts = {
		.screen = screen,
		.render = leaveNetplay_render,
		.handle = leaveNetplay_handle,
		.ctx = &ctx,
		.timeout_ms = timed ? grace : 0, // expiry returns -1: leave
		.reset_pad = true,
	};
	return UI_modalLoop(&opts) != 0;
}

void Menu_notice(const char* title, const char* subtitle, int hold_ms) {
	Present_stop();
	if (screen->w != DEVICE_WIDTH || screen->h != DEVICE_HEIGHT)
		screen = GFX_resize(DEVICE_WIDTH, DEVICE_HEIGHT, DEVICE_PITCH);
	GFX_clearShaders();
	// the leave dialog's look, as a notice: no button row
	UI_renderConfirmDialogHints(screen, title, subtitle, (char*[]){NULL});
	GFX_flip(screen);
	if (hold_ms > 0)
		SDL_Delay(hold_ms);
}

void Menu_loop(void) {
	Present_stop(); // the menu draws (and reads the frame back) on this thread
	RA_onMenuOpen();
	// the slot previews below are read back from disk
	Menu_waitScreenshotSave();
	menu.bitmap = Menu_captureScreenSurface(SDL_PIXELFORMAT_ARGB8888);

	int restore_w = screen->w;
	int restore_h = screen->h;
	int restore_p = screen->pitch;
	if (restore_w != DEVICE_WIDTH || restore_h != DEVICE_HEIGHT) {
		screen = GFX_resize(DEVICE_WIDTH, DEVICE_HEIGHT, DEVICE_PITCH);
	}

	SRAM_write();
	RTC_write();
	if (!HAS_POWER_BUTTON)
		PWR_enableSleep();
	PWR_setCPUSpeed(CPU_SPEED_MENU); // set Hz directly

	GFX_setEffect(EFFECT_NONE);

	int rumble_strength = VIB_getStrength();
	VIB_setStrength(0);

	PWR_enableAutosleep();
	PAD_reset();

	// path and string things
	char* tmp;
	char rom_name[MAX_PATH]; // without extension or cruft
	getDisplayName(game.name, rom_name);
	if (!getAlias(game.path, rom_name))
		getArcadeTitle(game.path, rom_name);

	int rom_disc = -1;
	char disc_name[16];
	if (menu.total_discs) {
		rom_disc = menu.disc;
		sprintf(disc_name, "Disc %i", menu.disc + 1);
	}

	int selected = 0; // resets every launch
	Menu_initState();

	IndicatorType show_setting = INDICATOR_NONE;
	bool dirty = true;
	int ignore_menu = 0;
	int menu_start = 0;
	SDL_Surface* preview = SDL_CreateRGBSurface(SDL_SWSURFACE, DEVICE_WIDTH / 2, DEVICE_HEIGHT / 2, 32, RGBA_MASK_8888);
	char preview_path[MAX_PATH] = ""; // slot screenshot currently decoded into preview
	int preview_valid = 0;
	bool background_drawn = false; // menu.bitmap (the same for the whole menu) is on layer 1, untouched since
	unsigned background_serial = 0;

	//set vid.blit to null for menu drawing no need for blitrender drawing
	GFX_clearShaders();
	if (Multiplayer_isActive()) {
		// The GBA link peer was paused before we got here (minarch.c) and is
		// resumed after the menu's teardown; leaving resumes it first, so a
		// real-cable peer stuck mid-transfer ends as on a pulled cable.
		if (Menu_leaveNetplay()) {
			GBALink_setPaused(false);
			Netplay_quitAll(); // as the full menu's Quit: close the link cleanly
			quit = 1;
		}
		show_menu = 0; // straight to the teardown below
	}
	while (show_menu) {
		GFX_startFrame();
		uint32_t now = SDL_GetTicks();

		PAD_poll();

		if (Netplay_isConnected()) {
			Netplay_pollWhilePaused();
		}
		// keep RA moving while paused (login retries, server replies). Not
		// in the achievements page: its list points into the game data a
		// finishing load would replace.
		RA_idle();
		int mp_active = Multiplayer_isActive();

		if (PAD_justPressed(BTN_UP)) {
			do {
				selected -= 1;
				if (selected < 0)
					selected += MENU_ITEM_COUNT;
			} while (mp_active && (selected == ITEM_SAVE || selected == ITEM_LOAD));
			dirty = true;
		} else if (PAD_justPressed(BTN_DOWN)) {
			do {
				selected += 1;
				if (selected >= MENU_ITEM_COUNT)
					selected -= MENU_ITEM_COUNT;
			} while (mp_active && (selected == ITEM_SAVE || selected == ITEM_LOAD));
			dirty = true;
		} else if (PAD_justPressed(BTN_LEFT)) {
			if (menu.total_discs > 1 && selected == ITEM_CONT) {
				menu.disc -= 1;
				if (menu.disc < 0)
					menu.disc += menu.total_discs;
				dirty = true;
				sprintf(disc_name, "Disc %i", menu.disc + 1);
			} else if (selected == ITEM_SAVE || selected == ITEM_LOAD) {
				menu.slot -= 1;
				if (menu.slot < 0)
					menu.slot += MENU_SLOT_COUNT;
				dirty = true;
			}
		} else if (PAD_justPressed(BTN_RIGHT)) {
			if (menu.total_discs > 1 && selected == ITEM_CONT) {
				menu.disc += 1;
				if (menu.disc == menu.total_discs)
					menu.disc -= menu.total_discs;
				dirty = true;
				sprintf(disc_name, "Disc %i", menu.disc + 1);
			} else if (selected == ITEM_SAVE || selected == ITEM_LOAD) {
				menu.slot += 1;
				if (menu.slot >= MENU_SLOT_COUNT)
					menu.slot -= MENU_SLOT_COUNT;
				dirty = true;
			}
		}

		if (dirty && (selected == ITEM_SAVE || selected == ITEM_LOAD)) {
			Menu_updateState();
		}

		if (PAD_justPressed(BTN_B) || (BTN_WAKE != BTN_MENU && PAD_tappedMenu(now))) {
			show_menu = 0;
		} else if (PAD_justPressed(BTN_X)) {
			if (!mp_active && selected == ITEM_LOAD && State_hasUndo()) {
				Menu_undoLoadState();
				show_menu = 0;
			} else if (selected == ITEM_QUIT && Menu_canAutosaveQuit()) {
				// quit without the auto-resume save: RESUME keeps its old point
				Menu_holdScreenForQuit();
				Netplay_quitAll();
				show_menu = 0;
				quit = 1;
			}
		} else if (PAD_justPressed(BTN_A)) {
			switch (selected) {
			case ITEM_CONT:
				if (menu.total_discs && menu.disc >= 0 && rom_disc != menu.disc) {
					char* disc_path = menu.disc_paths[menu.disc];
					Game_changeDisc(disc_path);
					Menu_syncDiscIndex();
				}
				show_menu = 0;
				break;

			case ITEM_SAVE: {
				Menu_saveState();
				show_menu = 0;
			} break;
			case ITEM_LOAD: {
				Menu_loadState();
				show_menu = 0;
			} break;
			case ITEM_OPTS: {
				if (simple_mode) {
					Core_reset();
					show_menu = 0;
				} else {
					int old_scaling = screen_scaling;
					Options_updateVisibility();
					Menu_options(&options_menu);
					if (screen_scaling != old_scaling) {
						selectScaler(renderer.true_w, renderer.true_h, renderer.src_p);

						restore_w = screen->w;
						restore_h = screen->h;
						restore_p = screen->pitch;
						screen = GFX_resize(DEVICE_WIDTH, DEVICE_HEIGHT, DEVICE_PITCH);
					}
					dirty = true;
				}
			} break;
			case ITEM_QUIT:
				Menu_holdScreenForQuit();
				// before Netplay_quitAll so the netplay guard inside can skip
				// the autosave while a session is live
				Menu_autosaveQuit();
				Netplay_quitAll();
				show_menu = 0;
				quit = 1; // TODO: tmp?
				break;
			}
			if (!show_menu)
				break;
		}

		PWR_update(&dirty, &show_setting, Menu_beforeSleep, Menu_afterSleep);
		if (dirty) {
			GFX_clear(screen);

			if (!background_drawn || PLAT_layerSerial(LAYER_BACKGROUND) != background_serial) {
				GFX_drawOnLayer(menu.bitmap, 0, 0, DEVICE_WIDTH, DEVICE_HEIGHT, 0.15f, 1, LAYER_BACKGROUND);
				background_serial = PLAT_layerSerial(LAYER_BACKGROUND);
				background_drawn = true;
			}

			UI_renderMenuBar(screen, rom_name);

			if (!mp_active && selected == ITEM_LOAD && State_hasUndo())
				UI_renderButtonHintBar(screen, (char*[]){"X", "UNDO LOAD", "B", "BACK", "A", "LOAD", NULL});
			else if (selected == ITEM_QUIT && Menu_canAutosaveQuit())
				UI_renderButtonHintBar(screen, (char*[]){"X", "QUIT", "B", "BACK", "A", "SAVE & QUIT", NULL});
			else
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "A", "SELECT", NULL});

			// list: the text on the side margin under the title, the pill edge 14 dp left of it
			int oy = (((DEVICE_HEIGHT / FIXED_SCALE) - PADDING * 2) - (MENU_ITEM_COUNT * PILL_SIZE)) / 2;
			int pill_x = UI_listPillX();
			int text_x = UI_listTextX();
			for (int i = 0; i < MENU_ITEM_COUNT; i++) {
				char* item = menu.items[i];
				SDL_Color text_color = COLOR_WHITE;

				if (i == selected) {
					text_color = uintToColour(THEME_COLOR5_255);

					// disc change: "< Disc N >" like a cycleable settings value
					if (menu.total_discs > 1 && i == ITEM_CONT) {
						GFX_blitPillDark(ASSET_WHITE_PILL, screen, &(SDL_Rect){pill_x, SCALE1(oy + PADDING), screen->w - UI_listEdgeInset() - pill_x, SCALE1(PILL_SIZE)});
						char disc_label[32];
						snprintf(disc_label, sizeof(disc_label), "< %s >", disc_name);
						SDL_Surface* disc_text = GFX_renderText(font.large, disc_label, text_color);
						if (disc_text) {
							SDL_BlitSurface(disc_text, NULL, screen, &(SDL_Rect){screen->w - text_x - disc_text->w, SCALE1(oy + PADDING + 4)});
							SDL_FreeSurface(disc_text);
						}
					}

					int ow;
					GFX_measureText(font.large, item, &ow, NULL);
					ow += SCALE1(BUTTON_PADDING * 2);

					// pill
					GFX_blitPillDark(ASSET_WHITE_PILL, screen, &(SDL_Rect){pill_x, SCALE1(oy + PADDING + (i * PILL_SIZE)), ow, SCALE1(PILL_SIZE)});
				}

				// text
				SDL_Surface* text = GFX_renderText(font.large, item, text_color);
				if (text) {
					SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){text_x, SCALE1(oy + PADDING + (i * PILL_SIZE) + 4)});
					SDL_FreeSurface(text);
				}
			}

			// slot preview
			if (selected == ITEM_SAVE || selected == ITEM_LOAD) {
#define WINDOW_RADIUS 4 // TODO: this logic belongs in blitRect?
#define PAGINATION_HEIGHT 6
				// unscaled
				int hw = DEVICE_WIDTH / 2;
				int hh = DEVICE_HEIGHT / 2;
				int pw = hw + SCALE1(WINDOW_RADIUS * 2);
				int ph = hh + SCALE1(WINDOW_RADIUS * 2 + PAGINATION_HEIGHT + WINDOW_RADIUS);
				int ox = DEVICE_WIDTH - pw - UI_listTextX(); // its frame on the side margin
				oy = (DEVICE_HEIGHT - ph) / 2;

				// window
				GFX_blitRect(ASSET_STATE_BG, screen, &(SDL_Rect){ox, oy, pw, ph});
				ox += SCALE1(WINDOW_RADIUS);
				oy += SCALE1(WINDOW_RADIUS);

				if (menu.preview_exists) { // has save, has preview
					// decode the slot screenshot only when the slot changes
					if (!exactMatch(preview_path, menu.bmp_path)) {
						preview_valid = 0;
						SDL_Surface* bmp = IMG_Load(menu.bmp_path);
						if (bmp) {
							SDL_Surface* raw_preview = SDL_ConvertSurfaceFormat(bmp, screen->format->format, 0);
							if (raw_preview) {
								SDL_FreeSurface(bmp);
								bmp = raw_preview;
							}
							SDL_BlitScaled(bmp, NULL, preview, NULL);
							SDL_FreeSurface(bmp);
							preview_valid = 1;
						}
						snprintf(preview_path, sizeof(preview_path), "%s", menu.bmp_path);
					}
					SDL_Rect preview_rect = {ox, oy, hw, hh};
					SDL_FillRect(screen, &preview_rect, SDL_MapRGBA(screen->format, 0, 0, 0, 255));
					if (preview_valid)
						SDL_BlitSurface(preview, NULL, screen, &(SDL_Rect){ox, oy});
					else
						GFX_blitMessage(font.large, "No Preview", screen, &preview_rect);
				} else {
					SDL_Rect preview_rect = {ox, oy, hw, hh};
					SDL_FillRect(screen, &preview_rect, SDL_MapRGBA(screen->format, 0, 0, 0, 255));
					if (menu.save_exists)
						GFX_blitMessage(font.large, "No Preview", screen, &preview_rect);
					else
						GFX_blitMessage(font.large, "Empty Slot", screen, &preview_rect);
				}

				// pagination
				ox += (pw - SCALE1(15 * MENU_SLOT_COUNT)) / 2;
				oy += hh + SCALE1(WINDOW_RADIUS);
				for (int i = 0; i < MENU_SLOT_COUNT; i++) {
					if (i == menu.slot)
						GFX_blitAsset(ASSET_PAGE, NULL, screen, &(SDL_Rect){ox + SCALE1(i * 15), oy});
					else
						GFX_blitAsset(ASSET_DOT, NULL, screen, &(SDL_Rect){ox + SCALE1(i * 15) + 4, oy + SCALE1(2)});
				}
			}
			GFX_flip(screen);
			dirty = false;
		} else {
			// please dont flip cause it will cause current_fps dip and audio is weird first seconds
			GFX_delay();
		}
	}

	SDL_FreeSurface(preview);
	if (menu.bitmap) {
		SDL_FreeSurface(menu.bitmap);
		menu.bitmap = NULL;
	}
	PAD_reset();

	// quitting with the menu held on screen (Menu_holdScreenForQuit): clearing
	// would flip it once more without its dimmed game behind
	if (!(quit && exists(HELD_FRAME_PATH)))
		GFX_clearAll();

	int count = 0;
	char** overlayList = config.frontend.options[FE_OPT_OVERLAY].values;
	while (overlayList && overlayList[count])
		count++;
	if (overlay >= 0 && overlay < count) {
		GFX_setOverlay(overlayList[overlay], core.tag);
	}

	GFX_setOffsetX(cfg_screenx);
	GFX_setOffsetY(cfg_screeny);
	if (!quit) {
		if (restore_w != DEVICE_WIDTH || restore_h != DEVICE_HEIGHT) {
			screen = GFX_resize(restore_w, restore_h, restore_p);
		}
		GFX_setEffect(screen_effect);

		GFX_clear(screen);

		setOverclock(overclock); // restore overclock value
		if (rumble_strength)
			VIB_setStrength(rumble_strength);

		if (!HAS_POWER_BUTTON)
			PWR_disableSleep();
	} else if (exists(NOUI_PATH))
		PWR_powerOff(0); // TODO: won't work with threaded core, only check this once per launch

	PWR_disableAutosleep();
}
