// pico8native_libretro.so: a libretro core that runs the user's official PICO-8
// (pico8_64 from Bios/P8 or Bios/PICO) as a child process with pico8shim.so
// preloaded, and drives it one frame per retro_run over the shared-memory block
// in p8ipc.h. The shim does the SDL side (video, audio, input, clock); this file
// starts and ends the child and moves frames, samples and buttons.
//
// PICO-8 may stall its main thread (a BBS download, a slow cart, system()): retro_run
// waits for a frame only briefly and shows the last one again until it comes, so
// minarch's menu and sleep keep working. The frame is "outstanding" until then; no
// second one is asked for, and a save or load first waits for it, as commands only
// run while the shim is parked. Only the child dying, or no frame for 30 s, ends the
// game.
//
// The child is a direct fork+execve of the frontend: the shim's parked wait gives
// up only when its parent is gone (getppid), and PR_SET_PDEATHSIG kills it if the
// frontend dies without unloading. ASLR is off in the child so a save state
// (shim/state.c) puts PICO-8's memory back at the addresses it was taken from.
//
// Save states: the shim snapshots PICO-8's memory into the ipc block's state[]
// while it is parked, behind a p8state_hdr the core fills (pico8_64's SHA-256 and
// the cart's name, checked before a state is let near PICO-8). serialize_size is
// not fixed (SET_SERIALIZATION_QUIRKS says so): it takes the snapshot and reports
// its size, rounded up. minarch writes states uncompressed by default, so a fixed
// upper bound would write 24 MB per save. Rewind is not supported: each state is
// megabytes.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/personality.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "../common/nx_libretro.h"
#include "core_args.h"
#include "p8ipc.h"
#include "p8state.h"

#define CORE_NAME "PICO-8 (native)"
#define CORE_VERSION "1.0"
#define DEFAULT_RATE 22050
#define FRAME_WAIT_MS 50	 // how long one retro_run waits for its frame before showing the last one
#define STALL_LIMIT_MS 30000 // a frame (or pico8_64's boot, ~0.6 s) not done in this long ends the game
#define QUIT_TIMEOUT_MS 1000
#define WAIT_SLICE_MS 250	   // frame waits check that the child is still alive this often
#define STATE_TIMEOUT_MS 10000 // taking or putting back a state: tens to hundreds of ms
#define STATE_RETRIES 4		   // frames run to bring PICO-8 to a present for a state
#define STATE_SIZE_STEP (256u << 10)
#define ENV_MAX 512
#define P8_PATH 1024 // paths the core builds; env strings add a name to one

extern char** environ;

static retro_environment_t environ_cb;
static retro_video_refresh_t video_cb;
static retro_audio_sample_batch_t audio_batch_cb;
static retro_input_poll_t input_poll_cb;
static retro_input_state_t input_state_cb;
static retro_log_printf_t log_cb;

static struct {
	struct p8ipc* ipc;
	char ipc_path[64];
	pid_t child;
	int dead;				// the child failed or exited; retro_run only waits for the frontend to stop
	int clean_exit;			// the child exited with status 0 (PICO-8's own shutdown)
	int outstanding;		// a frame_req was posted whose frame_done has not come: the shim is not parked
	int out_cmd;			// ...for a command, which leaves no picture or sound
	int unshown;			// a frame came after its retro_run gave up on it: the next retro_run shows it
	struct timespec posted; // when the outstanding request was posted
	unsigned frame;			// frames done (retro_run's, and those a state command asked for)
	unsigned phase;			// where in the 17/17/16 ms pattern the next frame is
	unsigned rate;			// sample rate reported to the frontend
	int rate_refused;		// the frontend would not take a new rate; logged once
	char cart[P8_PATH];
	uint8_t sha[32]; // of the pico8_64 started, which states must match
	int states;		 // states are possible this game: pico8_64 hashed, the shim has them on
	// the last snapshot taken, still in ipc->state while no frame has run since
	int snap_valid;
	unsigned snap_frame;
	size_t snap_len;
	size_t state_size; // what serialize_size last reported: rounded up, never shrinks
	int waiting;	   // "the cart has not started yet" was logged (minarch retries a resume every frame)
} p8 = {.child = -1, .rate = DEFAULT_RATE};

