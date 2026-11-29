// Desktop build: per-instance path redirection, built as libnxdesktop_paths.dylib and
// injected into nextui with DYLD_INSERT_LIBRARIES (see nxdesktop_paths.h for the
// mapping). Several nextui instances can then run side by side, each confined to its
// own instance dir: nextui's literal /tmp state files (/tmp/next, /tmp/last.txt, ...)
// go to <root>/tmp and SDCARD_PATH (/tmp/nxdesktop/SDCARD), and the device's own
// /mnt/SDCARD that some tools hardcode, to <root>/SDCARD.
//
// The libc path calls are replaced through the __DATA,__interpose section (dyld's
// DYLD_INTERPOSE): calls to them from nextui and the Homebrew dylibs (SDL_image,
// SDL_ttf, ...) come here. System dylibs in the dyld shared cache (eg. the system
// sqlite nextui links) do not reliably go through interposers, hence the sqlite3_open
// wrappers at the bottom. Calls made from inside this image are not interposed, so the
// wrappers call the real functions directly. A libc function calling another one in a different
// system dylib (eg. libsystem_c's fopen -> libsystem_kernel's open) comes back through
// a wrapper with the already-mapped path; mapping is idempotent (a path under <root> is
// never rewritten again), so that is harmless. Calls inside one system dylib are not
// interposed, hence wrappers for opendir/__opendir2/scandir/remove/... themselves.
//
// NXDESKTOP_ROOT is read once, by the constructor; unset (or empty/relative/too long)
// leaves every call unchanged. Each wrapper maps into a PATH_MAX buffer on its own
// stack (thread-safe and reentrant, nothing shared), and a thread-local depth stops
// libc's nested calls from mapping again (see REAL). errno is preserved: the mapper is
// pure string work and the real function's errno is what the caller gets. A path whose
// mapped form would not fit in PATH_MAX fails with ENAMETOOLONG (never falls back to
// the real /tmp).
//
// Built with -DNXDP_MAP_ONLY (tests/test_paths.c, and desktop_shell.c, which #includes
// it under its own symbol names to map curl's path arguments) it is just the pure mapper.
#include "nxdesktop_paths.h"

#include <string.h>

static bool under(const char* p, const char* prefix, size_t n) {
	return strncmp(p, prefix, n) == 0 && (p[n] == '\0' || p[n] == '/');
}

// root with "/private" dropped in front of "/tmp" and trailing '/' trimmed; 0 if unusable
static size_t rootSpan(const char** root) {
	const char* r = *root;
	if (!r || r[0] != '/')
		return 0;
	if (under(r, "/private/tmp", 12))
		r += 8;
	size_t n = strlen(r);
	while (n > 0 && r[n - 1] == '/')
		n--;
	*root = r;
	return n;
}

// 1 mapped into out, 0 left alone, -1 would be mapped but does not fit in outsz
static int mapStatus(const char* root, const char* in, char* out, size_t outsz) {
	if (!in || !out || outsz == 0)
		return 0;
	size_t rlen = rootSpan(&root);
	if (rlen == 0)
		return 0;

	const char* p = under(in, "/private/tmp", 12) ? in + 8 : in;
	if (under(p, root, rlen))
		return 0; // already the instance's: never mapped twice

	const char* to;
	const char* rest;
	if (under(p, "/tmp/nxdesktop/SDCARD", 21)) {
		to = "/SDCARD";
		rest = p + 21;
	} else if (under(in, "/mnt/SDCARD", 11)) {
		// the device's mount point, hardcoded by some tools (settings_updater.c)
		to = "/SDCARD";
		rest = in + 11;
	} else if (under(p, "/tmp", 4)) {
		to = "/tmp";
		rest = p + 4;
	} else {
		return 0;
	}

	size_t tlen = strlen(to), xlen = strlen(rest);
	if (rlen + tlen + xlen + 1 > outsz)
		return -1;
	memcpy(out, root, rlen);
	memcpy(out + rlen, to, tlen);
	memcpy(out + rlen + tlen, rest, xlen + 1);
	return 1;
}

