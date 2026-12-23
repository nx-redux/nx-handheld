#ifndef NX_DESKTOP
#define _GNU_SOURCE

#include "alsa_config_watcher.h"
#include "defines.h"
#include "api.h"

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

// bt_device_watcher.c


#define WATCHED_DIR_FMT "%s"
#define WATCHED_FILE ".asoundrc"
// room for a few events per read (at least one of the largest): the watcher
// only ever sees a handful, and this buffer lives on the thread's stack
#define EVENT_BUF_LEN (16 * (sizeof(struct inotify_event) + NAME_MAX + 1))

static pthread_t watcher_thread;
static int inotify_fd = -1;
static int dir_watch_fd = -1;
static int file_watch_fd = -1;
static volatile int running = 0;
// PLAT_audioDeviceWatchUnregister writes here to wake the thread out of poll,
// so an app's exit doesn't wait for it
static int wake_pipe[2] = {-1, -1};
static void (*callback_fn)(void) = NULL;
static char watched_dir[MAX_PATH];
static char watched_file_path[MAX_PATH];

static void add_file_watch() {
	if (file_watch_fd >= 0)
		return; // already watching

	file_watch_fd = inotify_add_watch(inotify_fd, watched_file_path,
									  IN_MODIFY | IN_CLOSE_WRITE | IN_DELETE_SELF);
	if (file_watch_fd < 0) {
		if (errno != ENOENT) // ENOENT means file doesn't exist yet - no error needed
			LOG_error("PLAT_audioDeviceWatchRegister: failed to add file watch: %s\n", strerror(errno));
	} else {
		LOG_info("Watching file: %s\n", watched_file_path);
	}
}

static void remove_file_watch() {
	if (file_watch_fd >= 0) {
		inotify_rm_watch(inotify_fd, file_watch_fd);
		file_watch_fd = -1;
		LOG_info("Stopped watching file: %s\n", watched_file_path);
	}
}

static void* watcher_thread_func(void* arg) {
	char buffer[EVENT_BUF_LEN] __attribute__((aligned(__alignof__(struct inotify_event))));

	add_file_watch();

	while (running) {
		struct pollfd fds[2] = {{inotify_fd, POLLIN, 0}, {wake_pipe[0], POLLIN, 0}};
		if (poll(fds, 2, -1) < 0 && errno != EINTR)
			break;
		if (!running || (fds[1].revents & POLLIN))
			break;
		int length = read(inotify_fd, buffer, EVENT_BUF_LEN);
		if (length < 0) {
			if (errno == EAGAIN || errno == EINTR)
				continue;
			LOG_error("inotify read error: %s\n", strerror(errno));
			break;
		}

		for (int i = 0; i < length;) {
			struct inotify_event* event = (struct inotify_event*)&buffer[i];

			if (event->wd == dir_watch_fd) {
				if (event->len > 0 && strcmp(event->name, WATCHED_FILE) == 0) {
					if (event->mask & (IN_CREATE | IN_MOVED_TO)) {
						// a rename over the file (an atomic rewrite) puts a new inode under the name: the watch
						// on the old one is dead, so take a fresh one
						if (event->mask & IN_MOVED_TO)
							remove_file_watch();
						add_file_watch();
						if (callback_fn)
							callback_fn();
					}
					// IN_DELETE needs no handling here: the file watch's IN_DELETE_SELF covers it
				}
			} else if (event->wd == file_watch_fd) {
				if (event->mask & (IN_MODIFY | IN_CLOSE_WRITE | IN_DELETE_SELF)) {
					if (event->mask & IN_DELETE_SELF) {
						remove_file_watch();
						if (callback_fn)
							callback_fn();
					}
					// IN_CLOSE_WRITE alone needs no handling: it usually comes paired with IN_MODIFY
					else if (event->mask & IN_MODIFY) {
						if (callback_fn)
							callback_fn();
					}
				}
			}

			i += sizeof(struct inotify_event) + event->len;
		}
	}

	return NULL;
}

void PLAT_audioDeviceWatchRegister(void (*cb)(void)) {
	if (running)
		return; // Already running

	callback_fn = cb;

	const char* home = getenv("HOME");
	if (!home) {
		LOG_error("PLAT_audioDeviceWatchRegister: HOME environment variable not set\n");
		return;
	}

	snprintf(watched_dir, MAX_PATH, WATCHED_DIR_FMT, home);
	snprintf(watched_file_path, MAX_PATH, "%s/%s", watched_dir, WATCHED_FILE);

	LOG_info("PLAT_audioDeviceWatchRegister: Watching directory %s\n", watched_dir);
	LOG_info("PLAT_audioDeviceWatchRegister: Watching file %s\n", watched_file_path);

	inotify_fd = inotify_init1(IN_NONBLOCK);
	if (inotify_fd < 0) {
		LOG_error("PLAT_audioDeviceWatchRegister: failed to initialize inotify\n");
		return;
	}

	dir_watch_fd = inotify_add_watch(inotify_fd, watched_dir, IN_CREATE | IN_DELETE | IN_MOVED_TO);
	if (dir_watch_fd < 0) {
		LOG_error("PLAT_audioDeviceWatchRegister: failed to add directory watch\n");
		close(inotify_fd);
		inotify_fd = -1;
		return;
	}

	file_watch_fd = -1;

	if (pipe(wake_pipe) != 0) {
		LOG_error("PLAT_audioDeviceWatchRegister: failed to create wake pipe\n");
		inotify_rm_watch(inotify_fd, dir_watch_fd);
		close(inotify_fd);
		inotify_fd = -1;
		dir_watch_fd = -1;
		return;
	}

	running = 1;
	if (pthread_create(&watcher_thread, NULL, watcher_thread_func, NULL) != 0) {
		LOG_error("PLAT_audioDeviceWatchRegister: failed to create thread\n");
		inotify_rm_watch(inotify_fd, dir_watch_fd);
		close(inotify_fd);
		close(wake_pipe[0]);
		close(wake_pipe[1]);
		wake_pipe[0] = wake_pipe[1] = -1;
		inotify_fd = -1;
		dir_watch_fd = -1;
		running = 0;
	}
}

void PLAT_audioDeviceWatchUnregister(void) {
	if (!running)
		return;

	running = 0;
	if (write(wake_pipe[1], "x", 1) < 0)
		LOG_warn("PLAT_audioDeviceWatchUnregister: wake failed: %s\n", strerror(errno));
	pthread_join(watcher_thread, NULL);
	close(wake_pipe[0]);
	close(wake_pipe[1]);
	wake_pipe[0] = wake_pipe[1] = -1;

	if (file_watch_fd >= 0)
		inotify_rm_watch(inotify_fd, file_watch_fd);
	if (dir_watch_fd >= 0)
		inotify_rm_watch(inotify_fd, dir_watch_fd);
	if (inotify_fd >= 0)
		close(inotify_fd);

	inotify_fd = -1;
	dir_watch_fd = -1;
	file_watch_fd = -1;
	callback_fn = NULL;
}

#endif // !NX_DESKTOP
