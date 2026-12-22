#include "gameswitcher.h"
#include "api.h"
#include "config.h"
#include "defines.h"
#include "entry_names.h"
#include "gamelist.h"
#include "imgloader.h"
#include "gameinfo.h"
#include "gameinfo_text.h"
#include "home.h"
#include "homeart.h"
#include "infoband.h"
#include "launcher.h"
#include "list_window.h"
#include "menutabs.h"
#include "recents.h"
#include "types.h"
#include "ui_font.h"
#include "ui_buttonhintbar.h"
#include "ui_emptystate.h"
#include "ui_image.h"
#include "ui_menubar.h"
#include "image_load.h"
#include "image_probe.h"
#include "ui_message.h"
#include "ui_draw.h"
#include "ui_fade.h"
#include "utils.h"

#include <string.h>
#include <unistd.h>

#define GS_SCRIM_ALPHA UI_MENU_BAR_ALPHA // the switcher's hint bar: 90%

// Full screen's header (2026-10-12, as nx-mobile draws it: the title well over its console line): the game's name
// in white, the console and "i / n" under it in grey, smaller
#define GS_TITLE_SP 18
#define GS_SUBTITLE_SP 14 // two steps below the title (the rows' 18 / 16 / 14 scale)

// A resumable game's box art (no resume preview): fitted in this share of the screen width and 60% of its height
// (the retired "Game art width" setting's default).
#define GS_BOXART_WIDTH 0.45f

static int switcher_selected = 0;

// Filtered view of the recents list: gs_indices[i] holds the recents index of
// the i-th switcher entry. Identity mapping when the resumable-only setting is
// off, so behavior matches the unfiltered switcher exactly.
static int gs_indices[MAX_RECENTS];
static int gs_count = 0;

// The List (Layouts > Game Switcher layout: List): the switcher's games as a Directory of its own for gamelist.c's
// List, rebuilt with gs_indices; its serial apart from every Directory_new's (they count up from 1) and Home's List's
// (0x80000000 up), so the pill snaps when it opens or a game is removed
static Directory gs_dir;
static Array* gs_entries = NULL;
static unsigned gs_gen = 0;
static bool gs_shown = false;
static void gs_listBuild(void);

// Clobbers the shared `resume` global while probing each recent; safe because
// both layouts probe the selected entry again before they draw (gs_readyResume:
// the rebuild and these probes both void its key), and the A-press handler
// reads `resume` only after a render has refreshed it for the current selection.
static void gs_rebuildIndices(void) {
	gs_count = 0;
	bool resumable_only = CFG_getGameSwitcherResumableOnly();
	for (int i = 0; i < Recents_count() && gs_count < MAX_RECENTS; i++) {
		if (resumable_only) {
			Entry* entry = Recents_entryFromRecent(Recents_at(i));
			if (!entry)
				continue; // emulator no longer available
			readyResume(entry);
			Entry_free(entry);
			if (!resume.can_resume)
				continue;
		}
		gs_indices[gs_count++] = i;
	}
	if (gs_count == 0)
		readyResume(NULL); // leave a known-false resume state, not the last probe's
	gs_listBuild();
}

// One row per switcher game, in its order: the recent's entry (its alias as the name), or for a game whose emulator
// is gone its path alone, so the row still shows (A then does nothing, as on Full screen)
static void gs_listBuild(void) {
	if (!gs_entries)
		gs_entries = Array_new();
	if (!gs_entries)
		return;
	for (int i = 0; i < gs_entries->count; i++)
		Entry_free(gs_entries->items[i]);
	gs_entries->count = 0;
	for (int i = 0; i < gs_count; i++) {
		Recent* recent = Recents_at(gs_indices[i]);
		Entry* entry = Recents_entryFromRecent(recent);
		if (!entry && recent) {
			char sd_path[MAX_PATH];
			snprintf(sd_path, sizeof(sd_path), "%s%s", SDCARD_PATH, recent->path);
			entry = recent->alias ? Entry_newNamed(sd_path, ENTRY_ROM, recent->alias) : Entry_new(sd_path, ENTRY_ROM);
		}
		EntryArray_push(gs_entries, entry);
	}
	// Games of one name from different consoles (Tetris on NES and Game Boy) read as a game list's do: the name, then
	// its core's tag dimmed after it ("Tetris (GB)"); two of one name and tag, the file's name instead
	EntryNames_labelSwitcher(gs_entries);
	gs_dir.path = (char*)"Recent";
	gs_dir.name = (char*)"Recent";
	gs_dir.entries = gs_entries;
	gs_dir.serial = 0x40000000u | (++gs_gen & 0x3FFFFFFFu);
	gs_dir.selected = switcher_selected;
	gs_dir.start = 0;
	gs_dir.end = 0; // windowed on the List's row count when it is first shown (gs_listWindow)
}

