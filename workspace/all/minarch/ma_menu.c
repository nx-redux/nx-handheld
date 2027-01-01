#include "ma_internal.h"
#include "ma_emutime.h"
#include "netplay.h"
#include "utils.h"
#include "arcade_names.h"
#include "core_netplay.h"
#include "gbalink.h"
#include "gblink.h"
#include "ui_confirmdialog.h"
#include "config.h"
#include "ui_list.h"
#include "ui_buttonhintbar.h"
#include "ui_menubar.h"
#include "ma_menu.h"
#include "ma_menu_internal.h"
#include "ma_menu_options.h"
#include "ma_menu_states.h"
#include "ma_netplay.h"
#include "ma_present.h"
#include "ma_saves.h"
#include "ma_save_paths.h"
#include "ma_game.h"
#include "ma_config.h"
#include "ma_core.h"
#include "ma_video.h"
#include "ra_integration.h"
#include "netplay_helper.h"
#include "notification.h"
#include <SDL2/SDL_image.h>

enum {
	ITEM_CONT,
	ITEM_SAVE,
	ITEM_LOAD,
	ITEM_OPTS,
	ITEM_QUIT,
};

MenuState menu = {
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
void Menu_syncDiscIndex(void) {
	int idx = SavePaths_discIndex(menu.disc_paths, menu.total_discs, game.path);
	if (idx >= 0)
		menu.disc = idx;
}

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
	// from here on a link cable game is an ordinary game on its own save, resume state included
	Link_beforeSleep();
	if (Multiplayer_isActive()) {
		// No state, no auto-resume: a netplay session can't be resumed, and
		// serializing flycast stops its emulator, which silently ends GGPO.
		// Sleeping (or powering off) in a core-run session is leaving it: tell
		// the other player now, and quit to the list on wake.
		if (CoreNetplay_isActive()) {
			CoreNetplay_byeSend(CORE_NETPLAY_BYE_PORT);
			quit = 1;
		}
		// The other side drops a silent player after 3 s: tell it now. This side
		// plays on alone when it wakes, and says so.
		Netplay_endForSleep();
	} else {
		int resume = Menu_saveAutoState();
		// a netplay client's autosave holds the host's data in /tmp: nothing
		// NextUI should resume into
		if (resume && prefixMatch(SDCARD_PATH, game.path) && Menu_netplaySavesMode() != NETPLAY_SAVES_COPY)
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
	if (unlink(Menu_autoSlotPreviewPath()) == 0)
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
	Link_afterSleep();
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

// During any netplay session MENU only asks whether to leave: states, rewind
// and fast-forward are off anyway, and a menu left open stalls the other player.
// Lockstep netplay and the GBA link pause both sides cleanly. The Game Boy link has
// no such message: the other game goes on and can lose bytes, so the dialog says so.
// A session the core runs itself (flycast GGPO) can't pause, the other
// player's game just waits for this one, so no answer within the grace ends
// the session (leaves), well before the core's disconnect timeout.
typedef struct {
	uint32_t start;
	uint32_t grace_ms;
	int seconds_left; // -1: no countdown
	bool menu_down;	  // MENU pressed while the dialog is up
	bool lockstep;	  // the session is netplay.c's
	bool gb_link;
} LeaveNetplayCtx;

static void leaveNetplay_render(SDL_Surface* dst, void* data) {
	LeaveNetplayCtx* ctx = data;
	char subtitle[128];
	if (ctx->seconds_left >= 0)
		snprintf(subtitle, sizeof(subtitle), "The other player is waiting: %d s left.", ctx->seconds_left);
	else if (ctx->gb_link)
		snprintf(subtitle, sizeof(subtitle), "The other player's game does not wait for you.");
	else
		snprintf(subtitle, sizeof(subtitle), "Leaving ends the netplay session.");
	UI_renderConfirmDialogHints(dst, "Leave netplay?", subtitle, (char*[]){"B", "CONTINUE", "A", "LEAVE", NULL});
}

static int leaveNetplay_handle(void* data) {
	LeaveNetplayCtx* ctx = data;
	if (Netplay_isConnected())
		Netplay_pollWhilePaused(); // keep the lockstep link alive, as the full menu did
	// Nothing left to ask: the session is over (the game's screen says why, or sleep
	// ended it), sleep already quit, or the host is sending the state and waits for our answer.
	if (quit || !Multiplayer_isActive() || (ctx->lockstep && Netplay_isStateIncoming()))
		return 0;
	if (CoreNetplay_byePoll()) { // the other player left meanwhile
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
	LeaveNetplayCtx ctx = {SDL_GetTicks(), grace, timed ? (int)(grace / 1000) : -1, false, Netplay_isConnected(), GBLink_isConnected()};
	if (!timed)
		PWR_disableAutosleep(); // sleep ends the session, and this question has no time limit
	UI_ModalOpts opts = {
		.screen = screen,
		.render = leaveNetplay_render,
		.handle = leaveNetplay_handle,
		.ctx = &ctx,
		.timeout_ms = timed ? grace : 0, // expiry returns -1: leave
		.reset_pad = true,
		.before_sleep = Menu_beforeSleep,
		.after_sleep = Menu_afterSleep,
	};
	int answer = UI_modalLoop(&opts);
	// sleep ended the session and used up the countdown: nothing to leave any more
	return answer > 0 || (answer < 0 && Multiplayer_isActive());
}

// The game's screen, ready for a dialog outside the menu.
static void Menu_takeScreen(void) {
	Present_stop();
	if (screen->w != DEVICE_WIDTH || screen->h != DEVICE_HEIGHT)
		screen = GFX_resize(DEVICE_WIDTH, DEVICE_HEIGHT, DEVICE_PITCH);
	GFX_clearShaders();
}

bool Menu_askOlderSave(void) {
	Menu_takeScreen();
	// presses made while the game loaded are not an answer
	PAD_poll();
	PAD_reset();
	// A keeps the game's save: a reflex confirm must not replace it
	return !UI_confirmModalHints(screen, "Older save in the resume point",
								 "This resume point holds an older save than the game's own. Start from the game's save, or resume anyway and replace it.",
								 (char*[]){"B", "RESUME ANYWAY", "A", "GAME'S SAVE", NULL}, NULL, true, true);
}

// After Menu_takeScreen with the game running: w, h and p are the game's screen from before.
static void Menu_giveScreenBack(int w, int h, int p) {
	GFX_clearAll();
	if (screen->w != w || screen->h != h)
		screen = GFX_resize(w, h, p);
	GFX_clear(screen);
	renderer.dst_p = 0; // the scaler and the shaders are set up again on the next frame
	EmuTime_reset();	// emulated-time pacing restarts, as after the menu
}

bool Menu_askOlderSaveInGame(void) {
	int w = screen->w, h = screen->h, p = screen->pitch;
	bool resume = Menu_askOlderSave();
	Menu_giveScreenBack(w, h, p);
	return resume;
}

void Menu_notice(const char* title, const char* subtitle, int hold_ms) {
	Menu_takeScreen();
	// the leave dialog's look, as a notice: no button row
	UI_renderConfirmDialogHints(screen, title, subtitle, (char*[]){NULL});
	GFX_flip(screen);
	if (hold_ms > 0)
		SDL_Delay(hold_ms);
}

static struct {
	int w, h, p;
} notice_screen;

void Menu_beginNotice(const char* title, const char* subtitle) {
	notice_screen.w = screen->w;
	notice_screen.h = screen->h;
	notice_screen.p = screen->pitch;
	Menu_notice(title, subtitle, 0);
}
void Menu_endNotice(void) {
	Menu_giveScreenBack(notice_screen.w, notice_screen.h, notice_screen.p);
}

void Menu_noticeVulkanFailed(void) {
	// Simple mode hides Emulator options, so name that step too
	Menu_notice("Vulkan could not start",
				simple_mode ? "Turn Simple mode off, then set the graphics backend or renderer to OpenGL in Emulator options."
							: "In Emulator options, set the graphics backend or renderer to OpenGL, then start the game again.",
				6000);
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
	if (!MapAlias_forPath(game.path, rom_name, sizeof(rom_name)))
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

	// the menu is drawn without the game's shaders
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
		// a GBA joiner may connect now, and again after a reload for our link mode: it is
		// told to wait for this menu (GBALink_notifyConnected)
		GBALink_update();
		GBALink_pollAndDeliverPackets();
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
				quit = 1;
				break;
			}
			if (!show_menu)
				break;
		}

		PWR_update(&dirty, &show_setting, Menu_beforeSleep, Menu_afterSleep);
		if (UI_statusBarChanged())
			dirty = true;
		if (dirty) {
			GFX_clear(screen);

			if (!background_drawn || PLAT_layerSerial(LAYER_BACKGROUND) != background_serial) {
				GFX_drawOnLayer(menu.bitmap, 0, 0, DEVICE_WIDTH, DEVICE_HEIGHT, 0.15f, 1, LAYER_BACKGROUND);
				background_serial = PLAT_layerSerial(LAYER_BACKGROUND);
				background_drawn = true;
			}

			UI_renderMenuBar(screen, rom_name);

			if (!mp_active && selected == ITEM_LOAD && State_hasUndo())
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "X", "UNDO LOAD", "A", "LOAD", NULL});
			else if (selected == ITEM_QUIT && Menu_canAutosaveQuit())
				UI_renderButtonHintBar(screen, (char*[]){"B", "BACK", "X", "QUIT", "A", "SAVE & QUIT", NULL});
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
#define WINDOW_RADIUS 4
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
		PWR_powerOff(0);

	PWR_disableAutosleep();
}
