#include <stdio.h>
#include <stdlib.h>
#include <msettings.h>

#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>

// libretro-common
#include "libretro.h"

#include "defines.h"
#include "api.h"
#include "audio_manager.h"
#include "utils.h"
#include "notification.h"
#include "config.h"
#include "ra_integration.h"
#include "ma_cheats.h"
#include "ma_internal.h"
#include "ma_game.h"
#include "ma_saves.h"
#include "ma_rewind.h"
#include "ma_config.h"
#include "ma_cpu_profile.h"
#include "ma_shaders.h"
#include "ma_options.h"
#include "ma_opts_dump.h"
#include "ma_input.h"
#include "ma_video.h"
#include "ma_audio.h"
#include "ma_core.h"
#include "ma_menu.h"
#include "ma_netplay.h"
#include "ma_environment.h"
#include "ma_frontend_opts.h"
#include "ma_runframe.h"
#include "ma_bench.h"
#include "minarch.h"
#include "netplay.h"
#include "gbalink.h"
#include "netplay_helper.h"
#include "netplay_boot.h"
#include "core_netplay.h"
#include <SDL2/SDL_image.h>
#include <SDL2/SDL.h>
#include "ma_emutime.h"
#include "ma_present.h"
#include "ma_hwrender.h"

///////////////////////////////////////

SDL_Surface* screen;
int quit = 0;
int newScreenshot = 0;
int show_menu = 0;
int simple_mode = 0;
enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;

// default frontend options
int screen_scaling = SCALE_ASPECT;
int resampling_quality = 2;
int ambient_mode = 0;
int screen_effect = EFFECT_NONE;
int cfg_screenx = 64;
int cfg_screeny = 64;
int overlay = 0;
int use_core_fps = 0;
int sync_ref = 0;
int show_debug = 0;
int max_ff_speed = 3; // 4x
int ff_audio = 0;
int fast_forward = 0;
int rewind_pressed = 0;
int rewind_toggle = 0;
int ff_toggled = 0;
int ff_hold_active = 0;
int ff_paused_by_rewind_hold = 0;
int rewinding = 0;
int rewind_cfg_enable = MINARCH_DEFAULT_REWIND_ENABLE;
int rewind_cfg_buffer_mb = MINARCH_DEFAULT_REWIND_BUFFER_MB;
int rewind_cfg_granularity = MINARCH_DEFAULT_REWIND_GRANULARITY;
int rewind_cfg_audio = MINARCH_DEFAULT_REWIND_AUDIO;
int rewind_cfg_compress = 1;
int rewind_cfg_lz4_acceleration = MINARCH_DEFAULT_REWIND_LZ4_ACCELERATION;
// Gates Rewind_init from Config_syncFrontend until startup reaches the
// explicit Rewind_init in main() — config reads before that point must not
// allocate the rewind buffers (they'd do it once per rewind key).
int rewind_init_ready = 0;
int overclock = 3; // auto
int has_custom_controllers = 0;
int gamepad_type = 0;		 // index in gamepad_labels/gamepad_values
int gamepad_digital = 0;	 // every type is a digital pad (picodrive's 3/6-button): the stick stays the D-pad on each
int gamepad_type_locked = 0; // the pak locks minarch_gamepad_type (-minarch_gamepad_type): no Controller row

// When set, video_refresh_callback drops the frame. minarch_forceCoreOptionUpdate()
// uses this to run one core frame purely to trigger check_variables() without flashing.
int skip_video_output = 0;

// the display size, set from GFX_init's surface
int DEVICE_WIDTH = 0;
int DEVICE_HEIGHT = 0;
int DEVICE_PITCH = 0;

GFX_Renderer renderer;

///////////////////////////////////////

struct Core core;

struct Game game;

///////////////////////////////
static struct Special {
	int palette_updated;
} special;
void Special_updatedDMGPalette(int frames) {
	special.palette_updated = frames; // must wait a few frames
}
static void Special_refreshDMGPalette(void) {
	special.palette_updated -= 1;
	if (special.palette_updated > 0)
		return;

	int rgb = getInt("/tmp/dmg_grid_color");
	GFX_setEffectColor(rgb);
}
static void Special_init(void) {
	if (special.palette_updated > 1)
		special.palette_updated = 1;
}
void Special_render(void) {
	if (special.palette_updated)
		Special_refreshDMGPalette();
}
static void Special_quit(void) {
	unlink("/tmp/dmg_grid_color");
}
///////////////////////////////