bool nxdp_map(const char* root, const char* in, char* out, size_t outsz) {
	return mapStatus(root, in, out, outsz) == 1;
}

bool nxdp_unmap(const char* root, const char* in, char* out, size_t outsz) {
	if (!in || !out || outsz == 0)
		return false;
	size_t rlen = rootSpan(&root);
	if (rlen == 0)
		return false;
	const char* p = under(in, "/private/tmp", 12) ? in + 8 : in;
	if (!under(p, root, rlen))
		return false;

	const char* to;
	const char* rest = p + rlen;
	if (under(rest, "/SDCARD", 7)) {
		to = "/tmp/nxdesktop/SDCARD";
		rest += 7;
	} else if (under(rest, "/tmp", 4)) {
		to = "/tmp";
		rest += 4;
	} else {
		return false;
	}

	size_t tlen = strlen(to), xlen = strlen(rest);
	if (tlen + xlen + 1 > outsz)
		return false;
	memcpy(out, to, tlen);
	memcpy(out + tlen, rest, xlen + 1);
	return true;
}

#ifndef NXDP_MAP_ONLY

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sqlite3.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/attr.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <utime.h>

// <root>, canonical (rootSpan); empty = pass everything through. Written only by the
// constructor, before main() and any thread of nextui's.
static char g_root[PATH_MAX];

__attribute__((constructor)) static void nxdp_init(void) {
	const char* r = getenv("NXDESKTOP_ROOT");
	size_t n = rootSpan(&r);
	// leave room for "/SDCARD/..." or "/tmp/..." behind it
	if (n == 0 || n >= sizeof(g_root) / 2)
		return;
	memcpy(g_root, r, n);
	g_root[n] = '\0';
}

// >0 while this thread is inside a real function called by a wrapper: the path was
// mapped once at the outermost call, and what libc does from there (realpath's lstat
// of each prefix "/tmp", "/tmp/nxdesktop", ...; opendir's open) must see the real
// file system, not be mapped again. Not touched with no root (plain pass-through, also
// for calls that come in before the constructor ran).
static _Thread_local int t_inside;
#define REAL(call)                          \
	({                                      \
		const bool on_ = g_root[0] != '\0'; \
		if (on_)                            \
			t_inside++;                     \
		__typeof__(call) real_r_ = (call);  \
		if (on_)                            \
			t_inside--;                     \
		real_r_;                            \
	})

// the path to hand the real function: the mapped copy in buf, or path itself; NULL
// (errno ENAMETOOLONG) when its mapped form would not fit in PATH_MAX: the original
// path would name the real /tmp, so the call fails instead
static const char* mapPath(const char* path, char* buf) {
	if (!g_root[0] || !path || t_inside)
		return path;
	int e = errno;
	int r = mapStatus(g_root, path, buf, PATH_MAX);
	if (r < 0) {
		errno = ENAMETOOLONG;
		return NULL;
	}
	errno = e;
	return r ? buf : path;
}
// var = path as the real function gets it; returns fail from the wrapper when the
// mapped path is too long (errno is then ENAMETOOLONG)
#define MAPPED(var, path, fail)                 \
	char var##_buf[PATH_MAX];                   \
	const char* var = mapPath(path, var##_buf); \
	if (!var && (path))                         \
	return fail

#define DYLD_INTERPOSE(replacement, replacee)                                    \
	__attribute__((used)) static const struct {                                  \
		const void* r;                                                           \
		const void* e;                                                           \
	} interpose_##replacement __attribute__((section("__DATA,__interpose"))) = { \
		(const void*)(unsigned long)&replacement, (const void*)(unsigned long)&replacee};