// The List's window for the rows it has on this screen (GameList_switcherRows), kept on the selection
static void gs_listWindow(void) {
	int rows = GameList_switcherRows();
	int n = gs_entries ? gs_entries->count : 0;
	if (gs_dir.end - gs_dir.start != (n < rows ? n : rows) || gs_dir.end > n)
		ListWindow_reload(n, rows, switcher_selected, &gs_dir.start, &gs_dir.end);
	if (switcher_selected < gs_dir.start || switcher_selected >= gs_dir.end)
		ListWindow_reveal(n, rows, switcher_selected, &gs_dir.start, &gs_dir.end);
	gs_dir.selected = switcher_selected;
}

void GameSwitcher_setShown(bool shown) {
	gs_shown = shown;
}

bool GameSwitcher_isList(void) {
	return gs_shown && CFG_getSwitcherLayout() == SWITCHER_LAYOUT_LIST && gs_count > 0 && gs_entries &&
		   gs_entries->count == gs_count;
}

Directory* GameSwitcher_listDir(void) {
	if (!GameSwitcher_isList())
		return NULL;
	gs_listWindow();
	return &gs_dir;
}

void GameSwitcher_listArtPath(char* out, size_t size) {
	out[0] = '\0';
	if (!GameSwitcher_isList())
		return;
	Entry* entry = gs_entries->items[switcher_selected];
	// the resume state readied for the selection (GameSwitcher_readyList, every frame before the List draws)
	HomeArt_listPath(entry->path, resume.can_resume && resume.has_preview ? resume.preview_path : NULL, out, size);
}

bool GameSwitcher_listArtPathAt(int i, char* out, size_t size) {
	out[0] = '\0';
	if (!GameSwitcher_isList() || i < 0 || i >= gs_entries->count)
		return false;
	Entry* entry = gs_entries->items[i];
	ResumeState r; // its own probe: the shared `resume` stays the selection's
	readyResumeInto(entry, &r);
	HomeArt_listPath(entry->path, r.can_resume && r.has_preview ? r.preview_path : NULL, out, size);
	return out[0] != '\0';
}

// The selected game's resume state, for its art (the resume frame), its hint (RESUME / START) and A. Probed once per
// selection (it checks files on the card), as a game list's readySelectedResume: again after a rebuild (gs_gen: the
// switcher opened, a game removed), on the other layout, or after any other probe (readyResumeCount). A save state only
// changes in a game, and nextui starts anew after one.
static void gs_readyResume(bool list) {
	static int last_sel = -1;
	static unsigned last_gen, last_count;
	static bool last_list;
	if (last_sel == switcher_selected && last_gen == gs_gen && last_list == list && last_count == readyResumeCount())
		return;
	if (list) {
		readyResume(gs_entries->items[switcher_selected]);
	} else {
		// NULL (no resume) for a game whose emulator is gone
		Entry* entry = Recents_entryFromRecent(Recents_at(gs_indices[switcher_selected]));
		readyResume(entry);
		Entry_free(entry);
	}
	last_sel = switcher_selected;
	last_gen = gs_gen;
	last_list = list;
	last_count = readyResumeCount();
}

void GameSwitcher_readyList(void) {
	if (GameSwitcher_isList())
		gs_readyResume(true);
}

