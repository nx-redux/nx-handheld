#ifndef PIDFILE_H
#define PIDFILE_H

// Single-instance flock lockfiles and live-PID readers for small daemons
// (screenshot, screenrecorder, osdmusic, usblink, sync). Header-only, no SDL.

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/types.h>
#include <unistd.h>

// Open (creating if missing) and take a non-blocking exclusive flock on `path`.
// Returns the locked fd >= 0, or -1 if already locked or on open/flock error.
static inline int pidfile_lock(const char* path, mode_t mode) {
	if (!path || !path[0])
		return -1;
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, mode);
	if (fd < 0)
		return -1;
	if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

// Take a single-instance flock on `path`, truncate it, and write "<pid>\n".
// Caller holds the returned fd open for the lifetime of the daemon and calls
// pidfile_release() on exit. Returns fd >= 0, or -1 if already running/error.
static inline int pidfile_acquire(const char* path, mode_t mode) {
	int fd = pidfile_lock(path, mode);
	if (fd < 0)
		return -1;
	if (ftruncate(fd, 0) != 0) {
		close(fd);
		return -1;
	}
	char buf[32];
	int len = snprintf(buf, sizeof(buf), "%ld\n", (long)getpid());
	if (len > 0 && (size_t)len < sizeof(buf))
		(void)write(fd, buf, (size_t)len);
	return fd;
}

// Release a pidfile acquired via pidfile_lock or pidfile_acquire.
static inline void pidfile_release(int* fd, const char* path) {
	if (path && path[0])
		(void)unlink(path);
	if (fd && *fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

// Write "<pid>\n" to `path` (truncating) and close immediately (no flock held;
// used for readiness markers like osdmusic's widget_ready or usblink.pid).
static inline bool pidfile_write(const char* path, mode_t mode) {
	if (!path || !path[0])
		return false;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
	if (fd < 0)
		return false;
	char buf[32];
	int len = snprintf(buf, sizeof(buf), "%ld\n", (long)getpid());
	bool ok = len > 0 && (size_t)len < sizeof(buf) && write(fd, buf, (size_t)len) == len;
	if (close(fd) != 0)
		ok = false;
	return ok;
}

// Read a PID from `pid_path` and verify the process is alive (not self, and
// kill(pid, 0) == 0). When `match_name` is non-NULL, also requires
// <proc_root>/<pid>/comm == match_name OR <proc_root>/<pid>/cmdline containing
// match_name (rejects recycled PIDs). Returns pid > 0 if live, else 0.
static inline pid_t pidfile_read_live_in(const char* proc_root, const char* pid_path, const char* match_name) {
	if (!pid_path || !pid_path[0])
		return 0;
	FILE* f = fopen(pid_path, "r");
	if (!f)
		return 0;
	long pid_l = 0;
	int scanned = fscanf(f, "%ld", &pid_l);
	fclose(f);
	if (scanned != 1 || pid_l <= 0)
		return 0;
	pid_t pid = (pid_t)pid_l;
	if (pid == getpid())
		return 0;
	if (kill(pid, 0) != 0 && errno != EPERM)
		return 0;
	if (!match_name || !match_name[0])
		return pid;

	if (!proc_root || !proc_root[0])
		return 0;

	char ppath[256];
	snprintf(ppath, sizeof(ppath), "%s/%ld/comm", proc_root, pid_l);
	FILE* cf = fopen(ppath, "r");
	if (cf) {
		char comm[64] = {0};
		if (fgets(comm, sizeof(comm), cf)) {
			comm[strcspn(comm, "\r\n")] = '\0';
			if (strcmp(comm, match_name) == 0) {
				fclose(cf);
				return pid;
			}
		}
		fclose(cf);
	}

	snprintf(ppath, sizeof(ppath), "%s/%ld/cmdline", proc_root, pid_l);
	FILE* cl = fopen(ppath, "rb");
	if (cl) {
		char cmd[512];
		size_t n = fread(cmd, 1, sizeof(cmd) - 1, cl);
		fclose(cl);
		for (size_t i = 0; i < n; i++)
			if (cmd[i] == '\0')
				cmd[i] = ' ';
		cmd[n] = '\0';
		if (strstr(cmd, match_name) != NULL)
			return pid;
	}
	return 0;
}

static inline pid_t pidfile_read_live(const char* pid_path, const char* match_name) {
	return pidfile_read_live_in("/proc", pid_path, match_name);
}

#endif // PIDFILE_H