// the variants libSystem exports beside the plain names (arm64: stat/lstat/fstatat/
// statfs have no $INODE64 forms); bound by symbol name so the headers' defaults don't
// matter
extern int real_open_nocancel(const char*, int, ...) __asm("_open$NOCANCEL");
extern int real_openat_nocancel(int, const char*, int, ...) __asm("_openat$NOCANCEL");
extern int real_creat_nocancel(const char*, mode_t) __asm("_creat$NOCANCEL");
extern FILE* real_fopen_plain(const char*, const char*) __asm("_fopen");
extern FILE* real_fopen_extsn(const char*, const char*) __asm("_fopen$DARWIN_EXTSN");
extern char* real_realpath_plain(const char*, char*) __asm("_realpath");
extern char* real_realpath_extsn(const char*, char*) __asm("_realpath$DARWIN_EXTSN");
extern DIR* __opendir2(const char*, int);

static mode_t vaMode(int flags, va_list ap) {
	return (flags & O_CREAT) ? (mode_t)va_arg(ap, int) : 0;
}

// --- open / fopen ---
static int nxdp_open(const char* path, int flags, ...) {
	va_list ap;
	va_start(ap, flags);
	mode_t mode = vaMode(flags, ap);
	va_end(ap);
	MAPPED(p, path, -1);
	return REAL(open(p, flags, mode));
}
DYLD_INTERPOSE(nxdp_open, open)

static int nxdp_open_nocancel(const char* path, int flags, ...) {
	va_list ap;
	va_start(ap, flags);
	mode_t mode = vaMode(flags, ap);
	va_end(ap);
	MAPPED(p, path, -1);
	return REAL(real_open_nocancel(p, flags, mode));
}
DYLD_INTERPOSE(nxdp_open_nocancel, real_open_nocancel)

static int nxdp_openat(int fd, const char* path, int flags, ...) {
	va_list ap;
	va_start(ap, flags);
	mode_t mode = vaMode(flags, ap);
	va_end(ap);
	MAPPED(p, path, -1);
	return REAL(openat(fd, p, flags, mode));
}
DYLD_INTERPOSE(nxdp_openat, openat)

static int nxdp_openat_nocancel(int fd, const char* path, int flags, ...) {
	va_list ap;
	va_start(ap, flags);
	mode_t mode = vaMode(flags, ap);
	va_end(ap);
	MAPPED(p, path, -1);
	return REAL(real_openat_nocancel(fd, p, flags, mode));
}
DYLD_INTERPOSE(nxdp_openat_nocancel, real_openat_nocancel)

static int nxdp_creat(const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(creat(p, mode));
}
DYLD_INTERPOSE(nxdp_creat, creat)

static int nxdp_creat_nocancel(const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(real_creat_nocancel(p, mode));
}
DYLD_INTERPOSE(nxdp_creat_nocancel, real_creat_nocancel)

static FILE* nxdp_fopen_plain(const char* path, const char* mode) {
	MAPPED(p, path, NULL);
	return REAL(real_fopen_plain(p, mode));
}
DYLD_INTERPOSE(nxdp_fopen_plain, real_fopen_plain)

static FILE* nxdp_fopen_extsn(const char* path, const char* mode) {
	MAPPED(p, path, NULL);
	return REAL(real_fopen_extsn(p, mode));
}
DYLD_INTERPOSE(nxdp_fopen_extsn, real_fopen_extsn)

static FILE* nxdp_freopen(const char* path, const char* mode, FILE* f) {
	MAPPED(p, path, NULL); // NULL (reopen with a new mode) stays NULL
	return REAL(freopen(p, mode, f));
}
DYLD_INTERPOSE(nxdp_freopen, freopen)

// --- stat family ---
static int nxdp_stat(const char* path, struct stat* st) {
	MAPPED(p, path, -1);
	return REAL(stat(p, st));
}
DYLD_INTERPOSE(nxdp_stat, stat)

static int nxdp_lstat(const char* path, struct stat* st) {
	MAPPED(p, path, -1);
	return REAL(lstat(p, st));
}
DYLD_INTERPOSE(nxdp_lstat, lstat)