// The hint pairs for the selected recent (`resume` probed): A resumes a game with a save state while Settings > System >
// A resumes is on; off, A starts it and X resumes it, as in a game list.
static char** gs_hintPairs(void) {
	static char* pairs[9];
	int p = 0;
	bool a_resumes = CFG_getAResumes();
	pairs[p++] = "B";
	pairs[p++] = "BACK";
	pairs[p++] = "Y";
	pairs[p++] = "REMOVE";
	if (resume.can_resume && !a_resumes) {
		pairs[p++] = "X";
		pairs[p++] = "RESUME";
	}
	pairs[p++] = "A";
	pairs[p++] = resume.can_resume && a_resumes ? "RESUME" : "START";
	pairs[p] = NULL;
	return pairs;
}

void GameSwitcher_renderListHints(SDL_Surface* dst) {
	if (!GameSwitcher_isList())
		return;
	UI_renderButtonHintBarEx(dst, gs_hintPairs(), GS_SCRIM_ALPHA);
}

// Single-entry cache of the decoded+converted preview/boxart for the selected
// recent. GameSwitcher_render runs on every dirty frame (battery/status ticks,
// carousel steps), and re-decoding the full-size PNG on the UI thread each time
// stutters the carousel — key by source path so we only decode on change.
static char gs_img_path[MAX_PATH] = {0};
static SDL_Surface* gs_img_surf = NULL; // NULL with gs_img_valid: the path failed to load, not retried every frame
static bool gs_img_valid = false;
static unsigned gs_img_gen = 0; // bumped by every load, so a picture drawn earlier is told from a new one

static SDL_Surface* gs_get_cached_image(const char* path) {
	if (gs_img_valid && strcmp(gs_img_path, path) == 0)
		return gs_img_surf;
	if (gs_img_surf) {
		SDL_FreeSurface(gs_img_surf);
		gs_img_surf = NULL;
	}
	gs_img_gen++;
	// a huge picture is not decoded (cached as a miss like a missing file)
	SDL_Surface* raw = ImageProbe_isOversized(path, IMAGE_PROBE_MAX_SIDE) ? NULL : Image_load(path);
	if (raw)
		raw = UI_convertSurface(raw, screen);
	gs_img_surf = raw;
	// a path too long to keep whole is never matched again: don't remember it as loaded (or as a miss)
	gs_img_valid = snprintf(gs_img_path, sizeof(gs_img_path), "%s", path) < (int)sizeof(gs_img_path);
	return gs_img_surf;
}

void GameSwitcher_init(void) {
	switcher_selected = 0;
	gs_rebuildIndices();
}

int GameSwitcher_shouldStartInSwitcher(void) {
	if (exists(GAME_SWITCHER_PERSIST_PATH)) {
		// consider this "consumed", dont bring up the switcher next time we
		// regularly exit a game
		unlink(GAME_SWITCHER_PERSIST_PATH);
		return 1;
	}
	return 0;
}

void GameSwitcher_resetSelection(void) {
	switcher_selected = 0;
	gs_rebuildIndices();
}

static const char* selectedName(void) {
	static char name_buf[MAX_PATH]; // getDisplayName requires a MAX_PATH out buffer
	if (gs_count <= 0)
		return "Recents";
	Recent* recent = Recents_at(gs_indices[switcher_selected]);
	if (!recent)
		return "Recents";
	if (recent->alias) {
		strncpy(name_buf, recent->alias, sizeof(name_buf) - 1);
		name_buf[sizeof(name_buf) - 1] = '\0';
		return name_buf;
	}
	char full_path[MAX_PATH];
	snprintf(full_path, sizeof(full_path), "%s%s", SDCARD_PATH, recent->path);
	getDisplayName(full_path, name_buf);
	return name_buf;
}