static void core_log(enum retro_log_level level, const char* fmt, ...) {
	char msg[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	if (log_cb)
		log_cb(level, "pico8native: %s", msg);
	else
		fprintf(stderr, "pico8native: %s", msg);
}

// Directory this .so lives in (the pak), where pico8shim.so and lib/ sit
static int pak_dir(char* out, size_t size) {
	Dl_info info;
	if (!dladdr((void*)pak_dir, &info) || !info.dli_fname)
		return -1;
	const char* slash = strrchr(info.dli_fname, '/');
	if (!slash)
		return snprintf(out, size, ".") >= (int)size ? -1 : 0;
	return snprintf(out, size, "%.*s", (int)(slash - info.dli_fname), info.dli_fname) >= (int)size ? -1 : 0;
}

static int mkdir_p(const char* path) {
	char buf[PATH_MAX];
	if (snprintf(buf, sizeof(buf), "%s", path) >= (int)sizeof(buf))
		return -1;
	for (char* p = buf + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		mkdir(buf, 0755);
		*p = '/';
	}
	return mkdir(buf, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

static void describe_exit(int status, char* out, size_t size) {
	if (WIFEXITED(status))
		snprintf(out, size, "exited with status %d", WEXITSTATUS(status));
	else if (WIFSIGNALED(status))
		snprintf(out, size, "killed by signal %d", WTERMSIG(status));
	else
		snprintf(out, size, "stopped (status 0x%x)", status);
}

// Reaps the child if it has exited; 1 if it is gone
static int child_gone(void) {
	if (p8.child <= 0)
		return 1;
	int status;
	pid_t w = waitpid(p8.child, &status, WNOHANG);
	if (w == 0)
		return 0;
	if (w == p8.child) {
		char how[64];
		describe_exit(status, how, sizeof(how));
		core_log(RETRO_LOG_INFO, "pico8_64 %s\n", how);
		p8.clean_exit = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	}
	p8.child = -1;
	return 1;
}

// Waits for frame_done, giving up early if the child dies. 0 ok, -1 timeout, -2 child gone.
static int wait_done(int timeout_ms) {
	for (int waited = 0; waited < timeout_ms; waited += WAIT_SLICE_MS) {
		int slice = timeout_ms - waited < WAIT_SLICE_MS ? timeout_ms - waited : WAIT_SLICE_MS;
		if (p8ipc_wait(&p8.ipc->frame_done, slice) == 0)
			return 0;
		if (child_gone())
			return p8ipc_wait(&p8.ipc->frame_done, 0) == 0 ? 0 : -2; // a last post before exiting
	}
	return -1;
}

// Ends the child: QUIT through the shim if it is parked, then SIGKILL after 1 s.
// Safe to call more than once and from atexit.
static void stop_child(int ask) {
	if (p8.child > 0) {
		if (ask && p8.ipc && !p8.dead) {
			// the shim answers QUIT at once and PICO-8 exits on its own well inside 1 s
			p8.ipc->cmd = P8CMD_QUIT;
			sem_post(&p8.ipc->frame_req);
			for (int i = 0; i < QUIT_TIMEOUT_MS / 10 && !child_gone(); i++)
				usleep(10000);
		}
		if (p8.child > 0) {
			if (ask)
				core_log(RETRO_LOG_WARN, "pico8_64 did not quit in time; killing it\n");
			kill(p8.child, SIGKILL);
			waitpid(p8.child, NULL, 0);
			p8.child = -1;
		}
	}
	if (p8.ipc) {
		p8ipc_close(p8.ipc);
		p8.ipc = NULL;
	}
	if (p8.ipc_path[0]) {
		unlink(p8.ipc_path);
		p8.ipc_path[0] = '\0';
	}
}

static void stop_child_atexit(void) {
	stop_child(0); // the frontend is going away: no time for a polite quit
}

// The shim's last failure, bounded: it writes the field from another process
static int reason_len(void) {
	return p8.ipc ? (int)strnlen(p8.ipc->reason, sizeof(p8.ipc->reason)) : 0;
}

static void request_shutdown(const char* why) {
	if (p8.dead)
		return;
	p8.dead = 1;
	p8.outstanding = 0;
	int n = reason_len();
	core_log(RETRO_LOG_ERROR, "%s%s%.*s\n", why, n ? "; shim: " : "", n, n ? p8.ipc->reason : "");
	struct retro_message_ext msg = {
		.msg = p8.frame ? "PICO-8 stopped working." : "PICO-8 could not start. Check pico8_64 and pico8.dat in the Bios folder.",
		.duration = 5000,
		.level = RETRO_LOG_ERROR,
		.target = RETRO_MESSAGE_TARGET_ALL,
		.type = RETRO_MESSAGE_TYPE_NOTIFICATION,
		.progress = -1,
	};
	environ_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &msg);
	environ_cb(RETRO_ENVIRONMENT_SHUTDOWN, NULL);
}

// The child is gone: quitting from PICO-8's own pause menu exits with 0 and ends the
// game as a normal quit; anything else, or before a first frame, is a failure
static void child_ended(void) {
	if (p8.dead)
		return;
	if (!p8.clean_exit || p8.frame == 0) {
		request_shutdown("pico8_64 ended");
		return;
	}
	p8.dead = 1;
	p8.outstanding = 0;
	core_log(RETRO_LOG_INFO, "PICO-8 quit; ending the game\n");
	environ_cb(RETRO_ENVIRONMENT_SHUTDOWN, NULL);
}

// fork + execve of pico8_64. Everything the child needs is built here, in the
// parent: between fork and execve the child only makes async-signal-safe calls.
static int spawn(char* const* argv, char* const* envp) {
	pid_t parent = getpid();
	pid_t pid = fork();
	if (pid < 0)
		return -1;
	if (pid == 0) {
		prctl(PR_SET_PDEATHSIG, SIGKILL);
		if (getppid() != parent) // the frontend died before the line above
			_exit(127);
		// its own process group: a signal to the frontend's group is not PICO-8's
		setpgid(0, 0);
		// the frontend's display, audio and input fds stay with the frontend
		for (int fd = 3; fd < 1024; fd++)
			close(fd);
		// execve keeps ignored signals and the mask: hand PICO-8 the defaults
		struct sigaction dfl = {.sa_handler = SIG_DFL};
		for (int sig = 1; sig < NSIG; sig++)
			sigaction(sig, &dfl, NULL); // SIGKILL/SIGSTOP and libc's own just fail
		sigset_t none;
		sigemptyset(&none);
		sigprocmask(SIG_SETMASK, &none, NULL);
		personality(ADDR_NO_RANDOMIZE);
		execve(argv[0], argv, envp);
		_exit(127);
	}
	p8.child = pid;
	return 0;
}

static long ms_since(const struct timespec* t0) {
	struct timespec t1;
	clock_gettime(CLOCK_MONOTONIC, &t1);
	return (long)((t1.tv_sec - t0->tv_sec) * 1000 + (t1.tv_nsec - t0->tv_nsec) / 1000000);
}

static int start(const char* cart) {
	const char *system_dir = NULL, *save_dir = NULL;
	environ_cb(RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY, &system_dir);
	environ_cb(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &save_dir);

	char runtime[P8_PATH], bin[P8_PATH + 16];
	if (!system_dir || core_find_runtime(system_dir, runtime, sizeof(runtime)) != 0) {
		core_log(RETRO_LOG_ERROR, "pico8_64 and pico8.dat not found in %s or its sibling PICO\n",
				 system_dir ? system_dir : "(no system dir)");
		return -1;
	}
	snprintf(bin, sizeof(bin), "%s/pico8_64", runtime);

	// A state only loads into the pico8_64 that saved it
	p8.states = 0;
	struct p8state_hdr h;
	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (p8state_sha256_file(bin, p8.sha) != 0)
		core_log(RETRO_LOG_WARN, "cannot read %s: save states are off\n", bin);
	else if (!cart || p8state_hdr_init(&h, p8.sha, cart) != 0)
		core_log(RETRO_LOG_WARN, "the cart's file name is too long for a state: save states are off\n");
	else {
		p8.states = 1;
		snprintf(p8.cart, sizeof(p8.cart), "%s", cart);
	}
	core_log(RETRO_LOG_INFO, "hashed pico8_64 in %ld ms\n", ms_since(&t0));

	char pak[P8_PATH];
	if (pak_dir(pak, sizeof(pak)) != 0) {
		core_log(RETRO_LOG_ERROR, "cannot find the core's own directory\n");
		return -1;
	}

	const char* shared = getenv("SHARED_USERDATA_PATH");
	static char home[P8_PATH], cdata[P8_PATH], config[P8_PATH + 16];
	snprintf(home, sizeof(home), "%s/P8-native/home", shared && *shared ? shared : "/mnt/SDCARD/.userdata/shared");
	snprintf(cdata, sizeof(cdata), "%s/cdata", save_dir && *save_dir ? save_dir : "/mnt/SDCARD/Saves/P8");
	if (mkdir_p(home) != 0)
		core_log(RETRO_LOG_WARN, "cannot create %s: %s\n", home, strerror(errno));
	snprintf(config, sizeof(config), "%s/config.txt", home);
	int fixed = core_force_framerate_control(config);
	if (fixed == 1)
		core_log(RETRO_LOG_INFO, "set host_framerate_control 1 in %s\n", config);
	else if (fixed < 0)
		core_log(RETRO_LOG_WARN, "could not check host_framerate_control in %s\n", config);

	snprintf(p8.ipc_path, sizeof(p8.ipc_path), "/tmp/p8native.%d.ipc", (int)getpid());
	p8.ipc = p8ipc_create(p8.ipc_path);
	if (!p8.ipc) {
		core_log(RETRO_LOG_ERROR, "cannot create %s: %s\n", p8.ipc_path, strerror(errno));
		p8.ipc_path[0] = '\0';
		return -1;
	}

	char* argv[8];
	if (core_build_argv(bin, home, cart, argv, 8) < 0) {
		core_log(RETRO_LOG_ERROR, "no cart to run\n");
		stop_child(0);
		return -1;
	}

	// The child gets the toolchain SDL2 shipped in <pak>/lib (it has the offscreen
	// video driver the device SDL2 lacks) ahead of whatever the frontend inherited.
	static char e_ipc[96], e_home[P8_PATH + 32], e_cdata[P8_PATH + 32], e_preload[P8_PATH + 32], e_libpath[P8_PATH * 4];
	const char* inherited = getenv("LD_LIBRARY_PATH");
	snprintf(e_ipc, sizeof(e_ipc), "P8NATIVE_IPC=%s", p8.ipc_path);
	snprintf(e_home, sizeof(e_home), "P8NATIVE_HOME=%s", home);
	snprintf(e_cdata, sizeof(e_cdata), "P8NATIVE_CDATA=%s", cdata);
	snprintf(e_preload, sizeof(e_preload), "LD_PRELOAD=%s/pico8shim.so", pak);
	snprintf(e_libpath, sizeof(e_libpath), "LD_LIBRARY_PATH=%s/lib%s%s", pak, inherited && *inherited ? ":" : "",
			 inherited ? inherited : "");
	// P8NATIVE_STATES=1 puts PICO-8's allocations in the shim's save-state arena
	const char* set[] = {e_ipc, e_home, e_cdata, e_preload, e_libpath, "SDL_VIDEODRIVER=offscreen",
						 "SDL_AUDIODRIVER=dummy", p8.states ? "P8NATIVE_STATES=1" : "P8NATIVE_STATES=0", NULL};
	static char* envp[ENV_MAX];
	if (core_build_env(environ, set, envp, ENV_MAX) < 0) {
		core_log(RETRO_LOG_ERROR, "environment too large\n");
		stop_child(0);
		return -1;
	}

	if (spawn(argv, envp) != 0) {
		core_log(RETRO_LOG_ERROR, "fork failed: %s\n", strerror(errno));
		stop_child(0);
		return -1;
	}
	core_log(RETRO_LOG_INFO, "started %s (pid %d) -run %s\n", bin, (int)p8.child, cart);
	return 0;
}

void retro_set_environment(retro_environment_t cb) {
	environ_cb = cb;
	struct retro_log_callback logging;
	if (cb(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &logging) && logging.log)
		log_cb = logging.log;
}
void retro_set_video_refresh(retro_video_refresh_t cb) {
	video_cb = cb;
}
void retro_set_audio_sample(retro_audio_sample_t cb) {
	(void)cb;
}
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) {
	audio_batch_cb = cb;
}
void retro_set_input_poll(retro_input_poll_t cb) {
	input_poll_cb = cb;
}
void retro_set_input_state(retro_input_state_t cb) {
	input_state_cb = cb;
}

void retro_init(void) {
	static int registered;
	if (!registered && atexit(stop_child_atexit) == 0)
		registered = 1;
}

void retro_deinit(void) {
	stop_child(1);
}

unsigned retro_api_version(void) {
	return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info* info) {
	memset(info, 0, sizeof(*info));
	info->library_name = CORE_NAME;
	info->library_version = CORE_VERSION;
	info->valid_extensions = "p8|png";
	info->need_fullpath = true;
	info->block_extract = false;
}

void retro_get_system_av_info(struct retro_system_av_info* info) {
	memset(info, 0, sizeof(*info));
	info->geometry.base_width = P8_W;
	info->geometry.base_height = P8_H;
	info->geometry.max_width = P8_W;
	info->geometry.max_height = P8_H;
	info->geometry.aspect_ratio = 1.0f;
	info->timing.fps = 60.0;
	info->timing.sample_rate = p8.rate;
}

void retro_set_controller_port_device(unsigned port, unsigned device) {
	(void)port, (void)device;
}

static char* game_path; // the cart retro_load_game was given, for a reset to start again

// Per-child state; the sample rate and state size stay with the frontend's view of the game
static void clear_child_state(void) {
	p8.dead = 0;
	p8.clean_exit = 0;
	p8.outstanding = 0;
	p8.out_cmd = 0;
	p8.unshown = 0;
	p8.frame = 0;
	p8.phase = 0;
	p8.snap_valid = 0;
	p8.waiting = 0;
}

// PICO-8 has no reset of its own: quit it and start the cart again
void retro_reset(void) {
	if (p8.dead)
		return;
	stop_child(1);
	clear_child_state();
	if (start(game_path) != 0)
		request_shutdown("cannot restart pico8_64");
}

bool retro_load_game(const struct retro_game_info* game) {
	enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
	if (!environ_cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt)) {
		core_log(RETRO_LOG_ERROR, "XRGB8888 is not supported\n");
		return false;
	}
	// PICO-8's buttons as the shim maps them (fake08's layout); Start opens PICO-8's pause menu
	static const struct retro_input_descriptor desc[] = {
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left"},
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up"},
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down"},
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right"},
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "O"},
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "X"},
		{0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Pause"},
		{0, 0, 0, 0, NULL},
	};
	environ_cb(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void*)desc);
	uint64_t quirks = RETRO_SERIALIZATION_QUIRK_CORE_VARIABLE_SIZE;
	environ_cb(RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS, &quirks);

	clear_child_state();
	p8.rate = DEFAULT_RATE;
	p8.rate_refused = 0;
	p8.state_size = 0;
	free(game_path);
	game_path = game && game->path ? strdup(game->path) : NULL;
	return start(game_path) == 0;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info* info, size_t num) {
	(void)type, (void)info, (void)num;
	return false;
}

