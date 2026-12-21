#include "api.h"
#include <SDL2/SDL_image.h>
#include "config.h"
#include "defines.h"
#include "shortcuts.h"
#include "ui_menubar.h"
#include "ui_buttonhintbar.h"
#include "utils.h"
#include <assert.h>
#include <msettings.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

#include "content.h"
#include "display_helper.h"
#include "collcount.h"
#include "autoart.h"
#include "gameinfo.h"
#include "list_title.h"
#include "home_shelves.h"
#include "home_stats.h"
#include "gamelist.h"
#include "layoutpanel.h"
#include "gridview.h"
#include "minview.h"
#include "home.h"
#include "homeart.h"
#include "infoband.h"
#include "scroll_fade.h"
#include "gameswitcher.h"
#include "imgloader.h"
#include "launcher.h"
#include "menuart.h"
#include "controller_art.h"
#include "menutabs.h"
#include "ui_font.h"
#include "tiles.h"
#include "ui_contextmenu.h"
#include "ui_fade.h"
#include "ui_listview.h"
#include "recents.h"
#include "carousel_picture.h"
#include "rowview.h"
#include "artloader.h"
#include "types.h"
#include "cpu_policy.h"
#include "../musicplayer/music_service_client.h"

// Boot-phase stamps into the same file the launch scripts write, so a slow
// boot can be attributed (script phase vs GFX init vs content scan vs first
// frame) straight from /tmp/nextui_boottime on the device.
static void bootStamp(const char* tag) {
	FILE* file = fopen("/tmp/nextui_boottime", "a");
	if (!file)
		return;
	char uptime[64] = "?";
	FILE* up = fopen("/proc/uptime", "r");
	if (up) {
		if (fgets(uptime, sizeof(uptime), up))
			trimTrailingNewlines(uptime);
		fclose(up);
	}
	fprintf(file, "nextui %s %s\n", tag, uptime);
	fclose(file);
}

Directory* top;
Array* stack; // DirectoryArray

bool quit = false;
bool startgame = false;
ResumeState resume = {0};
RestoreState restore = {.depth = -1, .relative = -1};
static bool simple_mode = false;
static int animationdirection = 0;

static void Menu_init(void) {
	stack = Array_new(); // array of open Directories
	Recents_init();
	Recents_setHasEmu(hasEmu);
	Recents_setHasM3u(hasM3u);
	Shortcuts_init();

	MenuTabs_init();
	char last_path[MAX_PATH] = "";
	if (exists(LAST_PATH))
		getFile(LAST_PATH, last_path, sizeof(last_path));
	MenuTabs_openRoot(MenuTabs_initialTab(last_path));
	loadLast(); // restore state when available

	GameList_init(simple_mode);
}
// The last frame drew its moving pictures as GPU sprites (the Consoles carousel, the Grid) and nothing into the
// screen's body: the body is still black, and only the bars' rows changed.
static bool sprites_last = false;
// The last frame was a List with all its rows on the GPU (GameList_listBodyClear): its screen body is clear.
static bool list_clear_last = false;
// GFX_flipCount right after the last frame's flip. Another flip since (a blocking modal's own loop: the keyboard, a
// dialog) drew over the screen, which voids both of the above.
static unsigned last_frame_flip = 0;
static SDL_Rect list_row_last; // that frame's marquee row in the body (h 0: none)
// A Carousel's top-row fade, the strip drawn (it eases with the rows' ground, so not the shared fade cache's)
static SDL_Surface* carousel_fade = NULL;

static void Menu_quit(void) {
	Recents_quit();
	Shortcuts_quit();
	DirectoryArray_free(stack);
	MenuTabs_quit(); // the parked roots (never in the stack)

	InfoBand_quit();
	ScrollFade_quit();
	GFX_freeSurfaceAndTexture(carousel_fade);
	carousel_fade = NULL;
	UI_fadeCacheClear();
	ArtLoader_quit(); // the worker first: it decodes into surfaces the caches below would otherwise never see freed
	MenuArt_quit();
	ControllerArt_quit();
}

///////////////////////////////////////

static bool dirty = true;

#define IDLE_TIMEOUT_MS 3000 // 3 seconds of no input
#define IDLE_FRAME_MS 100	 // ~10 FPS when idle
#define PREFETCH_IDLE_MS 8	 // of an idle 16 ms slot, what building ahead may use (the rest sleeps)
#define PREFETCH_MARGIN_MS 2 // a dirty frame's leftover kept free, so the next frame's input and render start on time
static uint32_t last_active_input = 0;

// CPU frequency policy: full range through the boot-time init, the menu cap
// while navigating, a lower cap when idle. Pure state machine in cpu_policy.c;
// this is the only place it touches the hardware.
static CPUPolicy cpu_policy;
static bool cpu_policy_started = false;
static bool cpuBootDone(void) {
	return exists(CPU_POLICY_BOOT_MARKER);
}
static void startCPUPolicy(bool boot_done);
static void applyCPUPolicy(CPUPolicyAction action) {
	// Big core (tg5050): online for the boot phase, offline for the rest of the
	// launcher's life — see PLAT_setBigCoreOnline. Order matters: online before
	// driving its policy, drive it (harmless once gone) before taking it down.
	switch (action) {
	case CPU_POLICY_SET_AUTO:
		PLAT_setBigCoreOnline(true);
		PWR_setCPUSpeedAuto();
		break;
	case CPU_POLICY_SET_MENU:
		PWR_setCPUSpeed(CPU_SPEED_MENU);
		PLAT_setBigCoreOnline(false);
		break;
	case CPU_POLICY_SET_IDLE:
		PWR_setCPUSpeed(CPU_SPEED_MENU_IDLE);
		PLAT_setBigCoreOnline(false);
		break;
	case CPU_POLICY_KEEP:
		break;
	}
}
static void startCPUPolicy(bool boot_done) {
	// GFX_init's 1 s startup boost would otherwise restore the pre-boost cap
	// under the policy's full-range boot phase (seen as a 0.4 s dip to the
	// menu cap right before the first frame).
	GFX_endStartupBoost();
	applyCPUPolicy(CPUPolicy_start(&cpu_policy, SDL_GetTicks(), boot_done));
	cpu_policy_started = true;
}