#define PWR_UPDATE_FREQ 5
#define PWR_UPDATE_FREQ_INGAME 20

// gpSP's real link cable waits for the peer inside retro_run, which the Auto
// governor reads as idle and clocks down: both games slow down. While link
// traffic flows run at Performance; the user's setting returns when it stops.
static bool link_cpu_boost;
static void updateLinkCpuBoost(void) {
	bool want = GBALink_lockstepBusy();
	if (want == link_cpu_boost)
		return;
	link_cpu_boost = want;
	if (want)
		PWR_setCPUSpeed(CPU_SPEED_PERFORMANCE);
	else
		setOverclock(overclock);
	LOG_info("GBALink: link cable %s, CPU %s\n", want ? "busy" : "quiet", want ? "Performance" : "back to setting");
}

#define RESUME_PREVIEW_FRAMES 30 // frames the resume screenshot stays the clear image

static void dropResumePreview(SDL_Surface** preview) {
	PLAT_holdFrames(false);
	PLAT_setClearImage(NULL);
	SDL_FreeSurface(*preview);
	*preview = NULL;
}

// Returns whether a core option changed in the menu.
static int runMenu(void) {
	Lockstep_beforeMenu();
	if (Netplay_isConnected()) {
		Netplay_pause();
	}
	// A GBA link peer stops with us for the whole menu, setup and
	// teardown included: the wireless adapter gives up after ~0.5 s
	// of one-sided silence.
	GBALink_setPaused(true);
	PWR_updateFrequency(PWR_UPDATE_FREQ, 1);
	Menu_loop();
	GBALink_setPaused(false); // no-op once the menu left the session
	link_cpu_boost = false;	  // the menu restored the user's speed: boost again if still busy
	EmuTime_reset();		  // emulated-time pacing restarts after the menu
	// Process RA async operations while menu is shown
	RA_idle();
	if (Netplay_isPaused()) {
		Netplay_resume();
	}
	PWR_updateFrequency(PWR_UPDATE_FREQ_INGAME, 0);
	int changed = config.core.changed;
	chooseSyncRef();

	// Clear FF/rewind state if multiplayer is now active
	if (Multiplayer_isActive())
		Session_dropSoloState();
	return changed;
}