void retro_unload_game(void) {
	stop_child(1);
	free(game_path);
	game_path = NULL;
}

unsigned retro_get_region(void) {
	return RETRO_REGION_NTSC;
}

// Posts a request: a frame (cmd P8CMD_NONE, with the buttons already in ipc) or a
// command. The shim must be parked: nothing outstanding.
static void post(uint32_t cmd) {
	if (cmd == P8CMD_NONE) // 60 Hz in whole ms: 17, 17, 16 is exactly 50 ms per 3 frames
		p8.ipc->frame_ms = p8.phase++ % 3 == 2 ? 16 : 17;
	p8.ipc->cmd = cmd;
	p8.outstanding = 1;
	p8.out_cmd = cmd != P8CMD_NONE;
	clock_gettime(CLOCK_MONOTONIC, &p8.posted);
	sem_post(&p8.ipc->frame_req);
}

// Waits up to timeout_ms for the outstanding request. 0: the shim is parked (a frame that
// came is left unshown for retro_run); 1: still running; -1: the child is gone or stuck
// past STALL_LIMIT_MS, and the frontend has been asked to shut down.
static int settle(int timeout_ms) {
	if (!p8.outstanding)
		return 0;
	int r = wait_done(timeout_ms);
	if (r == -2) {
		child_ended();
		return -1;
	}
	if (r != 0) {
		if (ms_since(&p8.posted) < STALL_LIMIT_MS)
			return 1;
		request_shutdown("pico8_64 stopped answering");
		return -1;
	}
	p8.outstanding = 0;
	if (!p8.out_cmd) {
		p8.frame++;
		p8.unshown = 1;
	}
	// both sides have the block mapped now: no file to leave behind if the frontend is killed
	if (p8.ipc_path[0]) {
		unlink(p8.ipc_path);
		p8.ipc_path[0] = '\0';
	}
	return 0;
}