static int nxdp_fstatat(int fd, const char* path, struct stat* st, int flags) {
	MAPPED(p, path, -1);
	return REAL(fstatat(fd, p, st, flags));
}
DYLD_INTERPOSE(nxdp_fstatat, fstatat)

static int nxdp_statfs(const char* path, struct statfs* st) {
	MAPPED(p, path, -1);
	return REAL(statfs(p, st));
}
DYLD_INTERPOSE(nxdp_statfs, statfs)

static int nxdp_access(const char* path, int mode) {
	MAPPED(p, path, -1);
	return REAL(access(p, mode));
}
DYLD_INTERPOSE(nxdp_access, access)

static int nxdp_faccessat(int fd, const char* path, int mode, int flags) {
	MAPPED(p, path, -1);
	return REAL(faccessat(fd, p, mode, flags));
}
DYLD_INTERPOSE(nxdp_faccessat, faccessat)

static long nxdp_pathconf(const char* path, int name) {
	MAPPED(p, path, -1);
	return REAL(pathconf(p, name));
}
DYLD_INTERPOSE(nxdp_pathconf, pathconf)

static int nxdp_getattrlist(const char* path, void* list, void* buf, size_t size, unsigned int opts) {
	MAPPED(p, path, -1);
	return REAL(getattrlist(p, list, buf, size, opts));
}
DYLD_INTERPOSE(nxdp_getattrlist, getattrlist)

static int nxdp_setattrlist(const char* path, void* list, void* buf, size_t size, unsigned int opts) {
	MAPPED(p, path, -1);
	return REAL(setattrlist(p, list, buf, size, opts));
}
DYLD_INTERPOSE(nxdp_setattrlist, setattrlist)

// --- create / remove / rename ---
static int nxdp_mkdir(const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(mkdir(p, mode));
}
DYLD_INTERPOSE(nxdp_mkdir, mkdir)

static int nxdp_mkdirat(int fd, const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(mkdirat(fd, p, mode));
}
DYLD_INTERPOSE(nxdp_mkdirat, mkdirat)

static int nxdp_rmdir(const char* path) {
	MAPPED(p, path, -1);
	return REAL(rmdir(p));
}
DYLD_INTERPOSE(nxdp_rmdir, rmdir)

static int nxdp_unlink(const char* path) {
	MAPPED(p, path, -1);
	return REAL(unlink(p));
}
DYLD_INTERPOSE(nxdp_unlink, unlink)

static int nxdp_unlinkat(int fd, const char* path, int flags) {
	MAPPED(p, path, -1);
	return REAL(unlinkat(fd, p, flags));
}
DYLD_INTERPOSE(nxdp_unlinkat, unlinkat)

static int nxdp_remove(const char* path) {
	MAPPED(p, path, -1);
	return REAL(remove(p));
}
DYLD_INTERPOSE(nxdp_remove, remove)

static int nxdp_rename(const char* from, const char* to) {
	MAPPED(f, from, -1);
	MAPPED(t, to, -1);
	return REAL(rename(f, t));
}
DYLD_INTERPOSE(nxdp_rename, rename)

static int nxdp_renameat(int ffd, const char* from, int tfd, const char* to) {
	MAPPED(f, from, -1);
	MAPPED(t, to, -1);
	return REAL(renameat(ffd, f, tfd, t));
}
DYLD_INTERPOSE(nxdp_renameat, renameat)

static int nxdp_renamex_np(const char* from, const char* to, unsigned int flags) {
	MAPPED(f, from, -1);
	MAPPED(t, to, -1);
	return REAL(renamex_np(f, t, flags));
}
DYLD_INTERPOSE(nxdp_renamex_np, renamex_np)

static int nxdp_renameatx_np(int ffd, const char* from, int tfd, const char* to, unsigned int flags) {
	MAPPED(f, from, -1);
	MAPPED(t, to, -1);
	return REAL(renameatx_np(ffd, f, tfd, t, flags));
}
DYLD_INTERPOSE(nxdp_renameatx_np, renameatx_np)