GameSwitcherResult GameSwitcher_handleInput(unsigned long now) {
	GameSwitcherResult result = {0};
	result.screen = SCREEN_GAMESWITCHER;
	result.gsanimdir = ANIM_NONE;

	if (PAD_justPressed(BTN_B) || PAD_tappedSelect(now)) {
		result.screen = SCREEN_GAMELIST;
		switcher_selected = 0;
		result.dirty = true;
		result.folderbgchanged = true;
	} else if (gs_count > 0 &&
			   (PAD_justReleased(BTN_A) || (resume.can_resume && !CFG_getAResumes() && PAD_justReleased(BTN_RESUME)))) {
		// A resumes a save state while Settings > System > A resumes is on, else starts fresh; X then resumes
		bool resume_key = !PAD_justReleased(BTN_A);
		Entry* selectedEntry =
			Recents_entryFromRecent(Recents_at(gs_indices[switcher_selected]));
		// NULL when the recent's emulator is no longer available
		if (selectedEntry) {
			// this will drop us back into game switcher after leaving the game
			putFile(GAME_SWITCHER_PERSIST_PATH, "unused");
			result.startgame = true;
			resume.should_resume = resume.can_resume && (resume_key || CFG_getAResumes());
			Entry_open(selectedEntry);
			result.dirty = true;
			Entry_free(selectedEntry);
		}
	} else if (gs_count > 0 && PAD_justReleased(BTN_Y)) {
		Recents_removeAt(gs_indices[switcher_selected]);
		Home_reset(); // Continue may have been the removed game
		gs_rebuildIndices();
		if (switcher_selected >= gs_count)
			switcher_selected = gs_count - 1;
		if (switcher_selected < 0)
			switcher_selected = 0;
		gs_dir.selected = switcher_selected;
		result.dirty = true;
	} else if (gs_count > 0 && GameSwitcher_isList()) {
		// a game list's List: UP/DOWN one row, a fresh press wrapping past an end (a held one stops there)
		int rows = GameList_switcherRows();
		bool up = PAD_justRepeated(BTN_UP), down = !up && PAD_justRepeated(BTN_DOWN);
		gs_listWindow();
		if ((up || down) && ListWindow_step(gs_count, rows, up ? -1 : 1, PAD_justPressed(up ? BTN_UP : BTN_DOWN),
											&switcher_selected, &gs_dir.start, &gs_dir.end)) {
			gs_dir.selected = switcher_selected;
			result.dirty = true;
		}
	} else if (gs_count > 0 && PAD_justPressed(BTN_RIGHT)) {
		switcher_selected++;
		if (switcher_selected >= gs_count)
			switcher_selected = 0; // wrap
		result.dirty = true;
		result.gsanimdir = SLIDE_LEFT;
	} else if (gs_count > 0 && PAD_justPressed(BTN_LEFT)) {
		switcher_selected--;
		if (switcher_selected < 0)
			switcher_selected = gs_count - 1; // wrap
		result.dirty = true;
		result.gsanimdir = SLIDE_RIGHT;
	}

	return result;
}

// The console a recent belongs to: its Roms/<Console> folder (else its parent folder), shown as the list
// title shows it (getDisplayName drops the "(TAG)", trimSortingMeta the "001) " prefix).
static void consoleName(const char* rom_path, char* out, size_t size) {
	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s", rom_path);
	size_t roms_len = strlen(ROMS_PATH);
	char* cut = NULL;
	if (strncmp(dir, ROMS_PATH, roms_len) == 0 && dir[roms_len] == '/')
		cut = strchr(dir + roms_len + 1, '/');
	if (!cut)
		cut = strrchr(dir, '/');
	if (cut)
		*cut = '\0';
	char display[MAX_PATH];
	getDisplayName(dir, display);
	char* name = display;
	trimSortingMeta(&name);
	snprintf(out, size, "%s", name);
}

int GameSwitcher_headerBottom(void) {
	TTF_Font* f = UIFont_get(GS_SUBTITLE_SP, false);
	return BAR_HEIGHT + (f ? TTF_FontHeight(f) : 0);
}