// Brings the shim to a parked state for a command, waiting out a frame still running.
// 0 parked; -1 not (the reason is in ipc->reason, or the game is ending).
static int park(void) {
	int r = settle(STATE_TIMEOUT_MS);
	if (r > 0)
		snprintf(p8.ipc->reason, sizeof(p8.ipc->reason), "PICO-8 is still busy with a frame");
	return r == 0 ? 0 : -1;
}

// A SAVE or LOAD in the shim; returns its cmd_result (0: failed). A shim parked
// between presents asks for a frame first; that frame's picture and sound are dropped.
static int32_t state_command(uint32_t cmd) {
	if (park() != 0)
		return 0;
	p8.ipc->reason[0] = '\0'; // the shim is parked: only a failure of this command lands here
	for (int tries = 0;; tries++) {
		p8.ipc->cmd_result = 0;
		post(cmd);
		if (park() != 0)
			return 0;
		int32_t result = p8.ipc->cmd_result;
		if (result != P8CMD_RETRY)
			return result;
		if (tries == STATE_RETRIES) {
			snprintf(p8.ipc->reason, sizeof(p8.ipc->reason), "PICO-8 did not reach a frame");
			return 0;
		}
		post(P8CMD_NONE);
		if (park() != 0)
			return 0;
		p8.unshown = 0;
	}
}