int main(int argc, char* argv[]) {
	if (argc >= 4 && argc <= 5 && !strcmp(argv[1], "--dump-options"))
		return OptsDump_run(argv[2], argv[3], argc == 5 ? argv[4] : NULL);

	pthread_t cpucheckthread;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	pthread_create(&cpucheckthread, &attr, PLAT_cpu_monitor, NULL);
	pthread_attr_destroy(&attr);
	Bench_init(); // NX_BENCH=1: one "[bench]" stats line per second (scripts/bench)

	PWR_setCPUSpeed(CPU_SPEED_PERFORMANCE); // start up in performance mode, faster init
	PWR_pinToCores(CPU_CORE_PERFORMANCE);	// thread affinity
	Audio_startWarmup();					// the codec's setup overlaps video and core loading

	char core_path[MAX_PATH];
	char rom_path[MAX_PATH];
	char tag_name[MAX_PATH];

	if (argc < 3)
		return EXIT_FAILURE;

	unlink(HELD_FRAME_PATH); // a marker left by a quit nextui never picked up
	snprintf(core_path, sizeof(core_path), "%s", argv[1]);
	snprintf(rom_path, sizeof(rom_path), "%s", argv[2]);
	getEmuName(rom_path, tag_name);

	// resuming: the startup flips show the state's screenshot, not black
	SDL_Surface* resume_preview = State_loadResumePreview(rom_path, tag_name);
	PLAT_setClearImage(resume_preview);
	if (resume_preview)
		Video_skipFadeIn(); // the game goes on from the frame already on screen

	screen = GFX_init(MODE_MENU);

	// initialize default shaders
	GFX_initShaders();
	PLAT_initNotificationTexture();

	PAD_init();
	DEVICE_WIDTH = screen->w;
	DEVICE_HEIGHT = screen->h;
	DEVICE_PITCH = screen->pitch;

	LEDS_initLeds();
	VIB_init();
	PWR_init();
	if (!HAS_POWER_BUTTON)
		PWR_disableSleep();
	IMG_Init(IMG_INIT_PNG);
	// A netplay session the core runs itself (flycast GGPO): read before the
	// core opens, since it also sets the core's disconnect timeout
	CoreNetplay_initFromEnv();
	if (CoreNetplay_isActive() && CoreNetplay_byeOpen(CORE_NETPLAY_BYE_PORT) != 0)
		LOG_warn("CoreNetplay: no goodbye channel, the peer's timeout will end its session\n");
	Core_open(core_path, tag_name);

	// declared before the goto: finish reads it
	int hold_frame = 0;
	int vulkan_stalled = 0; // the Vulkan bridge never showed a frame: leave with a notice
	Game_open(rom_path);
	if (!game.is_open)
		goto finish;

	simple_mode = exists(SIMPLE_MODE_PATH);

	// restore options
	Config_load();
	Config_init();
	Config_readOptions(); // cores with boot logo option (eg. gb) need to load options early
	setOverclock(overclock);

	// Per-pak thread placement (minarch_cpu_affinity). Must run before Core_init:
	// pinning the main thread here makes the core's own threads inherit the set.
	CpuProfile_applyAffinity();

	Core_init();

	// Initialize RetroAchievements after core.init() but before Core_load()
	// Set up memory accessors for achievement memory reading
	RA_setMemoryAccessors(core.get_memory_data, core.get_memory_size);
	RA_init();

	// the core waits for the other player inside load_game (up to a minute)
	if (CoreNetplay_isActive()) {
		Menu_notice("Connecting...", "Waiting for the other player.", 0);
	}
	Core_load();

	Input_init(NULL);
	Config_readOptions();  // but others load and report options later (eg. nes)
	Config_readControls(); // restore controls (after the core has reported its defaults)

	// Mute audio during startup to avoid pops (InitSettings would be logical, but too late)
	SND_overrideMute(1);
	Audio_joinWarmup();
	SND_init(core.sample_rate, core.fps);
	Audio_endWarmup(); // SDL's device holds the dmix open now
	InitSettings();	   // after we initialize audio
	AudioMgr_init();
	AudioMgr_setCallback(Audio_onSinkChanged);
	Menu_init();
	Notification_init();

	// Load game for RetroAchievements tracking (must be after Notification_init)
	// Pass ROM data if available, otherwise just path (for cores that load from file)
	{
		char* rom_path_for_ra = game.tmp_path[0] ? game.tmp_path : game.path;
		RA_setRecordedRomPath(game.path);
		RA_loadGame(rom_path_for_ra, game.data, game.size, core.tag, core.name);
	}

	// a netplay session starts from a clean boot on both sides
	if (!CoreNetplay_isActive() && State_resume() && State_resumeReplacesSave()) {
		bool resume = Menu_askOlderSave();
		LOG_info("Resume state holds another save than the card: %s\n", resume ? "resumed" : "started from the card's save");
		if (!resume) {
			State_startFromSave();
			dropResumePreview(&resume_preview);
		}
	}
	Menu_initState(); // make ready for state shortcuts

	PWR_disableAutosleep();
	// Wizard-launched netplay: start the link engine before the first frame.
	// On failure, exit via the normal quit route (quit=1 skips the main loop
	// and runs the full epilogue) instead of `goto finish` — the finish label
	// alone would skip Menu_quit/Notification_quit/QuitSettings/Video_cleanup,
	// all of which pair with initialization done above.
	if (NetplayBoot_startFromEnv(core.name) != 0) {
		const char* why = NetplayBoot_lastError();
		Menu_message((char*)(why ? why : "Netplay connection failed."), (char*[]){"A", "OKAY", NULL});
		quit = 1;
	} else {
		// session on the device's own save: its old auto-resume state would
		// resume to before the session (no-op for plain launches and clients)
		Menu_dropAutoResumeForSession();
	}

	// we dont need five second updates while ingame, and wifi status isnt displayed either
	PWR_updateFrequency(PWR_UPDATE_FREQ, 0);

	// one flip right before the loop, so the first frame starts from a vsync
	GFX_clearAll();
	GFX_clearLayers(0);
	GFX_clear(screen);

	// need to draw real black background first otherwise u get weird pixels sometimes
	// (the resume screenshot instead, until the core's first frame replaces it)
	PLAT_drawClearImage(screen);
	GFX_flip(screen);
	GFX_clear(screen);
	PLAT_holdFrames(resume_preview && State_isResumePending()); // see the main loop

	Special_init(); // after config

	chooseSyncRef();

	int has_pending_opt_change = 0;

	// then initialize custom  shaders from settings
	initShaders();
	Config_readOptions();
	applyShaderSettings();
	int rewind_initialized = Rewind_init(core.serialize_size ? core.serialize_size() : 0);
	rewind_init_ready = 1; // from here on Config_syncFrontend may re-init rewind
	if (rewind_initialized && core.serialize_size)
		Rewind_on_state_change();
	// release config when all is loaded
	Config_free();

	Input_armTerminate(true);
	while (!quit) {
		GFX_startFrame();
		Bench_tick(SDL_GetTicks());

		// Late affinity sweep (minarch_cpu_affinity=big): the GPU driver spins up
		// its mali-* worker threads lazily, so re-pin them ~2 s after the loop's
		// first iteration. One-shot; no-op for the other modes.
		static uint32_t loop_start_ms = 0;
		static bool late_swept = false;
		if (loop_start_ms == 0)
			loop_start_ms = SDL_GetTicks();
		if (!late_swept && SDL_GetTicks() - loop_start_ms > 2000) {
			late_swept = true;
			CpuProfile_lateSweep();
		}

		// The OSD panel is up: hold the game on its frame, silent, until it closes.
		// Compositing the panel over a running game costs enough kernel time to
		// drop frames and stutter the audio on heavy cores (PPSSPP). Never with a
		// link or netplay peer, which would stall or desync waiting for us.
		static bool osd_paused = false;
		if (!Multiplayer_isActive() && PLAT_isOSDShown()) {
			osd_paused = true;
			input_poll_callback(); // drains SDL events: the OSD's power widget quits us
			Input_runDeferred();
			SDL_Delay(10);
			continue;
		}
		if (osd_paused) {
			osd_paused = false;
			EmuTime_reset(); // emulated-time pacing restarts after the pause, as after the menu
		}

		// Netplay: synchronize inputs BEFORE running the core. If we're still waiting
		// on the peer this frame, skip it but still read input: the menu must open
		// here too, or a peer gone silent in its own menu leaves no way out.
		int16_t sticks[4];
		Input_getLocalSticks(sticks);
		Netplay_setLocalAnalog(sticks);
		if (!Lockstep_update()) {
			input_poll_callback();
			Input_runDeferred();
			if (show_menu)
				has_pending_opt_change = runMenu();
			continue;
		}

		GBALink_update();
		GBALink_pollAndDeliverPackets();
		updateLinkCpuBoost();
		if (GBALink_peerPaused()) { // the other player's menu is open: wait with them (frozen frame)
			input_poll_callback();
			Input_runDeferred();
			SDL_Delay(10);
			continue;
		}
		Link_update();

		// the other player left on purpose: end now, not at the core's timeout
		if (CoreNetplay_isActive() && CoreNetplay_byePoll()) {
			LOG_info("CoreNetplay: the other player left\n");
			CoreNetplay_markEnded();
			quit = 1;
			break;
		}
		if (Multiplayer_isActive()) {
			core.run(); // link/netplay drives timing; rewind & FF are disabled
		} else {
			Cheats_applyMemory(); // never in netplay/link: the peer's RAM would differ
			run_frame();
		}
		Input_runDeferred(); // power, save/load/reset shortcuts: never from inside core.run()
		// The game runs and is heard but no frame can reach the screen: end it
		// by the normal quit route. That writes no resume point, and the game's
		// own save as on any quit (when it differs from the card).
		if (!quit && HWR_vulkanStalled()) {
			LOG_error("Vulkan bridge showed no frame after %d tries, leaving\n", HWR_VULKAN_STALL_COPIES);
			vulkan_stalled = 1;
			quit = 1;
			break;
		}
		if (!quit && State_isOlderSaveFound()) {
			bool resume = Menu_askOlderSaveInGame();
			LOG_info("The card holds newer game data than the resume state: %s\n", resume ? "resumed" : "started from the card's");
			State_answerOlderSave(resume);
			if (!resume) {
				dropResumePreview(&resume_preview);
			}
		}
		// a link game too: a trade must be on both cards. Not in a lockstep session, where a stall holds both players
		if (!quit && !Netplay_isConnected() && !CoreNetplay_isActive())
			SRAM_flushTick();
		if (resume_preview) {
			// a state the core takes late (mupen64plus-next): its boot frames stay
			// behind the screenshot. Then it stays the clear image a little longer,
			// for a core whose frame size settles on a later frame (flycast)
			static int preview_frames = 0;
			int pending = State_isResumePending();
			PLAT_holdFrames(pending);
			if (!pending && ++preview_frames >= RESUME_PREVIEW_FRAMES) {
				dropResumePreview(&resume_preview);
			}
		}
		Core_applyPendingAV();
		if (Netplay_isActive()) {
			Netplay_postFrame();
		}

		// Process RetroAchievements for this frame
		RA_doFrame();

		// Update and render notifications overlay
		Notification_update(SDL_GetTicks());

		// Poll for volume/brightness/colortemp changes and show system indicators.
		// The setting guards the whole block, so with it off the three sysfs/msettings
		// reads are skipped too.
		if (CFG_getNotifyAdjustments()) {
			static int last_volume = -1;
			static int last_brightness = -1;
			static int last_colortemp = -1;

			int cur_volume = GetVolume();
			int cur_brightness = GetBrightness();
			int cur_colortemp = GetColortemp();

			if (last_volume == -1) {
				// First frame - just initialize cached values, don't show indicator
				last_volume = cur_volume;
				last_brightness = cur_brightness;
				last_colortemp = cur_colortemp;
			} else {
				// Check for changes
				if (cur_volume != last_volume) {
					last_volume = cur_volume;
					Notification_showSystemIndicator(SYSTEM_INDICATOR_VOLUME);
				}
				if (cur_brightness != last_brightness) {
					last_brightness = cur_brightness;
					Notification_showSystemIndicator(SYSTEM_INDICATOR_BRIGHTNESS);
				}
				if (cur_colortemp != last_colortemp) {
					last_colortemp = cur_colortemp;
					Notification_showSystemIndicator(SYSTEM_INDICATOR_COLORTEMP);
				}
			}
		}

		if (Present_lockFrameState()) {	   // the present thread may be uploading the layer
			Notification_renderToLayer(5); // Always call - handles cleanup when inactive
			Present_unlockFrameState();
		}

		if (has_pending_opt_change) {
			has_pending_opt_change = 0;
			Present_stop();
			if (Core_updateAVInfo()) {
				SND_resetAudio(core.sample_rate, core.fps);
				SetVolume(GetVolume());
			}
			chooseSyncRef();
		}

		if (show_menu)
			has_pending_opt_change = runMenu();

		AudioMgr_pollEvents(); // checks msettings for sink change, invokes callback
		Audio_checkAndResetIfNeeded();
	}
	Input_armTerminate(false); // from here Core_quit writes the save
	Present_stop();
	// leaving (menu, quit shortcut, power): tell the other player right away
	if (CoreNetplay_isActive())
		CoreNetplay_byeSend(CORE_NETPLAY_BYE_PORT);
	if (CoreNetplay_hasEnded())
		Menu_notice("Netplay ended", "The other player left or the connection was lost.", 3000);
	else if (Environment_stopReason())
		Menu_notice("The game had to close", Environment_stopReason(), 5000);
	if (vulkan_stalled)
		Menu_noticeVulkanFailed();
	// a held frame (MENU+SELECT, Quit from the menu): no fade, the frame stays up
	// until nextui starts on the same picture (HELD_FRAME_PATH)
	hold_frame = exists(HELD_FRAME_PATH);
	SDL_Surface* converted = hold_frame ? NULL : Menu_captureScreenSurface(screen->format->format);
	if (converted) {
		GFX_animateSurfaceOpacity(converted, 0, 0, converted->w, converted->h, 255, 0, CFG_getMenuTransitions() ? 200 : 20, 1);
		SDL_FreeSurface(converted);
	}

	Video_cleanup();

	PLAT_clearTurbo();

	Menu_quit();
	Notification_quit();

finish:

	Netplay_quitAll();
	CoreNetplay_byeClose();

	// Unload game and shutdown RetroAchievements before Core_quit
	RA_unloadGame();
	RA_quit();

	Game_close();
	State_freeUndo();
	Rewind_free();
	Core_quit();
	Core_close();
	Config_quit();
	Special_quit();
	PWR_quit();
	VIB_quit();
	AudioMgr_quit();
	// No SND_quit(): after it, SDL does not reconnect a Bluetooth stream on the
	// next start.
	PAD_quit();
	if (hold_frame) {
		// the frame stays up for nextui: tearing the GL window down blanks
		// the screen (Brick), so the process exit frees it; DRM (tg5050) blanks it
		// once released, so a child holds it until nextui's first frame
		PLAT_holdDisplayOnExit();
	} else {
		PLAT_keepScreenOnQuit(); // the fade-out already ended on black
		GFX_quit();
	}
	Menu_waitScreenshotSave();
	// Last: QuitSettings() munmaps the libmsettings shared memory, which the
	// VIB_thread polls (GetRumble) until VIB_quit() above. A fault there takes the
	// process down mid-teardown, and while Core_quit() writes the SRAM file that
	// leaves a 0 KB .srm behind.
	QuitSettings();
	return EXIT_SUCCESS;
}