static int nxdp_mkfifo(const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(mkfifo(p, mode));
}
DYLD_INTERPOSE(nxdp_mkfifo, mkfifo)

static int nxdp_mkfifoat(int fd, const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(mkfifoat(fd, p, mode));
}
DYLD_INTERPOSE(nxdp_mkfifoat, mkfifoat)

static int nxdp_mknod(const char* path, mode_t mode, dev_t dev) {
	MAPPED(p, path, -1);
	return REAL(mknod(p, mode, dev));
}
DYLD_INTERPOSE(nxdp_mknod, mknod)

static int nxdp_truncate(const char* path, off_t len) {
	MAPPED(p, path, -1);
	return REAL(truncate(p, len));
}
DYLD_INTERPOSE(nxdp_truncate, truncate)

// --- links ---
// A symlink's stored target is mapped too (the kernel resolves it, so "/tmp/x" must
// already name the instance's file); readlink maps it back, so nextui reads what it wrote.
static int nxdp_symlink(const char* target, const char* path) {
	MAPPED(t, target, -1);
	MAPPED(p, path, -1);
	return REAL(symlink(t, p));
}
DYLD_INTERPOSE(nxdp_symlink, symlink)

static int nxdp_symlinkat(const char* target, int fd, const char* path) {
	MAPPED(t, target, -1);
	MAPPED(p, path, -1);
	return REAL(symlinkat(t, fd, p));
}
DYLD_INTERPOSE(nxdp_symlinkat, symlinkat)

// A link read for nextui itself (outermost call) has a target under <root> mapped back.
// Nested in libc (realpath, sqlite's path walk...) or with no root, it is the real
// readlink: those callers resolve the target against the real file system.
static bool unmapsLinks(void) {
	return g_root[0] && !t_inside;
}

// got[0..n) is what the real readlink returned
static ssize_t unmapLink(ssize_t n, char* got, char* buf, size_t size) {
	char back[PATH_MAX];
	got[n] = '\0';
	const char* src = nxdp_unmap(g_root, got, back, sizeof(back)) ? back : got;
	size_t len = strlen(src);
	if (len > size)
		len = size; // readlink truncates silently
	memcpy(buf, src, len);
	return (ssize_t)len;
}

static ssize_t nxdp_readlink(const char* path, char* buf, size_t size) {
	MAPPED(p, path, -1);
	if (!unmapsLinks())
		return REAL(readlink(p, buf, size));
	char got[PATH_MAX];
	ssize_t n = REAL(readlink(p, got, sizeof(got) - 1));
	return n < 0 ? n : unmapLink(n, got, buf, size); // (no errno change on success)
}
DYLD_INTERPOSE(nxdp_readlink, readlink)

static ssize_t nxdp_readlinkat(int fd, const char* path, char* buf, size_t size) {
	MAPPED(p, path, -1);
	if (!unmapsLinks())
		return REAL(readlinkat(fd, p, buf, size));
	char got[PATH_MAX];
	ssize_t n = REAL(readlinkat(fd, p, got, sizeof(got) - 1));
	return n < 0 ? n : unmapLink(n, got, buf, size);
}
DYLD_INTERPOSE(nxdp_readlinkat, readlinkat)

static int nxdp_link(const char* from, const char* to) {
	MAPPED(f, from, -1);
	MAPPED(t, to, -1);
	return REAL(link(f, t));
}
DYLD_INTERPOSE(nxdp_link, link)

static int nxdp_linkat(int ffd, const char* from, int tfd, const char* to, int flags) {
	MAPPED(f, from, -1);
	MAPPED(t, to, -1);
	return REAL(linkat(ffd, f, tfd, t, flags));
}
DYLD_INTERPOSE(nxdp_linkat, linkat)

// realpath's result is the real, resolved path (eg. /private/tmp/nxdesktop/<id>/tmp/x)
static char* nxdp_realpath_plain(const char* path, char* resolved) {
	MAPPED(p, path, NULL);
	return REAL(real_realpath_plain(p, resolved));
}
DYLD_INTERPOSE(nxdp_realpath_plain, real_realpath_plain)