// Where the 17/17/16 pattern stands once PICO-8's clock reads ticks: after 3k frames it
// is at 50k, after 3k+1 at 50k+17, after 3k+2 at 50k+34
static unsigned phase_at(uint32_t ticks) {
	switch (ticks % 50) {
	case 0:
		return 0;
	case 17:
		return 1;
	default:
		return 2;
	}
}

// States can be taken or put back now: the shim parked after a first frame, with
// states on. The shim turning them off (its arena full) turns them off for the game.
static int states_now(void) {
	if (!p8.states || p8.dead || !p8.ipc || park() != 0 || p8.frame == 0)
		return 0;
	if (!p8.ipc->state_available) {
		p8.states = 0;
		core_log(RETRO_LOG_WARN, "PICO-8 runs without save states (see the shim's log)\n");
		return 0;
	}
	return 1;
}

// Takes a snapshot into ipc->state unless the one there is still current (no frame
// has run since). 0 ok; -1 if none can be taken now.
static int capture(void) {
	if (!states_now())
		return -1;
	if (p8.snap_valid && p8.snap_frame == p8.frame)
		return 0;
	p8.snap_valid = 0;
	if (!p8.ipc->state_ready)
		return -1; // the cart has not started
	struct p8state_hdr h;
	if (p8state_hdr_init(&h, p8.sha, p8.cart) != 0)
		return -1;
	memcpy(p8.ipc->state, &h, sizeof(h));

	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	int32_t n = state_command(P8CMD_SAVE);
	if (n <= 0) {
		int len = reason_len();
		core_log(RETRO_LOG_ERROR, "cannot take a state: %.*s\n", len, len ? p8.ipc->reason : "no answer");
		return -1;
	}
	struct p8state_hdr got;
	const char* why = NULL;
	if ((size_t)n > P8IPC_STATE_MAX ||
		p8state_check(p8.ipc->state, (size_t)n, P8IPC_STATE_MAX - sizeof(got), p8.sha, p8.cart, &got, &why) != 0 ||
		sizeof(got) + got.len != (size_t)n) {
		core_log(RETRO_LOG_ERROR, "the shim's state is not one this core can load (%s)\n", why ? why : "its size");
		return -1;
	}
	p8.snap_valid = 1;
	p8.snap_frame = p8.frame;
	p8.snap_len = (size_t)n;
	core_log(RETRO_LOG_INFO, "took a state of %zu KB in %ld ms\n", p8.snap_len >> 10, ms_since(&t0));
	return 0;
}