SDL_Surface* screen = NULL;
static SDL_Surface* blackBG = NULL;

// Game list screen (input + render) lives in gamelist.c

// Crop away the top menu-bar strip of a captured full-screen surface, returning
// just the content region below it. The vertical (game switcher) screen
// transition slides these cropped pages so they carry no menu bar of their own —
// the fixed LAYER_OVERLAY bar owns the top strip and stays put while only the
// content beneath it slides. Caller frees the returned surface.
static SDL_Surface* cropBelowMenuBar(SDL_Surface* src, int bar_h) {
	if (!src || bar_h < 0 || bar_h >= src->h)
		return NULL;
	int cw = src->w;
	int ch = src->h - bar_h;
	SDL_Surface* out = SDL_CreateRGBSurfaceWithFormat(
		0, cw, ch, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!out)
		return NULL;
	SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(src, &(SDL_Rect){0, bar_h, cw, ch}, out, NULL);
	SDL_SetSurfaceBlendMode(out, SDL_BLENDMODE_NONE);
	return out;
}

// Crop a sub-rectangle of a captured surface (for the fixed status strip on horizontal slides when the page owns the
// top-left, or the top bar on vertical slides). Caller frees the returned surface.
static SDL_Surface* cropSurfaceRect(SDL_Surface* src, SDL_Rect r) {
	if (!src || r.w <= 0 || r.h <= 0 || r.x < 0 || r.y < 0 || r.x + r.w > src->w || r.y + r.h > src->h)
		return NULL;
	SDL_Surface* out = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!out)
		return NULL;
	SDL_BlendMode prev;
	SDL_GetSurfaceBlendMode(src, &prev);
	SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
	SDL_BlitSurface(src, &r, out, NULL);
	SDL_SetSurfaceBlendMode(src, prev);
	SDL_SetSurfaceBlendMode(out, SDL_BLENDMODE_NONE);
	return out;
}

// A pushed list's top-bar title: a console's game list name follows Games > PAGE TITLE: Console, any other pushed
// list's name follows Top row > Tab name; the selection's place ("  3 / 15") follows Games > PAGE TITLE: Count (or
// Tools > PAGE TITLE: Count for a pushed Tools tab; none for pushed Consoles/Collections). Both hidden leave "" (no
// title). When the top-row name is hidden on a Grid page (GridView_homeGrid), the Grid's name line moves into the top
// row and carries the count itself.
static const char* listTitle(char* out, size_t size, char* count, size_t count_size) {
	bool show_name = false, show_count = false;
	MenuTabs_pushedTitleFlags(top ? top->path : NULL, &show_name, &show_count);
	if (!show_name && GridView_homeGrid())
		show_count = false;
	char* name = top->name;
	trimSortingMeta(&name);
	GameList_titleParts(out, size, count, count_size, name, top->selected + 1, top->entries->count, show_name,
						show_count);
	if (!out[0] && count[0]) {
		snprintf(out, size, "%s", count);
		count[0] = '\0';
	}
	return out;
}