// The game's name in the bar's row (white, clear of the status group), then "<console>   <i> / <n>" under it in grey,
// the place following Layouts > Games > PAGE TITLE: Count as every place in the launcher does.
static void drawHeader(const char* rom_path, int status_w) {
	int x = UI_pageTitleX();
	char cut[MAX_PATH + 32];
	TTF_Font* tf = UIFont_get(GS_TITLE_SP, false);
	if (tf) {
		int max_w = screen->w - status_w - NX_DP(NX_EDGE_DP) - x; // as a page title: the group ends on the margin
		if (max_w > 0) {
			GFX_truncateText(tf, selectedName(), cut, sizeof(cut), max_w, 0);
			SDL_Surface* text = GFX_getCachedText(tf, cut, COLOR_WHITE);
			if (text)
				SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){x, (BAR_HEIGHT - text->h) / 2});
		}
	}
	TTF_Font* sf = UIFont_get(GS_SUBTITLE_SP, false); // after the title's: a later UIFont_get may evict it
	if (!sf)
		return;
	char console[MAX_PATH];
	consoleName(rom_path, console, sizeof(console));
	char line[MAX_PATH + 32];
	if (CFG_getTitleCount()) {
		if (console[0])
			snprintf(line, sizeof(line), "%s   %d / %d", console, switcher_selected + 1, gs_count);
		else
			snprintf(line, sizeof(line), "%d / %d", switcher_selected + 1, gs_count);
	} else {
		snprintf(line, sizeof(line), "%s", console);
	}
	GFX_truncateText(sf, line, cut, sizeof(cut), screen->w - 2 * x, 0); // under the title's first letter, margin to margin
	SDL_Surface* text = GFX_getCachedText(sf, cut, COLOR_GRAY);
	if (text)
		SDL_BlitSurface(text, NULL, screen, &(SDL_Rect){x, BAR_HEIGHT});
}

// Layouts > Button hints: Hide: the bar's row gets its 90% scrim only under the info line (drawInfo); with
// nothing in it the preview runs to the bottom edge
static void drawHintScrim(void) {
	static SDL_Surface* scrim = NULL;
	SDL_Surface* s = UI_getScrimAlpha(&scrim, screen->w, BAR_HEIGHT, GS_SCRIM_ALPHA);
	if (s)
		SDL_BlitSurface(s, NULL, screen, &(SDL_Rect){0, screen->h - BAR_HEIGHT});
}

// The selected game's one-line info (time, achievements, Next), bottom-left over an eased fade that rises from the
// hint bar, across the screen. Layouts > Game Switcher > INFO: each part follows its toggle (Play time, Achievements
// with Next), both hidden drop the line; Layouts > Button hints: Hide leaves the bar's row to it (the bar's 90% scrim
// without hints, the line centred in it, as a List game list's). The recent's own path, so a game whose emulator is
// gone still shows its history.
static void drawInfo(const char* rom_path) {
	GameInfo info;
	if (!font.small || !GameInfo_pageShows(INFO_PAGE_SWITCHER) || !GameInfo_get(rom_path, &info) ||
		!GameInfo_forPage(INFO_PAGE_SWITCHER, &info))
		return;
	InfoSeg segs[GAMEINFO_MAX_SEGS];
	int n = GameInfo_segmentsOf(&info, segs);
	if (n <= 0)
		return;
	bool in_bar = !CFG_getButtonHints();
	if (in_bar)
		drawHintScrim();
	int bar_top = screen->h - BAR_HEIGHT;
	int text_h = TTF_FontHeight(font.small);
	int fade_h = NX_DP(64) + (in_bar ? 0 : text_h);
	SDL_Surface* fade = UI_easedFadeSurface(screen->w, fade_h, 0.9f, 2.0f, false);
	if (fade) // cached: blit right away
		SDL_BlitSurface(fade, NULL, screen, &(SDL_Rect){0, bar_top - fade_h});
	int x = UI_pageTitleX(); // the side margin, as the header
	int y = in_bar ? bar_top + (BAR_HEIGHT - text_h) / 2 : bar_top - SCALE1(BUTTON_MARGIN) - text_h;
	InfoBand_drawSegments(screen, segs, n, x, false, y, screen->w - 2 * x, font.small, true);
}

// The picture on the background layer, over black: which one, where, and the layer's write count after it
// (PLAT_layerSerial: anything else drawing on or clearing the layer moves it on).
static struct {
	bool drawn;
	unsigned img_gen, serial;
	SDL_Rect at;
} gs_bg;