// The state's size is only known once it is taken. Before the cart has started there is
// none to take, and the upper bound lets minarch read any state for the resume retries.
// minarch asks on every menu redraw: while a frame is still running it gets the last
// answer at once rather than waiting the frame out (a save or load does wait), or the
// smallest size when there is none yet. A state that needs more is refused, and the next
// answer is its size.
size_t retro_serialize_size(void) {
	if (!p8.states)
		return 0; // pico8_64 unreadable, or the shim has them off: minarch offers no states
	int busy = settle(FRAME_WAIT_MS) != 0;
	if (busy || capture() != 0) {
		if (!p8.states)
			return 0;
		if (p8.state_size)
			return p8.state_size;
		return busy && p8.frame ? STATE_SIZE_STEP : P8IPC_STATE_MAX;
	}
	size_t want = (p8.snap_len + STATE_SIZE_STEP - 1) / STATE_SIZE_STEP * STATE_SIZE_STEP;
	if (want > p8.state_size)
		p8.state_size = want;
	return p8.state_size;
}

bool retro_serialize(void* data, size_t size) {
	if (!data || capture() != 0)
		return false;
	if (size < p8.snap_len) { // it grew since minarch asked; minarch asks again
		core_log(RETRO_LOG_INFO, "a state of %zu bytes does not fit in %zu\n", p8.snap_len, size);
		return false;
	}
	memcpy(data, p8.ipc->state, p8.snap_len);
	memset((uint8_t*)data + p8.snap_len, 0, size - p8.snap_len);
	return true;
}

