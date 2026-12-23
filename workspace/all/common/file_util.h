#ifndef FILE_UTIL_H
#define FILE_UTIL_H

// Lightweight file, atomic-write, sysfs and free-space helpers with no SDL or
// platform dependencies, shared by small daemons (screenshot, screenrecorder,
// audiomon, usblink, libmsettings), pure modules (emu_shortcuts,
// emu_overlay_cfg, pico8native, png_palette) and utils.c (whose utils.h
// includes this). Header-only so callers need no extra source file and host
// tests stay dependency-free.

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 1024
#endif

// mkdir -p: create `path` and any missing parents with `mode` (errors, such as
// an existing directory, are ignored). Paths over 511 bytes are truncated.
static inline void mkdir_p_mode(const char* path, mode_t mode) {
	char tmp[512];
	snprintf(tmp, sizeof(tmp), "%s", path);
	if (!tmp[0])
		return;
	for (char* p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = '\0';
			mkdir(tmp, mode);
			*p = '/';
		}
	}
	mkdir(tmp, mode);
}

// Create the directory part of file path `path` (mkdir_p_mode on everything
// before its last '/'). No-op when `path` has no '/' or only a leading one.
static inline void mkdir_parent_mode(const char* path, mode_t mode) {
	char dir[512];
	snprintf(dir, sizeof(dir), "%s", path);
	char* slash = strrchr(dir, '/');
	if (slash && slash != dir) {
		*slash = '\0';
		mkdir_p_mode(dir, mode);
	}
}

// Read a whole file into a new NUL-terminated buffer (caller frees). NULL when
// the file can't be opened or sized, is larger than max_size bytes (a cap for
// files from the network or the user), or memory runs out. A short read keeps
// what was read; *out_len (optional) gets its length.
static inline char* allocFileCapped(const char* path, long max_size, long* out_len) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size < 0 || size > max_size) {
		fclose(f);
		return NULL;
	}
	char* buf = malloc((size_t)size + 1);
	if (!buf) {
		fclose(f);
		return NULL;
	}
	size_t got = fread(buf, 1, (size_t)size, f);
	fclose(f);
	buf[got] = '\0';
	if (out_len)
		*out_len = (long)got;
	return buf;
}

// ---- Atomic file writes -------------------------------------------------------

// Move `tmp` over `path`, with a .bak fallback for FAT/exFAT drivers that
// refuse rename() over an existing destination. Leaves the original intact on
// failure; callers remove `tmp` on false.
static inline bool file_rename_into_place(const char* tmp, const char* path) {
	if (!tmp || !path)
		return false;
	if (rename(tmp, path) == 0)
		return true;
	char bak[PATH_MAX + 8];
	int n = snprintf(bak, sizeof(bak), "%s.bak", path);
	if (n < 0 || n >= (int)sizeof(bak))
		return false;
	if (rename(path, bak) != 0)
		return false;
	if (rename(tmp, path) != 0) {
		(void)rename(bak, path);
		return false;
	}
	(void)remove(bak);
	return true;
}

// Open sibling "<path>.tmp" for streaming writes; writes the temp path into
// tmp_out (needs PATH_MAX + 8 bytes). Returns NULL if path is NULL or would
// truncate tmp_out, or if fopen fails.
static inline FILE* file_atomic_open(const char* path, char* tmp_out, size_t tmp_size) {
	if (!path || !tmp_out || tmp_size == 0)
		return NULL;
	int n = snprintf(tmp_out, tmp_size, "%s.tmp", path);
	if (n < 0 || (size_t)n >= tmp_size) {
		tmp_out[0] = '\0';
		return NULL;
	}
	return fopen(tmp_out, "wb");
}

// Flush, fsync, close `f` (always), and rename `tmp` into `path` iff write_ok
// and every flush/fsync/close succeeded. Removes `tmp` on any failure.
static inline bool file_atomic_finish(FILE* f, const char* tmp, const char* path, bool write_ok) {
	bool ok = f && write_ok && !ferror(f) && fflush(f) == 0 && fsync(fileno(f)) == 0;
	if (f && fclose(f) != 0)
		ok = false;
	if (ok)
		ok = file_rename_into_place(tmp, path);
	if (!ok && tmp && tmp[0])
		(void)remove(tmp);
	return ok;
}

// Atomically write `len` bytes of `data` to `path` (<path>.tmp + fsync + rename).
static inline bool file_write_atomic(const char* path, const void* data, size_t len) {
	if (!path || (!data && len > 0))
		return false;
	char tmp[PATH_MAX + 8];
	FILE* f = file_atomic_open(path, tmp, sizeof(tmp));
	if (!f)
		return false;
	bool wrote = len == 0 || fwrite(data, 1, len, f) == len;
	return file_atomic_finish(f, tmp, path, wrote);
}