static char* nxdp_realpath_extsn(const char* path, char* resolved) {
	MAPPED(p, path, NULL);
	return REAL(real_realpath_extsn(p, resolved));
}
DYLD_INTERPOSE(nxdp_realpath_extsn, real_realpath_extsn)

// --- permissions / owners / times ---
static int nxdp_chmod(const char* path, mode_t mode) {
	MAPPED(p, path, -1);
	return REAL(chmod(p, mode));
}
DYLD_INTERPOSE(nxdp_chmod, chmod)

static int nxdp_fchmodat(int fd, const char* path, mode_t mode, int flags) {
	MAPPED(p, path, -1);
	return REAL(fchmodat(fd, p, mode, flags));
}
DYLD_INTERPOSE(nxdp_fchmodat, fchmodat)

static int nxdp_chown(const char* path, uid_t u, gid_t g) {
	MAPPED(p, path, -1);
	return REAL(chown(p, u, g));
}
DYLD_INTERPOSE(nxdp_chown, chown)

static int nxdp_lchown(const char* path, uid_t u, gid_t g) {
	MAPPED(p, path, -1);
	return REAL(lchown(p, u, g));
}
DYLD_INTERPOSE(nxdp_lchown, lchown)

static int nxdp_fchownat(int fd, const char* path, uid_t u, gid_t g, int flags) {
	MAPPED(p, path, -1);
	return REAL(fchownat(fd, p, u, g, flags));
}
DYLD_INTERPOSE(nxdp_fchownat, fchownat)

static int nxdp_utimes(const char* path, const struct timeval t[2]) {
	MAPPED(p, path, -1);
	return REAL(utimes(p, t));
}
DYLD_INTERPOSE(nxdp_utimes, utimes)

static int nxdp_lutimes(const char* path, const struct timeval t[2]) {
	MAPPED(p, path, -1);
	return REAL(lutimes(p, t));
}
DYLD_INTERPOSE(nxdp_lutimes, lutimes)

static int nxdp_utime(const char* path, const struct utimbuf* t) {
	MAPPED(p, path, -1);
	return REAL(utime(p, t));
}
DYLD_INTERPOSE(nxdp_utime, utime)

static int nxdp_utimensat(int fd, const char* path, const struct timespec t[2], int flags) {
	MAPPED(p, path, -1);
	return REAL(utimensat(fd, p, t, flags));
}
DYLD_INTERPOSE(nxdp_utimensat, utimensat)

// --- directories ---
static DIR* nxdp_opendir(const char* path) {
	MAPPED(p, path, NULL);
	return REAL(opendir(p));
}
DYLD_INTERPOSE(nxdp_opendir, opendir)

static DIR* nxdp_opendir2(const char* path, int flags) {
	MAPPED(p, path, NULL);
	return REAL(__opendir2(p, flags));
}
DYLD_INTERPOSE(nxdp_opendir2, __opendir2)

static int nxdp_scandir(const char* path, struct dirent*** list, int (*sel)(const struct dirent*),
						int (*cmp)(const struct dirent**, const struct dirent**)) {
	MAPPED(p, path, -1);
	// not REAL(): the select/compare callbacks are nextui's code, their path calls must
	// still be mapped (scandir's own opendir is inside libsystem_c, not interposed)
	return scandir(p, list, sel, cmp);
}
DYLD_INTERPOSE(nxdp_scandir, scandir)

static int nxdp_chdir(const char* path) {
	MAPPED(p, path, -1);
	return REAL(chdir(p));
}
DYLD_INTERPOSE(nxdp_chdir, chdir)