// This state will never load: minarch then stops offering it, and shows why
static bool refuse(const char* why) {
	core_log(RETRO_LOG_ERROR, "cannot load the state: %s\n", why);
	struct nx_state_refused refused = {NX_STATE_NEVER, why, NULL};
	environ_cb(NX_ENVIRONMENT_STATE_REFUSED, &refused);
	return false;
}

// The cart's data file holds other values than the state: whether the frontend asks the
// player first, instead of loading the state now
static bool frontend_asks(void) {
	char path[sizeof(p8.ipc->save_path)];
	snprintf(path, sizeof(path), "%.*s", (int)sizeof(path) - 1, p8.ipc->save_path);
	struct nx_state_refused refused = {NX_STATE_OLDER_SAVE, NULL, path};
	return environ_cb(NX_ENVIRONMENT_STATE_REFUSED, &refused);
}

bool retro_unserialize(const void* data, size_t size) {
	struct p8state_hdr h;
	const char* why = NULL;
	if (!p8.dead && !p8.states)
		return refuse("save states are off");
	// before the first frame too: a wrong state is refused at once, not after the retries
	if (!p8.dead && p8state_check(data, size, P8IPC_STATE_MAX - sizeof(h), p8.sha, p8.cart, &h, &why) != 0)
		return refuse(why);
	if (!states_now())
		return !p8.dead && !p8.states ? refuse("save states are off") : false;
	if (!p8.ipc->state_ready) {
		if (!p8.waiting)
			core_log(RETRO_LOG_INFO, "the cart has not started yet; the state waits for it\n");
		p8.waiting = 1;
		return false;
	}
	p8.waiting = 0;
	size_t n = sizeof(h) + h.len;
	p8.snap_valid = 0; // state[] is about to hold this state instead
	memcpy(p8.ipc->state, data, n);
	p8.ipc->state_len = (uint32_t)n;

	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	int32_t result = state_command(P8CMD_LOAD);
	if (result == P8CMD_OLDER_SAVE) {
		if (frontend_asks())
			return false;
		result = state_command(P8CMD_LOAD_ANY);
	}
	if (result <= 0) {
		char reason[sizeof(p8.ipc->reason) + 1];
		int len = reason_len();
		snprintf(reason, sizeof(reason), "%.*s", len, p8.ipc->reason);
		if (!len)
			strcpy(reason, "no answer");
		if (result == P8CMD_NEVER)
			return refuse(reason);
		core_log(RETRO_LOG_ERROR, "cannot load the state: %s\n", reason);
		return false;
	}
	p8.unshown = 0; // a frame from before the load
	// PICO-8's clock is back at the state's; the pattern goes on from there as it did
	// after the save (every clock value is a sum of 17, 17, 16, ... from 0)
	p8.phase = phase_at(h.ticks);
	core_log(RETRO_LOG_INFO, "loaded a state of %zu KB in %ld ms\n", n >> 10, ms_since(&t0));
	return true;
}