static void drawPicture(SDL_Surface* surface, int x, int y, int w, int h) {
	GFX_drawOnLayer(surface, x, y, w, h, 1.0f, 0, LAYER_BACKGROUND);
	gs_bg.drawn = true;
	gs_bg.img_gen = gs_img_gen;
	gs_bg.serial = PLAT_layerSerial(LAYER_BACKGROUND);
	gs_bg.at = (SDL_Rect){x, y, w, h};
}

static bool pictureUp(int x, int y, int w, int h) {
	return gs_bg.drawn && gs_bg.img_gen == gs_img_gen && gs_bg.serial == PLAT_layerSerial(LAYER_BACKGROUND) &&
		   gs_bg.at.x == x && gs_bg.at.y == y && gs_bg.at.w == w && gs_bg.at.h == h;
}

static void drawBackground(SDL_Surface* surface, int x, int y, int w, int h,
						   SDL_Surface* blackBG) {
	GFX_flipHidden();
	GFX_drawOnLayer(blackBG, 0, 0, screen->w, screen->h, 1.0f, 0,
					LAYER_BACKGROUND);
	drawPicture(surface, x, y, w, h);
}

static void drawCarouselAnimation(SDL_Surface* surface, int x, int y, int w,
								  int h, int gsanimdir,
								  SDL_Surface* blackBG) {
	GFX_flipHidden();
	GFX_drawOnLayer(blackBG, 0, 0, screen->w, screen->h, 1.0f, 0,
					LAYER_BACKGROUND);
	if (gsanimdir == SLIDE_LEFT)
		GFX_animateSurface(surface, x + screen->w, y, x, y, w, h,
						   CFG_getMenuTransitions() ? 80 : 20, 0, 255,
						   LAYER_ALL);
	else if (gsanimdir == SLIDE_RIGHT)
		GFX_animateSurface(surface, x - screen->w, y, x, y, w, h,
						   CFG_getMenuTransitions() ? 80 : 20, 0, 255,
						   LAYER_ALL);
	drawPicture(surface, x, y, w, h);
}

static bool held_frame = false;
void GameSwitcher_setHeldFrame(bool held) {
	held_frame = held;
}

static void GameSwitcher_render_(int lastScreen, SDL_Surface* blackBG, int gsanimdir, int status_w);
void GameSwitcher_render(int lastScreen, SDL_Surface* blackBG, int gsanimdir, int status_w) {
	GameSwitcher_render_(lastScreen, blackBG, gsanimdir, status_w);
	held_frame = false;
}