// Same as file_write_atomic, but returns true without rewriting (preserving
// mtime and saving SD writes) when `path` already holds the exact `len` bytes.
// When out_changed is non-NULL, sets *out_changed to whether a write occurred.
static inline bool file_write_atomic_if_changed(const char* path, const void* data, size_t len, bool* out_changed) {
	if (out_changed)
		*out_changed = false;
	if (!path || (!data && len > 0))
		return false;
	FILE* existing = fopen(path, "rb");
	if (existing) {
		bool same = false;
		if (fseek(existing, 0, SEEK_END) == 0) {
			long sz = ftell(existing);
			if (sz == (long)len && fseek(existing, 0, SEEK_SET) == 0) {
				if (len == 0) {
					same = true;
				} else {
					char* cur = malloc(len);
					if (cur) {
						if (fread(cur, 1, len, existing) == len && memcmp(cur, data, len) == 0)
							same = true;
						free(cur);
					}
				}
			}
		}
		fclose(existing);
		if (same)
			return true;
	}
	bool ok = file_write_atomic(path, data, len);
	if (ok && out_changed)
		*out_changed = true;
	return ok;
}

// ---- Sysfs / small-attribute raw POSIX I/O ------------------------------------
// Raw open/read/write/close with O_CLOEXEC and NO O_CREAT|O_TRUNC on write
// (kernel sysfs and configfs nodes reject O_CREAT/O_TRUNC). sysfs_write_bytes,
// sysfs_write_str, sysfs_read_str and sysfs_read_line are async-signal-safe.

static inline bool sysfs_write_bytes(const char* path, const void* buf, size_t len) {
	if (!path || (!buf && len > 0))
		return false;
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return false;
	ssize_t n = write(fd, buf, len);
	int rc = close(fd);
	return n == (ssize_t)len && rc == 0;
}

static inline bool sysfs_write_str(const char* path, const char* s) {
	if (!s)
		return false;
	return sysfs_write_bytes(path, s, strlen(s));
}

static inline bool sysfs_write_int(const char* path, int value) {
	char buf[16];
	int n = snprintf(buf, sizeof(buf), "%d", value);
	return n > 0 && (size_t)n < sizeof(buf) && sysfs_write_bytes(path, buf, (size_t)n);
}

static inline ssize_t sysfs_read_str(const char* path, char* buf, size_t size) {
	if (!path || !buf || size == 0)
		return -1;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	ssize_t n = read(fd, buf, size - 1);
	close(fd);
	if (n < 0)
		return -1;
	buf[n] = '\0';
	return n;
}

static inline ssize_t sysfs_read_line(const char* path, char* buf, size_t size) {
	ssize_t n = sysfs_read_str(path, buf, size);
	if (n < 0)
		return -1;
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ' || buf[n - 1] == '\t'))
		buf[--n] = '\0';
	return n;
}

static inline bool sysfs_read_long(const char* path, int base, long* out) {
	char buf[64];
	if (!out || sysfs_read_str(path, buf, sizeof(buf)) <= 0)
		return false;
	char* end = NULL;
	errno = 0;
	long v = strtol(buf, &end, base);
	if (end == buf || errno == ERANGE)
		return false;
	*out = v;
	return true;
}

static inline int sysfs_read_int_or(const char* path, int fallback) {
	long v = 0;
	return sysfs_read_long(path, 0, &v) ? (int)v : fallback;
}

// Persistent-fd sysfs reader for polling loops (audiomon 20 Hz speaker guard):
// opens *fd_slot once with O_RDONLY|O_CLOEXEC and preads from offset 0. Closes
// and resets *fd_slot to -1 on read error/EOF so the next tick reopens.
static inline ssize_t sysfs_pread_cached(int* fd_slot, const char* path, char* buf, size_t size) {
	if (!fd_slot || !path || !buf || size == 0)
		return -1;
	if (*fd_slot < 0) {
		*fd_slot = open(path, O_RDONLY | O_CLOEXEC);
		if (*fd_slot < 0)
			return -1;
	}
	ssize_t n = pread(*fd_slot, buf, size - 1, 0);
	if (n <= 0) {
		close(*fd_slot);
		*fd_slot = -1;
		return -1;
	}
	buf[n] = '\0';
	return n;
}

// ---- Filesystem free space ----------------------------------------------------

static inline bool fs_avail_bytes(const char* path, uint64_t* out_bytes) {
	if (!path || !out_bytes)
		return false;
	struct statvfs sv;
	if (statvfs(path, &sv) != 0)
		return false;
	*out_bytes = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
	return true;
}

#endif // FILE_UTIL_H
