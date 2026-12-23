// Desktop build of the Music Player (UI only, no audio output).
//
// On the device the UI (musicplayer.elf) starts the playback owner musicplayerd.elf as
// its own process and talks to it over a Unix socket; the owner outlives the UI so
// music keeps playing in the launcher. On the desktop no device binary runs, so the
// owner's code (musicplayerd.c's main and its own copies of player.c, radio.c,
// podcast.c, config.c, ...) is prelinked into one object whose only global symbol is
// musicplayerd_main (workspace/desktop/Makefile: ld -r -exported_symbol), linked into
// the UI binary and run on a thread here. Owner and UI keep separate module state, as
// two processes would; what they share is what two device processes share: the
// platform stand-ins (desktop_platform.c, desktop_msettings.c: the music volume) and
// the socket protocol between them.
//
// Audio: SDL's dummy driver, which consumes the callback at real-time pace (the decoder
// runs, the position advances) and outputs nothing. libfdk-aac is a silent stand-in
// (fdk_aac_stub.c): AAC/M4A files and AAC radio frame and "play" as silence.
//
// Socket: NX_MUSIC_SOCKET (read by both sides) points into the instance dir's tmp, as
// bind()/connect() are not remapped by the paths dylib. Without NXDESKTOP_ROOT (or with
// one too long for a socket path) the owner is not started at all, rather than binding
// the device default /tmp/trimui_music in the real /tmp; the UI then shows its own
// "Starting music service..." screen and B leaves.
//
// Lifetime: the owner lives and dies with the UI process. MusicClient_quit (the UI's
// exit path) asks it to shut down (MUSIC_CMD_SHUTDOWN: it saves its resume state) and
// waits for the thread; an atexit hook covers any other exit. nextui then finds no
// owner (MusicService_isPlaying() == 0), as on a device whose owner has exited.
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "music_service_client.h"
#include "music_service_protocol.h"

int musicplayerd_main(void);

int DesktopMusic_startOwner(void);
void DesktopMusic_stopOwner(void);

enum { OWNER_NONE,
	   OWNER_RUNNING,
	   OWNER_DONE };
static atomic_int owner_state = OWNER_NONE;
static pthread_t owner_thread;
static int owner_status;

// why the owner cannot run in this process (NULL = it can)
static const char* owner_disabled;

__attribute__((constructor)) static void desktop_music_env(void) {
	// before SDL's audio subsystem is first initialised (the owner's Player_coreInit);
	// SDL_AUDIODRIVER is SDL2's name, SDL_AUDIO_DRIVER SDL3's (sdl2-compat)
	setenv("SDL_AUDIODRIVER", "dummy", 1);
	setenv("SDL_AUDIO_DRIVER", "dummy", 1);
	const char* root = getenv("NXDESKTOP_ROOT");
	if (!root || !root[0]) {
		owner_disabled = "NXDESKTOP_ROOT is not set (no instance dir for its socket)";
		return;
	}
	char path[sizeof(((struct sockaddr_un*)0)->sun_path)];
	int n = snprintf(path, sizeof(path), "%s/tmp/trimui_music/control.sock", root);
	if (n <= 0 || (size_t)n >= sizeof(path)) {
		owner_disabled = "the instance dir is too long for a socket path";
		return;
	}
	setenv(MUSIC_SERVICE_SOCKET_ENV, path, 1);
}

static void* owner_main(void* arg) {
	(void)arg;
	fprintf(stderr, "[desktop] music: playback owner started in-process (no audio output)\n");
	owner_status = musicplayerd_main();
	fprintf(stderr, "[desktop] music: playback owner exited (%d)\n", owner_status);
	atomic_store(&owner_state, OWNER_DONE);
	return NULL;
}

static void stop_at_exit(void) {
	DesktopMusic_stopOwner();
}

// music_client.c's start_daemon on the desktop. The owner runs once per process: its
// statics (the quit flag) are not reset, and it does not idle-exit on the desktop.
int DesktopMusic_startOwner(void) {
	if (owner_disabled) {
		static int logged;
		if (!logged++)
			fprintf(stderr, "[desktop] music: playback owner not started: %s\n", owner_disabled);
		return -1;
	}
	int state = atomic_load(&owner_state);
	if (state == OWNER_RUNNING)
		return 0;
	if (state == OWNER_DONE)
		return -1;
	// before the thread exists: an owner that exits at once stores DONE itself
	atomic_store(&owner_state, OWNER_RUNNING);
	if (pthread_create(&owner_thread, NULL, owner_main, NULL) != 0) {
		atomic_store(&owner_state, OWNER_NONE);
		return -1;
	}
	atexit(stop_at_exit);
	return 0;
}

void DesktopMusic_stopOwner(void) {
	if (atomic_load(&owner_state) != OWNER_RUNNING)
		return;
	int fd = MusicService_connect(NULL, 200);
	if (fd >= 0) {
		MusicResponseWire response;
		(void)MusicService_request(fd, MUSIC_CMD_SHUTDOWN, NULL, 0, &response, 1000);
		MusicService_disconnect(fd);
	}
	// its teardown can wait on the radio worker; give it 3 s, then let the process end
	for (int i = 0; i < 300 && atomic_load(&owner_state) == OWNER_RUNNING; i++)
		usleep(10000);
	if (atomic_load(&owner_state) == OWNER_DONE)
		pthread_join(owner_thread, NULL);
	else
		fprintf(stderr, "[desktop] music: playback owner still stopping, leaving it\n");
}

// musicplayer_compat.h: macOS has no pthread_mutex_timedlock. Poll trylock until the
// absolute CLOCK_REALTIME deadline (player_device.c waits at most 2 ms this way).
int desktop_pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline) {
	for (;;) {
		int rc = pthread_mutex_trylock(mutex);
		if (rc != EBUSY)
			return rc;
		struct timespec now;
		clock_gettime(CLOCK_REALTIME, &now);
		if (now.tv_sec > deadline->tv_sec ||
			(now.tv_sec == deadline->tv_sec && now.tv_nsec >= deadline->tv_nsec))
			return ETIMEDOUT;
		struct timespec pause = {0, 100000};
		nanosleep(&pause, NULL);
	}
}