void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned index, bool enabled, const char* code) {
	(void)index, (void)enabled, (void)code;
}

void* retro_get_memory_data(unsigned id) {
	(void)id;
	return NULL;
}
size_t retro_get_memory_size(unsigned id) {
	(void)id;
	return 0;
}

static void push_audio(void) {
	uint32_t frames = p8.ipc->audio_frames;
	if (frames > P8IPC_AUDIO_MAX)
		frames = P8IPC_AUDIO_MAX;
	const int16_t* data = p8.ipc->audio;
	while (frames) {
		size_t took = audio_batch_cb(data, frames);
		if (!took || took > frames)
			break;
		data += took * 2;
		frames -= took;
	}

	uint32_t rate = p8.ipc->audio_rate;
	if (rate && rate != p8.rate && !p8.rate_refused) {
		struct retro_system_av_info av;
		retro_get_system_av_info(&av);
		av.timing.sample_rate = rate;
		if (environ_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &av))
			p8.rate = rate;
		else {
			p8.rate_refused = 1;
			core_log(RETRO_LOG_WARN, "PICO-8 audio is %u Hz but the frontend kept %u Hz\n", rate, p8.rate);
		}
	}
}

void retro_run(void) {
	input_poll_cb();
	if (p8.dead || !p8.ipc) {
		video_cb(NULL, P8_W, P8_H, P8_W * sizeof(uint32_t));
		return;
	}

	uint32_t buttons = 0;
	for (unsigned id = 0; id <= RETRO_DEVICE_ID_JOYPAD_R3; id++)
		if (input_state_cb(0, RETRO_DEVICE_JOYPAD, 0, id))
			buttons |= 1u << id;
	// A frame an earlier retro_run gave up on is shown when it comes, instead of a new one
	int r = p8.unshown ? 0 : settle(FRAME_WAIT_MS);
	if (r == 0 && !p8.unshown) {
		p8.ipc->buttons = buttons;
		post(P8CMD_NONE);
		r = settle(FRAME_WAIT_MS);
	}
	if (r != 0) { // the last picture again, and no sound, until the frame comes
		video_cb(NULL, P8_W, P8_H, P8_W * sizeof(uint32_t));
		return;
	}
	// The shim is parked until the next frame_req, so fb and audio are stable here
	p8.unshown = 0;
	video_cb(p8.ipc->fb, P8_W, P8_H, P8_W * sizeof(uint32_t));
	push_audio();
}