static void GameSwitcher_render_(int lastScreen, SDL_Surface* blackBG, int gsanimdir, int status_w) {
	if (gs_count <= 0) {
		GFX_clearLayers(LAYER_ALL);
		SDL_FillRect(screen, &(SDL_Rect){0, 0, screen->w, screen->h}, 0);
		if (Recents_count() > 0) {
			UI_renderEmptyState(screen, "No Resumable Games", "Suspend a game to see it here", NULL);
		} else {
			// nothing played yet: centred grey text, B BACK only
			SDL_Surface* text = font.large ? GFX_getCachedText(font.large, "Nothing played yet", COLOR_GRAY) : NULL;
			if (text)
				SDL_BlitSurface(text, NULL, screen,
								&(SDL_Rect){(screen->w - text->w) / 2, (screen->h - text->h) / 2});
			if (CFG_getButtonHints())
				UI_renderButtonHintBarEx(screen, (char*[]){"B", "BACK", NULL}, GS_SCRIM_ALPHA);
		}
		GFX_flipHidden();
		return;
	}

	gs_readyResume(false);
	Recent* recent = Recents_at(gs_indices[switcher_selected]);
	char rom_path[MAX_PATH] = "";
	if (recent)
		snprintf(rom_path, sizeof(rom_path), "%s%s", SDCARD_PATH, recent->path);

	// the resume frame filling the screen, else the box art, smaller. The box art is looked up every frame, not once
	// per selection: it may land on the card while the switcher is open.
	char art_path[MAX_PATH];
	bool has_art = !resume.has_preview && recent && recent->available && MenuTabs_underPath(rom_path, ROMS_PATH) &&
				   ROM_findArt(rom_path, art_path, sizeof(art_path));
	SDL_Surface* pic = resume.has_preview ? gs_get_cached_image(resume.preview_path)
					   : has_art		  ? gs_get_cached_image(art_path)
										  : NULL;
	int aw = screen->w, ah = screen->h;
	if (pic && resume.has_preview) {
		float aspectRatio = (float)pic->w / (float)pic->h;
		float screenRatio = (float)screen->w / (float)screen->h;
		if (screenRatio > aspectRatio)
			aw = (int)(screen->h * aspectRatio);
		else
			ah = (int)(screen->w / aspectRatio);
	} else if (pic) {
		UI_calcImageFit(pic->w, pic->h, (int)(screen->w * GS_BOXART_WIDTH), (int)(screen->h * 0.6), &aw, &ah);
	}
	int ax = (screen->w - aw) / 2;
	int ay = (screen->h - ah) / 2;

	// a frame with the same picture still up (a status tick, the game's info arriving) keeps the background layer, and
	// clears only what LAYER_ALL would beside it
	bool kept = pic && lastScreen == SCREEN_GAMESWITCHER && gsanimdir == ANIM_NONE && pictureUp(ax, ay, aw, ah);
	if (kept) {
		PLAT_spritesClear();
		PLAT_setLayerArt(NULL, NULL);
		for (int l = LAYER_TRANSITION; l <= LAYER_OVERLAY; l++)
			GFX_clearLayers(l);
	} else {
		GFX_clearLayers(LAYER_ALL);
	}

	// on `screen` with the hint bar; the preview/box art goes to LAYER_BACKGROUND underneath
	if (CFG_getButtonHints())
		UI_renderButtonHintBarEx(screen, gs_hintPairs(), GS_SCRIM_ALPHA);
	if (recent) {
		drawHeader(rom_path, status_w);
		drawInfo(rom_path); // over the bar's scrim when it sits in its row
	}

	if (kept) {
		GFX_flipHidden();
	} else if (pic) {
		if (lastScreen == SCREEN_GAME) {
			GFX_flipHidden();
			if (resume.has_preview) {
				// from the frame minarch left up: this same picture, no fade from black
				GFX_animateSurfaceOpacity(
					pic, 0, 0, screen->w, screen->h, held_frame ? 255 : 0, 255,
					CFG_getMenuTransitions() && !held_frame ? 150 : 20, LAYER_ALL);
			} else {
				GFX_drawOnLayer(blackBG, 0, 0, screen->w, screen->h, 1.0f, 0,
								LAYER_BACKGROUND);
				GFX_animateSurfaceOpacity(pic, ax, ay, aw, ah, 0, 255,
										  CFG_getMenuTransitions() ? 150 : 20,
										  LAYER_ALL);
			}
		} else if (lastScreen == SCREEN_GAMESWITCHER) {
			drawCarouselAnimation(pic, ax, ay, aw, ah, gsanimdir, blackBG);
		} else {
			drawBackground(pic, ax, ay, aw, ah, blackBG);
		}
	} else if (!resume.has_preview && !has_art) {
		// No savestate preview and no boxart - show "No Preview"
		if (lastScreen == SCREEN_GAME) {
			SDL_Surface* tmpsur = SDL_CreateRGBSurfaceWithFormat(
				0, screen->w, screen->h, screen->format->BitsPerPixel,
				screen->format->format);
			if (tmpsur) {
				SDL_FillRect(tmpsur, &(SDL_Rect){0, 0, screen->w, screen->h},
							 SDL_MapRGBA(screen->format, 0, 0, 0, 255));
				GFX_animateSurfaceOpacity(
					tmpsur, 0, 0, screen->w, screen->h, 255, 0,
					CFG_getMenuTransitions() ? 150 : 20, LAYER_BACKGROUND);
				SDL_FreeSurface(tmpsur);
			}
		} else if (lastScreen == SCREEN_GAMESWITCHER) {
			GFX_flipHidden();
		}
		UI_renderCenteredMessage(screen, "No Preview");
	}

	GFX_flipHidden();
}