int main(int argc, char* argv[]) {
	// Must precede autoResume(): that path returns before the rest of init, so
	// a stale flag would ride into the auto-resumed game as a silent netplay
	// launch. Stale = a previous launch never consumed it.
	unlink(NETPLAY_LAUNCH_PATH);

	if (autoResume()) {
		// a Launch Options request left behind must not fire after the resumed game
		unlink(PENDING_LAUNCH_PATH);
		return 0; // nothing to do
	}

	// Lift the CPU cap before InitSettings, not just inside GFX_init: on tg5050
	// the settings library alone is ~0.45s of the ~1s start-to-first-frame.
	GFX_startStartupBoost(MODE_MAIN);
	// Fresh boot: take over from that 1 s boost right away and run the whole
	// start-up (InitSettings, GFX_init, menu init incl. a first-boot ROM
	// rescan) at full range — on tg5050 GFX_init alone outlasts the boost,
	// which showed as a 0.8 s dip to the floor before the first frame. A
	// relaunch (marker present) keeps the boost and caps at its first frame.
	if (!cpuBootDone())
		startCPUPolicy(false);

	simple_mode = exists(SIMPLE_MODE_PATH);
	Content_setSimpleMode(simple_mode);

	bootStamp("start");
	InitSettings();

	// back from a game that left its last frame up (MENU+SELECT into the
	// switcher, Quit from the in-game menu): start on that picture instead of a
	// black screen; the switcher opens on the same one
	SDL_Surface* held_frame = NULL;
	if (exists(HELD_FRAME_PATH)) {
		char frame_path[MAX_PATH];
		getFile(HELD_FRAME_PATH, frame_path, sizeof(frame_path));
		unlink(HELD_FRAME_PATH);
		SDL_Surface* image = IMG_Load(frame_path); // the menu's BMP, or a state's PNG named .bmp
		if (exactMatch(frame_path, HELD_FRAME_BMP))
			unlink(HELD_FRAME_BMP);
		if (image) {
			held_frame = SDL_ConvertSurfaceFormat(image, SDL_PIXELFORMAT_ARGB8888, 0);
			SDL_FreeSurface(image);
			if (held_frame)
				SDL_SetSurfaceBlendMode(held_frame, SDL_BLENDMODE_NONE);
		}
	}
	PLAT_setClearImage(held_frame);
	GameSwitcher_setHeldFrame(held_frame != NULL);

	screen = GFX_init(MODE_MAIN);
	bootStamp("after gfx init");

	PAD_init();
	VIB_init();
	PWR_init();
	if (!HAS_POWER_BUTTON && !simple_mode)
		PWR_disableSleep();
	// Music left playing in the background (START in the Music Player): a power
	// tap only turns the screen off, since a real sleep would pause it
	PWR_setScreenOffCheck(MusicService_isPlaying);

	initImageLoaderPool();
	GameInfo_init();
	GameList_autoArtInit();
	HomeStats_init();
	HomeShelves_init();
	CollCount_init();
	Menu_init();
	// Launch Options' Launch: the pak script left a ROM to start. This needs Menu_init (Recents, the tabs and
	// loadLast's restored list, which Entry_open uses to save the return position) but nothing after it, so
	// leave right here, the way the main loop's exit leaves for a launch: no Home_reset (it would queue worker
	// jobs for a menu never shown), no game switcher, no first frame, and above all no backgrounded
	// "gametimectl.elf stop_all", which could land after openRom's "start" and drop this game's play time.
	if (pendingLaunch()) {
		GFX_quit();
		_exit(0);
	}
	Home_reset(); // Continue and the pins for this menu show (nextui restarts after every game); the stats are
				  // requested when Home is first shown
	bootStamp("after menu init");
	GameSwitcher_init();
	int lastScreen = SCREEN_OFF;
	int currentScreen = CFG_getDefaultView();

	if (GameSwitcher_shouldStartInSwitcher())
		currentScreen = SCREEN_GAMESWITCHER;

	// add a nice fade into the game switcher; back on a held frame, no fade in
	// from black either (the views fade in from SCREEN_OFF only)
	if (currentScreen == SCREEN_GAMESWITCHER || held_frame)
		lastScreen = SCREEN_GAME;

	// make sure we have no running games logged as active anymore (we might be
	// launching back into the UI here) — backgrounded: it finishes long before
	// a human can navigate to a game, and waiting on it held up the first frame
	system("gametimectl.elf stop_all &");

	GFX_setVsync(VSYNC_STRICT);

	PAD_reset();
	GFX_clearLayers(LAYER_ALL);
	GFX_clear(screen);

	IndicatorType show_setting = INDICATOR_NONE;

	folderbgbmp = NULL;

	blackBG = SDL_CreateRGBSurfaceWithFormat(
		0, screen->w, screen->h, screen->format->BitsPerPixel,
		screen->format->format);
	if (blackBG)
		SDL_FillRect(blackBG, NULL, SDL_MapRGBA(screen->format, 0, 0, 0, 255));

	while (!quit) {
		GFX_startFrame();
		unsigned long now = SDL_GetTicks();

		PAD_poll();
		GameSwitcher_setShown(currentScreen == SCREEN_GAMESWITCHER); // its input reads its layout (List or not)

		if (PAD_anyPressed())
			last_active_input = SDL_GetTicks();
		if (cpu_policy_started) // idle drop / wake / end of boot phase, before this frame renders
			applyCPUPolicy(CPUPolicy_update(&cpu_policy, now, PAD_anyPressed(), cpuBootDone));

		// External pak-launch request: a file naming a pak directory, written
		// by something outside nextui (the OSD Music widget asks for the Music
		// Player this way). Consumed here so the pak goes through the same
		// in-place launch as the F1/F2 shortcuts and nextui exits cleanly
		// instead of being killed around a hand-written /tmp/next.
		if (exists(OPEN_PAK_REQUEST_PATH)) {
			char pak_path[MAX_PATH] = {0};
			FILE* request = fopen(OPEN_PAK_REQUEST_PATH, "r");
			if (request) {
				if (!fgets(pak_path, sizeof(pak_path), request))
					pak_path[0] = '\0';
				fclose(request);
			}
			unlink(OPEN_PAK_REQUEST_PATH);
			pak_path[strcspn(pak_path, "\r\n")] = '\0';
			char launch_path[MAX_PATH];
			if (pak_path[0] == '/' && snprintf(launch_path, sizeof(launch_path), "%s/launch.sh", pak_path) < (int)sizeof(launch_path) && exists(launch_path))
				openPakInPlace(pak_path);
		}

		// Handle context menu input (consumes input when open)
		if (ContextMenu_isOpen()) {
			// Keep long-press state machine ticking so it doesn't fire on stale state after close
			PAD_longPressedMenu(now);
			PAD_tappedMenu(now);

			ContextMenuResult cmr = ContextMenu_handleInput();
			if (cmr.action == CONTEXTMENU_SELECTED) {
				GameList_runContextAction(cmr.id); // may run a blocking modal
				dirty = true;
			} else if (cmr.action != CONTEXTMENU_NONE) {
				GameList_contextMenuClosed(); // drop Home's entry copy
				dirty = true;				  // redraw underlying screen after close
			} else if (PAD_anyJustPressed() || PAD_justRepeated(BTN_UP) || PAD_justRepeated(BTN_DOWN) ||
					   PAD_justRepeated(BTN_LEFT) || PAD_justRepeated(BTN_RIGHT)) {
				// Redraw the overlay only when navigating (the selection changed). ContextMenu_handleInput moves its
				// selection on PAD_justRepeated (UP / DOWN in a column, LEFT / RIGHT across its two columns): a held
				// direction would change it with no redraw until the next unrelated dirty event.
				dirty = true;
			}
		}

		// the menu's close guard (ContextMenu_isOpen stays true a few frames after it closed) ran out: one more frame, so
		// what a List leaves off under the menu (its info band: renderInfoBand) comes back
		{
			static bool cm_was_open = false;
			bool cm_now = ContextMenu_isOpen();
			if (cm_was_open && !cm_now)
				dirty = true;
			cm_was_open = cm_now;
		}

		PWR_update(&dirty, &show_setting, NULL, NULL);

		if (UI_statusBarChanged())
			dirty = true;

		// Check if a thumbnail finished loading asynchronously
		if (thumbCheckAsyncLoaded())
			dirty = true;
		// Game info (play time, achievements) finished on its worker
		if (GameInfo_checkAsyncLoaded())
			dirty = true;
		// A collection's game count finished on its worker
		if (CollCount_checkAsyncLoaded())
			dirty = true;
		// Home: a picture finished loading, the stats card's numbers or the shelves' games arrived
		if (HomeArt_checkAsyncLoaded())
			dirty = true;
		if (HomeStats_checkAsyncLoaded())
			dirty = true;
		if (HomeShelves_checkAsyncLoaded())
			dirty = true;
		GameList_autoArtTick((uint32_t)now, currentScreen, &dirty);

		int gsanimdir = ANIM_NONE;

		if (currentScreen == SCREEN_GAMESWITCHER) {
			GameSwitcherResult gsr = GameSwitcher_handleInput(now);
			if (gsr.dirty)
				dirty = true;
			if (gsr.folderbgchanged)
				requestBackgroundReupload();
			if (gsr.startgame)
				startgame = true;
			if (gsr.screen != SCREEN_GAMESWITCHER) {
				currentScreen = gsr.screen;
				if (currentScreen == SCREEN_GAMELIST) {
					animationdirection = SLIDE_DOWN;
					// the switcher's readyResume clobbered the shared resume
					// state; recompute it for the list's own selection so the
					// hint bar doesn't show a stale RESUME
					readyResume(top->selected >= 0 && top->selected < top->entries->count
									? top->entries->items[top->selected]
									: NULL);
				}
			}
			gsanimdir = gsr.gsanimdir;
		} else if (!ContextMenu_isOpen()) {
			bool was_backdrop = RowView_hasPicture();
			GameListResult glr =
				GameList_handleInput(now, currentScreen, show_setting, &dirty);
			// into or out of a Backdrop game list: no page slide (the Menu transitions setting's), its picture fades
			// in from / out to black instead; the new list or tab is rebuilt in its own layout at once
			if ((glr.animdir == SLIDE_LEFT || glr.animdir == SLIDE_RIGHT) && (was_backdrop || RowView_hasPicture()))
				glr.animdir = ANIM_NONE;
			currentScreen = glr.screen;
			if (glr.animdir != ANIM_NONE)
				animationdirection = glr.animdir;
			if (glr.folderbgchanged)
				requestBackgroundReupload();
		}

		// TG5050: search keyboard may have triggered display recovery (new screen surface)
		{
			SDL_Surface* ns = DisplayHelper_getReinitScreen();
			if (ns) {
				screen = ns;
				dirty = true;
			}
		}

		// The screen drawn: the Game Switcher's List (Layouts > Game Switcher layout: List) is a game list's List
		// (gamelist.c draws it, GameSwitcher_listDir), so it renders as SCREEN_GAMELIST; its input stays the switcher's.
		GameSwitcher_setShown(currentScreen == SCREEN_GAMESWITCHER);
		bool sw_list = currentScreen == SCREEN_GAMESWITCHER && GameSwitcher_isList();
		int drawScreen = sw_list ? SCREEN_GAMELIST : currentScreen;

		// SELECT + LEFT / RIGHT's notice: off the screen once its time is up
		LayoutPanel_tickNotice(now, &dirty);

		// Keep redrawing while the selection pill glides to its new row, a Grid
		// slides or crossfades its lit tile, or a Carousel/Backdrop row slides or
		// crossfades its picture. Settled, nothing redraws.
		if (drawScreen == SCREEN_GAMELIST && !ContextMenu_isOpen() &&
			(GameList_pillAnimating() || GameList_artWaiting() || Home_animating() || GridView_animating() ||
			 RowView_animating() || MinView_animating()))
			dirty = true;

		if (dirty) {
			SDL_Surface* tmpOldScreen = NULL;
			bool frame_animated = animationdirection != ANIM_NONE;
			if (animationdirection != ANIM_NONE) {
				tmpOldScreen = GFX_captureRendererToSurface();
				if (tmpOldScreen)
					SDL_SetSurfaceBlendMode(tmpOldScreen, SDL_BLENDMODE_BLEND);
			}
			// the GPU sprites are this frame's to add (Consoles/Collections Grid, Carousels, Minimal: RowView_beginSprites;
			// Home, game lists and Tools Grid are software frames), those under the screen too (the Backdrop picture); a
			// frame that adds none leaves none. After the capture above: the outgoing frame keeps its sprites.
			PLAT_spritesClear();

			if (lastScreen == SCREEN_GAME || lastScreen == SCREEN_OFF) {
				GFX_clearLayers(LAYER_ALL);
				if (blackBG)
					GFX_drawOnLayer(blackBG, 0, 0, screen->w, screen->h, 1.0f, 0,
									LAYER_BACKGROUND);
			} else {
				GFX_clearLayers(LAYER_TRANSITION);
				if (lastScreen != SCREEN_GAMELIST)
					GFX_clearLayers(LAYER_THUMBNAIL);
				GFX_clearLayers(LAYER_SCROLLTEXT);
				// a List frame keeps its info band on the overlay layer while it is unchanged (it clears and redraws
				// it itself on a change): only a page change, a transition or another view starts it over
				if (!(drawScreen == SCREEN_GAMELIST && lastScreen == SCREEN_GAMELIST && !startgame &&
					  animationdirection == ANIM_NONE && GameList_keepsOverlay()))
					GFX_clearLayers(LAYER_OVERLAY);
			}
			// a Backdrop game row's picture drawn the software way paints every pixel: no clear under it. After a sprite
			// frame the screen's body still holds what that frame left there (it drew it nowhere but on the GPU; a
			// Backdrop's transparent over its picture, else black, and the row refills it when another kind of frame
			// left it): only the bars' rows need clearing. Only when this frame is the Consoles or Collections Grid, a
			// Carousel or Backdrop one too (they fill their body themselves): any other (a List, Home's, a game list's or
			// the Tools tab's Grid) is drawn over a clear body, or the sprite frame's black stays in it, over the art under
			// the screen (Home's List back from Consoles).
			bool screen_clear = false; // the whole screen is clear (0,0,0,0) here: the top fade can be written, not blended
			if (!(drawScreen == SCREEN_GAMELIST && !startgame && RowView_paintsScreen())) {
				bool body_kept = sprites_last && GFX_flipCount() == last_frame_flip && drawScreen == SCREEN_GAMELIST &&
								 !startgame &&
								 ((GridView_active() && !GridView_homeGrid()) || RowView_active() || MinView_active());
				if (body_kept && screen->h > 2 * BAR_HEIGHT) {
					SDL_FillRect(screen, &(SDL_Rect){0, 0, screen->w, BAR_HEIGHT}, 0);
					SDL_FillRect(screen, &(SDL_Rect){0, screen->h - BAR_HEIGHT, screen->w, BAR_HEIGHT}, 0);
				} else if (list_clear_last && GFX_flipCount() == last_frame_flip && drawScreen == SCREEN_GAMELIST &&
						   lastScreen == SCREEN_GAMELIST &&
						   animationdirection == ANIM_NONE && !startgame) {
					// the last frame was a List that left its body clear: only the header with its fade and the hint
					// bar's rows hold anything to clear
					int top_h = BAR_HEIGHT + NX_DP(48), hint_top = UI_buttonHintBarTop(screen->h);
					SDL_FillRect(screen, &(SDL_Rect){0, 0, screen->w, top_h}, 0);
					SDL_FillRect(screen, &(SDL_Rect){0, hint_top, screen->w, screen->h - hint_top}, 0);
					if (list_row_last.h > 0) // and its marquee row
						SDL_FillRect(screen, &list_row_last, 0);
					screen_clear = true;
				} else {
					GFX_clear(screen);
					screen_clear = true;
				}
			}

			// A game list Carousel's or Home Carousel's Backdrop picture: the bottom-most layer, under the top row's fade
			// and the bar. On a Backdrop page (whatever its selection shows) the fade's top row starts lighter (the
			// rows' ground, CarPicture_rowAlpha); with the picture on screen the bar's text gets the dark "over art"
			// shadows. (At the root only on the Games tab and Home: the other main-menu tabs have no picture.) The game
			// lists' first: Home lets go of the picture only when no game list took it.
			bool over_art = false;
			if (drawScreen == SCREEN_GAMELIST && !startgame) {
				bool list_pic = RowView_renderPicture(screen);
				bool home_pic = Home_renderPicture(screen);
				over_art = list_pic || home_pic;
			}

			// render top menu bar
			char list_title[MAX_PATH * 2], list_count[32] = "";
			const char* menu_title;
			if (currentScreen == SCREEN_GAMESWITCHER) {
				if (sw_list) {
					Directory* sw = GameSwitcher_listDir();
					bool show_count = CFG_getTitleCount() && sw && sw->entries && sw->entries->count > 0;
					if (CFG_getTabName()) {
						menu_title = "Recent";
						if (show_count)
							snprintf(list_count, sizeof(list_count), "  %d / %d", sw->selected + 1, sw->entries->count);
					} else if (show_count) {
						snprintf(list_title, sizeof(list_title), "%d / %d", sw->selected + 1, sw->entries->count);
						menu_title = list_title;
					} else {
						menu_title = NULL;
					}
				} else {
					menu_title = NULL; // Full screen draws the game's name itself, larger
				}
			} else if (stack->count > 1) {
				// its name and place, made again every frame (the place follows the selection)
				menu_title = listTitle(list_title, sizeof(list_title), list_count, sizeof(list_count));
				if (!menu_title[0])
					menu_title = NULL;
			} else if (!MenuTabs_rowShown()) {
				MenuTabId cur_tab = MenuTabs_current();
				bool show_count = ((cur_tab == MENU_TAB_GAMES && CFG_getTitlePageCount(TITLE_PAGE_GAMES)) ||
								   (cur_tab == MENU_TAB_TOOLS && CFG_getTitlePageCount(TITLE_PAGE_TOOLS))) &&
								  top && top->entries && top->entries->count > 0;
				if (CFG_getTabName()) {
					menu_title = MenuTabs_label(cur_tab); // one tab, or Tabs hidden: its name in the row's place
					if (show_count)
						snprintf(list_count, sizeof(list_count), "  %d / %d", top->selected + 1, top->entries->count);
				} else if (show_count && !GridView_homeGrid()) {
					snprintf(list_title, sizeof(list_title), "%d / %d", top->selected + 1, top->entries->count);
					menu_title = list_title;
				} else {
					menu_title = NULL; // clean top row: status icons alone (Grid moves its name line here)
				}
			} else
				menu_title = NULL; // the root: the tab row takes the title's place
			int ow;
			if (currentScreen == SCREEN_GAMELIST || currentScreen == SCREEN_GAMESWITCHER) {
				// an eased fade from the top edge replaces the bar's flat scrim: over the art, under the text
				int bar_h = BAR_HEIGHT;
				int fade_h = drawScreen == SCREEN_GAMESWITCHER
								 ? GameSwitcher_headerBottom() + NX_DP(64) // 64 dp below the subtitle
								 : bar_h + NX_DP(48);
				// none on Home but its Carousel and List: its Grid (and a game list's or the Tools tab's Grid with any
				// entries; an empty one keeps the fade over its message) draws its own ground and fade under the top
				// row, and Home Minimal draws its own body fades (its List: always, as every List)
				bool home_car = drawScreen == SCREEN_GAMELIST && Home_isCarousel();
				bool home = drawScreen == SCREEN_GAMELIST && ((Home_active() && !Home_isList() && !home_car) ||
															  (GridView_homeGrid() && top->entries->count > 0));
				// a Carousel's fade starts at the rows' ground (CarPicture_rowAlpha: lighter over its Backdrop picture,
				// so the picture shows through the top row). It eases, so only the strip drawn is made, in a surface of
				// its own refilled as it changes: the shared fade cache would store a full fade each frame of the ease.
				bool carousel = drawScreen == SCREEN_GAMELIST && (RowView_active() || home_car);
				SDL_Surface* fade = NULL;
				if (carousel) {
					static float strip_edge = -1.0f;
					static int strip_fade_h = -1;
					Uint8 ground = CarPicture_rowAlpha();
					float edge = ground == UI_MENU_BAR_ALPHA ? 0.9f : ground / 255.0f;
					if (!carousel_fade || carousel_fade->w != screen->w || strip_edge != edge ||
						strip_fade_h != fade_h) {
						UI_easedFadeTop(&carousel_fade, screen->w, fade_h, bar_h, edge, 3.5f);
						strip_edge = edge;
						strip_fade_h = fade_h;
					}
					fade = carousel_fade;
				} else if (!home) {
					fade = UI_easedFadeSurface(screen->w, fade_h, 0.9f, 3.5f, true);
				}
				// cached: blit right away. A Grid screen paints its body plain black, so the part below the strip would
				// only be painted over. Carousel and Backdrop: their body is plain black, or the picture, or a sprite
				// frame's body that must hold nothing but what the row left there.
				bool strip_only = drawScreen == SCREEN_GAMELIST &&
								  (GridView_active() || RowView_active() || MinView_active() || home_car);
				if (fade && screen_clear && !over_art) // nothing drawn under it yet: the fade's own pixels
					UI_fillFade(fade, strip_only ? &(SDL_Rect){0, 0, screen->w, bar_h} : NULL, screen, 0, 0);
				else if (fade)
					UI_blitFade(fade, strip_only ? &(SDL_Rect){0, 0, screen->w, bar_h} : NULL, screen, 0, 0);
				// a game list's title where its content starts: a List's rows' text (as its hint bar), else the side
				// margin (the Grid's tiles, the Carousel's and Backdrop's captions)
				int title_x = currentScreen != SCREEN_GAMELIST ? -1
							  : GameList_listShown()		   ? GameList_textX()
															   : NX_DP(NX_MENU_GUTTER_DP);
				TTF_Font* title_font = drawScreen == SCREEN_GAMELIST ? GameList_titleFont() : NULL;
				char title_caps[sizeof(list_title)];
				if (title_font && menu_title) {
					GameList_titleText(menu_title, title_caps, sizeof(title_caps));
					menu_title = title_caps;
				}
				ow = UI_renderMenuBarAt(screen, menu_title, list_count[0] ? list_count : NULL, title_font, title_x, false,
										over_art);
				MenuTabs_setStatusWidth(ow);
				if (currentScreen == SCREEN_GAMELIST && stack->count == 1)
					MenuTabs_renderRow(screen, ow); // before the capture below: a slide back to a root keeps the tabs
			} else {
				ow = UI_renderMenuBar(screen, menu_title);
				MenuTabs_setStatusWidth(ow);
			}

			// capture menu bar for fixed overlay during animation
			SDL_Surface* menuBarSurface = NULL;
			if (animationdirection != ANIM_NONE)
				menuBarSurface = UI_captureMenuBar(screen);

			if (startgame) {
				// a resume leaves the last frame for minarch's screenshot to replace: a
				// black hidden flip here is what the display shows once nextui exits
				if (!Launcher_isResumeLaunch()) {
					GFX_clearLayers(LAYER_ALL);
					GFX_clear(screen);
					GFX_flipHidden();
				}
			} else if (drawScreen == SCREEN_GAMESWITCHER) {
				GameSwitcher_render(lastScreen, blackBG, gsanimdir, ow);
				lastScreen = SCREEN_GAMESWITCHER;
			} else {
				GameSwitcher_readyList(); // the switcher's List: its selection's resume state (a no-op otherwise)
				GameList_render(screen, lastScreen, show_setting, blackBG);
				RowView_renderExit(screen); // B's fade out of a Backdrop game list: the whole frame toward black
				lastScreen = SCREEN_GAMELIST;
			}

			if (animationdirection != ANIM_NONE) {
				if (CFG_getMenuTransitions()) {
					if (lastScreen != SCREEN_GAMESWITCHER) {
						if (blackBG)
							GFX_drawOnLayer(blackBG, 0, 0, screen->w, screen->h, 1.0f, 0,
											LAYER_BACKGROUND);
						requestBackgroundReupload();
					}
					GFX_clearLayers(LAYER_TRANSITION);
					GFX_clearLayers(LAYER_THUMBNAIL);
					bool top_owned_by_page = lastScreen == SCREEN_GAMELIST && !MenuTabs_topRowKept();
					if (menuBarSurface && !top_owned_by_page)
						GFX_drawOnLayer(menuBarSurface, 0, 0, screen->w,
										menuBarSurface->h, 1.0f, 0, LAYER_OVERLAY);
					GFX_flipHidden();
					SDL_Surface* tmpNewScreen = GFX_captureRendererToSurface();
					if (tmpNewScreen) {
						SDL_SetSurfaceBlendMode(tmpNewScreen, SDL_BLENDMODE_BLEND);
						GFX_clearLayers(LAYER_THUMBNAIL);
						// The captured page already holds the list's info lines (LAYER_OVERLAY); keep
						// only the fixed menu bar on that layer while the pages slide. When the page
						// owns the top-left (no tabs/title), horizontal slides pin only the right-side
						// status icons so the page's top-left title/row slides with it.
						GFX_clearLayers(LAYER_OVERLAY);
						SDL_Surface* slideOverlay = NULL;
						if (top_owned_by_page && (animationdirection == SLIDE_LEFT || animationdirection == SLIDE_RIGHT)) {
							int sx = MenuTabs_topRowRight(screen->w);
							if (menuBarSurface && sx < menuBarSurface->w) {
								slideOverlay = cropSurfaceRect(menuBarSurface,
															   (SDL_Rect){sx, 0, menuBarSurface->w - sx, menuBarSurface->h});
								if (slideOverlay)
									GFX_drawOnLayer(slideOverlay, sx, 0, slideOverlay->w, slideOverlay->h, 1.0f, 0,
													LAYER_OVERLAY);
							}
						} else if (top_owned_by_page &&
								   (animationdirection == SLIDE_UP || animationdirection == SLIDE_DOWN)) {
							int bh = UI_menuBarHeight();
							slideOverlay = cropSurfaceRect(tmpNewScreen, (SDL_Rect){0, 0, tmpNewScreen->w, bh});
							if (slideOverlay)
								GFX_drawOnLayer(slideOverlay, 0, 0, slideOverlay->w, slideOverlay->h, 1.0f, 0,
												LAYER_OVERLAY);
						} else if (menuBarSurface) {
							GFX_drawOnLayer(menuBarSurface, 0, 0, screen->w,
											menuBarSurface->h, 1.0f, 0, LAYER_OVERLAY);
						}
						if (animationdirection == SLIDE_LEFT)
							GFX_animateSlidePages(
								tmpOldScreen, 0, 0, 0 - FIXED_WIDTH, 0,
								tmpNewScreen, FIXED_WIDTH, 0, 0, 0,
								FIXED_WIDTH, FIXED_HEIGHT, 250, LAYER_THUMBNAIL);
						if (animationdirection == SLIDE_RIGHT)
							GFX_animateSlidePages(
								tmpOldScreen, 0, 0, FIXED_WIDTH, 0,
								tmpNewScreen, 0 - FIXED_WIDTH, 0, 0, 0,
								FIXED_WIDTH, FIXED_HEIGHT, 250, LAYER_THUMBNAIL);
						if (animationdirection == SLIDE_DOWN ||
							animationdirection == SLIDE_UP) {
							// Vertical (game switcher) transitions must hold the
							// top menu bar fixed, matching the horizontal folder
							// slides. Horizontal works because each sliding page's
							// own menu bar never leaves the top strip the fixed
							// LAYER_OVERLAY bar covers; a vertical slide would drag
							// those bars down through the content region where the
							// overlay no longer masks them. So slide only the
							// region *below* the bar and let the fixed overlay own
							// the top strip.
							int bar_h = SCALE1(BUTTON_SIZE) +
										SCALE1(BUTTON_MARGIN * 2);
							SDL_Surface* oldContent =
								cropBelowMenuBar(tmpOldScreen, bar_h);
							SDL_Surface* newContent =
								cropBelowMenuBar(tmpNewScreen, bar_h);
							if (oldContent && newContent) {
								int cw = newContent->w;
								int ch = newContent->h;
								if (animationdirection == SLIDE_UP)
									GFX_animateSlidePages(
										oldContent, 0, bar_h, 0, bar_h - ch,
										newContent, 0, bar_h + ch, 0, bar_h,
										cw, ch, 250, LAYER_THUMBNAIL);
								else
									GFX_animateSlidePages(
										oldContent, 0, bar_h, 0, bar_h + ch,
										newContent, 0, bar_h - ch, 0, bar_h,
										cw, ch, 250, LAYER_THUMBNAIL);
							}
							if (oldContent)
								SDL_FreeSurface(oldContent);
							if (newContent)
								SDL_FreeSurface(newContent);
						}
						GFX_clearLayers(LAYER_THUMBNAIL);
						GFX_clearLayers(LAYER_OVERLAY);
						if (slideOverlay)
							SDL_FreeSurface(slideOverlay);
						// the slide is over: the list's info lines go back on their layer
						if (lastScreen == SCREEN_GAMELIST)
							GameList_renderInfoLayer();
						SDL_FreeSurface(tmpNewScreen);
					}
				}
				// animation done
				animationdirection = ANIM_NONE;
			}
			if (menuBarSurface)
				SDL_FreeSurface(menuBarSurface);

			if (lastScreen == SCREEN_GAMELIST) {
				// Both GPU-layer uploads are deferred while the selection pill
				// is gliding: a full-screen layer upload costs ~25ms in one
				// frame — a visible mid-glide hitch. folderbgchanged /
				// thumbchanged stay latched, so the new background/thumbnail
				// lands on the first frame after the glide settles (via the
				// idle thumbchanged branch below). The Consoles carousel's background
				// (Layouts > Consoles background: Background) waits out the row's slide the same way.
				if (!GameList_pillAnimating() &&
					!(RowView_consoleBackground() && RowView_animating())) {
					updateBackgroundLayer(blackBG);
				}

				GFX_clearLayers(LAYER_TRANSITION);
				if (!GameList_scrollIsScrolling())
					GFX_clearLayers(LAYER_SCROLLTEXT);
			}
			if (ContextMenu_isOpen()) {
				GFX_clearLayers(LAYER_SCROLLTEXT);
				ContextMenu_render(screen);
			}
			// the Layout panel over the page (which re-lays out under it as its values change), under any toast
			if (LayoutPanel_isOpen() && lastScreen == SCREEN_GAMELIST)
				LayoutPanel_render(screen);
			// SELECT + LEFT / RIGHT's notice over all of it (the page, the options menu, the panel): never hidden. The
			// screen shown, not lastScreen (the Game Switcher's List draws as a game list and sets that too)
			if (!startgame && currentScreen == SCREEN_GAMELIST)
				LayoutPanel_renderNotice(screen);
			if (!startgame) {								  // dont flip if game gonna start
				unsigned long work_ms = SDL_GetTicks() - now; // this frame's input and render
				// Consoles/Collections Grid, Carousels or Minimal drew their
				// pictures as GPU sprites and nothing into the screen's body: only the bars' rows need uploading (a
				// game list's Grid, as Home's, draws into the screen). Not on the first such frame (the texture's body
				// may hold the last screen), nor one whose row filled the body anew (another kind of sprite frame left
				// it otherwise), nor under a context menu or a transition (both draw over the body).
				bool sprites_now = RowView_takeSpritesUsed() && drawScreen == SCREEN_GAMELIST;
				bool body_changed = RowView_takeBodyChanged();
				int bar_ys[2] = {0, screen->h - BAR_HEIGHT}, bar_hs[2] = {BAR_HEIGHT, BAR_HEIGHT};
				if (sprites_now && sprites_last && GFX_flipCount() == last_frame_flip && !body_changed && !frame_animated &&
					!ContextMenu_isOpen())
					PLAT_setUploadBands(bar_ys, bar_hs, 2);
				// A List with all its rows on the GPU, after one: the body between the header's fade and the hint bar
				// is clear in both (the rows, pill and art are sprites, the band its layer): only the header with its
				// fade and the hint bar's rows go up, not a hash of the whole screen.
				SDL_Rect list_row = {0, 0, 0, 0};
				bool list_clear_now =
					drawScreen == SCREEN_GAMELIST && !sprites_now && GameList_listBodyClear(&list_row);
				if (list_clear_now && list_clear_last && GFX_flipCount() == last_frame_flip && !frame_animated &&
					!ContextMenu_isOpen()) {
					// the header with its fade, the hint bar, and the marquee row where it was and where it is
					int top_h = BAR_HEIGHT + NX_DP(48);
					int hint_top = UI_buttonHintBarTop(screen->h);
					int ys[4] = {0, hint_top}, hs[4] = {top_h, screen->h - hint_top}, n = 2;
					if (list_row_last.h > 0)
						ys[n] = list_row_last.y, hs[n++] = list_row_last.h;
					if (list_row.h > 0 && !(list_row_last.h > 0 && list_row.y == list_row_last.y))
						ys[n] = list_row.y, hs[n++] = list_row.h;
					PLAT_setUploadBands(ys, hs, n);
				}
				list_clear_last = list_clear_now && !frame_animated && !ContextMenu_isOpen();
				list_row_last = list_row;
				// a Backdrop sprite frame's body is clear (its picture shows through from under the screen): only the
				// bars' rows of the screen texture are composited, not a full-screen blend of clear pixels
				if (sprites_now && !frame_animated && !ContextMenu_isOpen() && RowView_hasPicture() &&
					RowView_gameSprites())
					PLAT_setScreenDrawBands(bar_ys, bar_hs, 2);
				sprites_last = sprites_now;
				GFX_flip(screen);
				last_frame_flip = GFX_flipCount();
				static bool first_frame_stamped = false;
				if (!first_frame_stamped) {
					first_frame_stamped = true;
					bootStamp("first frame");
					if (held_frame) { // the screen nextui drew is up: the held picture is done
						PLAT_setClearImage(NULL);
						SDL_FreeSurface(held_frame);
						held_frame = NULL;
					}
					if (!cpu_policy_started)
						startCPUPolicy(cpuBootDone());
				}
				// build ahead in what's left of the frame, assuming the next costs what this one did: a held D-pad
				// redraws every frame, and this is what lands its steps on cached items. No redraw: the next frame
				// picks them up.
				if (drawScreen == SCREEN_GAMELIST && !ContextMenu_isOpen() && work_ms + PREFETCH_MARGIN_MS < 16)
					GameList_prefetchIdle(SDL_GetTicks() + (Uint32)(16 - PREFETCH_MARGIN_MS - work_ms));
			}

			if (tmpOldScreen)
				SDL_FreeSurface(tmpOldScreen);

			dirty = false;
		} else if (backgroundLayerPending() ||
				   (GameList_scrollBusy() && !ContextMenu_isOpen())) {
			updateBackgroundLayer(blackBG);
			// Same flash as the dirty pass (see gamelist.c / 81a0c40a): the idle
			// marquee tick presents the screen itself (ScrollText_animateOnly ->
			// GFX_scrollTextTexture -> PLAT_GPU_Flip), which would blink the
			// marquee band out from under the context menu's scrim. Gate the
			// scrollBusy *term* too, not just the tick: needs_scroll stays
			// latched while the menu is open, so an otherwise-idle loop must
			// fall through to the sleeping path below instead of spinning here.
			if (drawScreen != SCREEN_GAMESWITCHER && !ContextMenu_isOpen()) {
				GameList_scrollTickIdle();
			} else {
				SDL_Delay(16);
			}
			// Flush layer changes (e.g. new thumbnail) to screen
			if (getNeedDraw()) {
				PLAT_GPU_Flip();
				setNeedDraw(0);
			}
			dirty = false;
		} else {
			// want to draw only if needed. getNeedDraw() is an SDL atomic, so it
			// needs no locking — holding the loader queue mutexes here (across the
			// idle SDL_Delay below) only blocked the worker threads from dequeuing
			// pending thumbnail/background loads for up to IDLE_FRAME_MS.
			if (getNeedDraw()) {
				PLAT_GPU_Flip();
				setNeedDraw(0);
			} else {
				// build ahead what the view's next move draws first, in part of the slot (no redraw: the next real
				// frame picks it up). Done (or nothing to build), it returns at once; while more remains the 16 ms
				// cadence holds, and only then does the deep-idle one take over.
				bool prefetching = drawScreen == SCREEN_GAMELIST && !ContextMenu_isOpen() &&
								   GameList_prefetchIdle((Uint32)now + PREFETCH_IDLE_MS);
				unsigned long elapsed = SDL_GetTicks() - now;
				int frame_target =
					(!prefetching && SDL_GetTicks() - last_active_input > IDLE_TIMEOUT_MS) ? IDLE_FRAME_MS : 16;
				if (elapsed < frame_target)
					SDL_Delay(frame_target - elapsed);
			}
		}

		// animation does not carry over between loops, this should only ever be set
		// by input handling and directly consumed by the following render pass
		assert(animationdirection == ANIM_NONE);

		// handle HDMI change
		static int had_hdmi = -1;
		int has_hdmi = GetHDMI();
		if (had_hdmi == -1)
			had_hdmi = has_hdmi;
		if (has_hdmi != had_hdmi) {
			had_hdmi = has_hdmi;

			Entry* entry = top->selected >= 0 && top->selected < top->entries->count
							   ? top->entries->items[top->selected]
							   : NULL;
			LOG_info("restarting after HDMI change... (%s)\n",
					 entry ? entry->path : "no selection");
			if (entry)
				saveLast(entry->path);
			sleep(4);
			quit = true;
		}
	}

	// External launches replace this process, so the OS can reclaim its memory,
	// descriptors, and worker threads. The parent reads /tmp/next only after exit.
	if (startgame || exists("/tmp/next")) {
		AutoArt_stop();
		// a resume: minarch puts the state's screenshot up over this frame,
		// so leaving it there skips a black flash between the two
		if (Launcher_isResumeLaunch()) {
			// DRM (tg5050): the screen goes black when the display is released, so a
			// child keeps this frame up instead; GFX_quit would take it down
			if (PLAT_holdDisplayOnExit())
				_exit(0);
			PLAT_keepScreenOnQuit();
		}
		GFX_quit();
		_exit(0);
	}

	Menu_quit();
	PWR_quit();
	PAD_quit();

	// Cleanup scroll text state
	GameList_clearScroll();
	Home_quit();
	GridView_quit();
	MinView_quit();
	RowView_quit();
	Tiles_quit();
	UIFont_quit(); // before GFX_quit: TTF fonts close while the TTF state is intact

	// Cleanup worker threads and their synchronization primitives
	AutoArt_quit();
	GameInfo_quit();
	HomeStats_quit();
	HomeShelves_quit();
	HomeArt_quit();
	CollCount_quit(); // writes the count cache when it changed
	cleanupImageLoaderPool();

	GFX_quit(); // Cleanup video subsystem first to stop GPU threads

	// Now safe to free surfaces after GPU threads are stopped
	if (blackBG)
		SDL_FreeSurface(blackBG);
	if (folderbgbmp)
		SDL_FreeSurface(folderbgbmp);
	if (thumbbmp)
		SDL_FreeSurface(thumbbmp);

	// Stop the rumble thread before QuitSettings() munmaps the libmsettings
	// shared memory it polls (GetRumble()), or its next poll segfaults.
	VIB_quit();
	QuitSettings();
}