// --- temp files: the template is mapped, then the random part copied back, so the
// caller's template names the created file in its own (unmapped) terms ---
static void copyXs(char* tmpl, const char* mapped, int suffixlen) {
	size_t tl = strlen(tmpl), ml = strlen(mapped);
	if (suffixlen < 0 || (size_t)suffixlen > tl || (size_t)suffixlen > ml)
		return;
	size_t te = tl - (size_t)suffixlen, me = ml - (size_t)suffixlen;
	while (te > 0 && me > 0 && tmpl[te - 1] == 'X') {
		tmpl[te - 1] = mapped[me - 1];
		te--, me--;
	}
}
#define TEMP_WRAP(call, suffixlen)             \
	char buf[PATH_MAX];                        \
	const char* m = mapPath(tmpl, buf);        \
	if (!m)                                    \
		return -1;                             \
	if (m == tmpl)                             \
		return REAL(call(tmpl));               \
	__typeof__(call(buf)) r = REAL(call(buf)); \
	int keep = errno;                          \
	copyXs(tmpl, buf, suffixlen);              \
	errno = keep;                              \
	return r

#define CALL_MKSTEMP(t) mkstemp(t)
static int nxdp_mkstemp(char* tmpl) {
	TEMP_WRAP(CALL_MKSTEMP, 0);
}
DYLD_INTERPOSE(nxdp_mkstemp, mkstemp)

static int nxdp_mkstemps(char* tmpl, int suffixlen) {
#define CALL_MKSTEMPS(t) mkstemps(t, suffixlen)
	TEMP_WRAP(CALL_MKSTEMPS, suffixlen);
}
DYLD_INTERPOSE(nxdp_mkstemps, mkstemps)

static int nxdp_mkostemp(char* tmpl, int flags) {
#define CALL_MKOSTEMP(t) mkostemp(t, flags)
	TEMP_WRAP(CALL_MKOSTEMP, 0);
}
DYLD_INTERPOSE(nxdp_mkostemp, mkostemp)

static int nxdp_mkostemps(char* tmpl, int suffixlen, int flags) {
#define CALL_MKOSTEMPS(t) mkostemps(t, suffixlen, flags)
	TEMP_WRAP(CALL_MKOSTEMPS, suffixlen);
}
DYLD_INTERPOSE(nxdp_mkostemps, mkostemps)

// mkdtemp returns its argument: hand back the caller's template, not the stack buffer
static char* nxdp_mkdtemp(char* tmpl) {
	char buf[PATH_MAX];
	const char* m = mapPath(tmpl, buf);
	if (!m)
		return NULL;
	if (m == tmpl)
		return REAL(mkdtemp(tmpl));
	char* r = REAL(mkdtemp(buf));
	int keep = errno;
	copyXs(tmpl, buf, 0);
	errno = keep;
	return r ? tmpl : NULL;
}
DYLD_INTERPOSE(nxdp_mkdtemp, mkdtemp)

// --- sqlite ---
// nextui links the system /usr/lib/libsqlite3.dylib, which lives in the dyld shared
// cache: its own libc calls are not (reliably) interposed. So the database name is
// mapped where nextui hands it over; sqlite then only ever sees the instance's real path
// (and its -journal/-wal next to it). REAL() also keeps its open-time path walk (lstat
// of each prefix) unmapped, should any of those calls reach the wrappers.
static int nxdp_sqlite3_open(const char* name, sqlite3** db) {
	if (db)
		*db = NULL;
	MAPPED(p, name, SQLITE_CANTOPEN);
	return REAL(sqlite3_open(p, db));
}
DYLD_INTERPOSE(nxdp_sqlite3_open, sqlite3_open)

static int nxdp_sqlite3_open_v2(const char* name, sqlite3** db, int flags, const char* vfs) {
	// a "file:" URI or ":memory:" does not start with '/', so it is left alone
	if (db)
		*db = NULL;
	MAPPED(p, name, SQLITE_CANTOPEN);
	return REAL(sqlite3_open_v2(p, db, flags, vfs));
}
DYLD_INTERPOSE(nxdp_sqlite3_open_v2, sqlite3_open_v2)

#endif // NXDP_MAP_ONLY