//////////////////////////////////////////////////////////////////////////////
// Accessor functions for external modules (netplay), prototypes in minarch.h
//////////////////////////////////////////////////////////////////////////////

// Core option accessors
char* minarch_getCoreOptionValue(const char* key) {
	return OptionList_getOptionValue(&config.core, key);
}
void minarch_setCoreOptionValue(const char* key, const char* value) {
	OptionList_setOptionValue(&config.core, key, value);
}

void minarch_setCoreOptionValueForSession(const char* key, const char* value) {
	Config_setSessionOption(key, value);
}

void minarch_beginOptionsBatch(void) {
	option_batch_mode = 1;
	option_batch_changed = 0;
}
void minarch_endOptionsBatch(void) {
	option_batch_mode = 0;
	if (option_batch_changed) {
		config.core.changed = 1;
		option_batch_changed = 0;
	}
}

// Force core to process option changes immediately (used by gblink.c)
// Runs one frame with video output suppressed to trigger check_variables()
void minarch_forceCoreOptionUpdate(void) {
	skip_video_output = 1;
	core.run();
	skip_video_output = 0;
}

// Reload the game to reinitialize core state (e.g., for gpSP serial mode changes)
// Unloads and reloads the ROM so the core re-reads options during load_game()
void minarch_reloadGame(void) {
	SRAM_write();
	core.unload_game();

	struct retro_game_info game_info = {};
	game_info.path = game.tmp_path[0] ? game.tmp_path : game.path;
	game_info.data = game.data;
	game_info.size = game.size;
	if (!core.load_game(&game_info)) {
		// The game was already unload_game()'d above; running the core now would
		// crash inside it (see Core_load). Quit cleanly instead of returning into
		// a main loop that keeps calling core.run() on a game-less core.
		LOG_error("core refused to reload game: %s\n", game_info.path);
		core.game_lost = 1;
		quit = 1;
		return;
	}

	SRAM_read();
	Core_updateAVInfo();
}
