#!/bin/bash
# make -C workspace/desktop test
# libnxdesktop_paths.dylib injected end to end: a small helper (built here) makes libc
# path calls on /tmp/... and /tmp/nxdesktop/SDCARD/...; run with two roots A and B, each
# run's files land only under its own root, opendir lists its own SD folder, the real
# /tmp is untouched. Without NXDESKTOP_ROOT the dylib changes nothing.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
DESKTOP=$(cd "$HERE/.." && pwd)
DYLIB="$DESKTOP/build/libnxdesktop_paths.dylib"

FAILS=0
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "ok: $*"; }
check() { # check <desc> <command...>
	local desc=$1; shift
	if "$@"; then ok "$desc"; else fail "$desc"; fi
}

[ -f "$DYLIB" ] || { echo "FAIL: $DYLIB missing (make -C workspace/desktop paths)"; exit 1; }

P="nxdpt$$" # unique name prefix for the helper's /tmp files
A="/tmp/nxdesktop/$P-A"
B="/tmp/nxdesktop/$P-B"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/test_paths_inject.XXXXXX")
cleanup() { rm -rf "$A" "$B" "$WORK" /tmp/"$P".* /private/tmp/"$P".*; }
trap cleanup EXIT

# the helper: every interposed call it can reach, on absolute /tmp paths
# sqlite: the same system /usr/lib/libsqlite3.dylib nextui links (shared cache)
SQLITE_CFLAGS=
SQLITE_LIBS=-lsqlite3
cat > "$WORK/helper.c" <<'CEOF'
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static char pfx[256];
static const char* T(const char* name) { // "/tmp/<prefix>.<name>", rotating
	static char b[8][PATH_MAX];
	static int i;
	char* o = b[i++ & 7];
	snprintf(o, PATH_MAX, "/tmp/%s.%s", pfx, name);
	return o;
}
static int bad;
#define CHK(x) do { if (!(x)) { printf("call failed: %s (errno %d)\n", #x, errno); bad = 1; } } while (0)
static void touchf(const char* p) { FILE* f = fopen(p, "w"); CHK(f); if (f) fclose(f); }
// scandir select callback: nextui's own code, so its path calls are mapped too
static int sel_calls;
static int scanSel(const struct dirent* e) {
	if (sel_calls++ == 0) {
		FILE* f = fopen(T("fromsel"), "w");
		if (f) fclose(f);
	}
	return e->d_name[0] != '.';
}

int main(int argc, char** argv) {
	if (argc < 4) return 2;
	snprintf(pfx, sizeof(pfx), "%s", argv[1]);
	const char* mark = argv[2];
	const char* next = argv[3]; // "/tmp/next" (or a unique name when nothing is injected)
	if (strcmp(next, "probe") == 0) { // only "/tmp/<prefix>.probe"
		touchf(T("probe"));
		return bad;
	}
	struct stat st;

	// the brief's calls
	FILE* f = fopen(next, "w");
	CHK(f);
	if (f) { fputs(mark, f); fclose(f); }
	CHK(mkdir(T("x"), 0755) == 0);
	CHK(stat(next, &st) == 0);
	printf("stat %lld\n", (long long)st.st_size);
	DIR* d = opendir("/tmp/nxdesktop/SDCARD");
	CHK(d);
	if (d) {
		struct dirent* e;
		while ((e = readdir(d)))
			if (e->d_name[0] != '.') printf("dir %s\n", e->d_name);
		closedir(d);
	}
	// the device's /mnt/SDCARD is this root's SD folder as well
	char mp[PATH_MAX];
	snprintf(mp, sizeof(mp), "/mnt/SDCARD/%s.mnt", pfx);
	touchf(mp);
	d = opendir("/mnt/SDCARD");
	CHK(d);
	if (d) {
		struct dirent* e;
		while ((e = readdir(d)))
			if (e->d_name[0] != '.') printf("mnt %s\n", e->d_name);
		closedir(d);
	}
	touchf(T("gone"));
	CHK(rename(T("gone"), T("renamed")) == 0);
	touchf(T("del"));
	CHK(unlink(T("del")) == 0);

	// the rest of the interposed set
	int fd = open(T("open"), O_CREAT | O_WRONLY, 0644);
	CHK(fd >= 0); if (fd >= 0) close(fd);
	fd = openat(AT_FDCWD, T("openat"), O_CREAT | O_WRONLY, 0644);
	CHK(fd >= 0); if (fd >= 0) close(fd);
	fd = creat(T("creat"), 0644);
	CHK(fd >= 0); if (fd >= 0) close(fd);
	f = freopen(T("freopen"), "w", fopen("/dev/null", "w"));
	CHK(f); if (f) fclose(f);
	CHK(access(T("open"), F_OK) == 0);
	CHK(faccessat(AT_FDCWD, T("open"), F_OK, 0) == 0);
	CHK(lstat(T("open"), &st) == 0);
	CHK(fstatat(AT_FDCWD, T("open"), &st, 0) == 0);
	CHK(truncate(T("open"), 5) == 0);
	CHK(stat(T("open"), &st) == 0 && st.st_size == 5);
	CHK(chmod(T("open"), 0600) == 0);
	CHK(fchmodat(AT_FDCWD, T("open"), 0640, 0) == 0);
	CHK(utimes(T("open"), NULL) == 0);
	CHK(symlink(next, T("link")) == 0);
	char buf[PATH_MAX];
	ssize_t n = readlink(T("link"), buf, sizeof(buf) - 1);
	CHK(n > 0);
	if (n > 0) { buf[n] = 0; printf("readlink %s\n", buf); }
	FILE* lf = fopen(T("link"), "r"); // through the symlink: this root's /tmp/next
	CHK(lf);
	if (lf) { char m[64] = ""; fgets(m, sizeof(m), lf); fclose(lf); printf("vialink %s\n", m); }
	CHK(link(T("open"), T("hard")) == 0);
	CHK(mkfifo(T("fifo"), 0644) == 0);
	CHK(mkdirat(AT_FDCWD, T("dirat"), 0755) == 0);
	CHK(mkdir(T("rmme"), 0755) == 0 && rmdir(T("rmme")) == 0);
	touchf(T("remove"));
	CHK(remove(T("remove")) == 0);
	touchf(T("unlinkat"));
	CHK(unlinkat(AT_FDCWD, T("unlinkat"), 0) == 0);
	touchf(T("renat"));
	CHK(renameat(AT_FDCWD, T("renat"), AT_FDCWD, T("renamedat")) == 0);
	char rp[PATH_MAX];
	CHK(realpath(next, rp) != NULL);
	printf("realpath %s\n", rp);
	struct statfs sf;
	CHK(statfs("/tmp", &sf) == 0);
	char tmpl[PATH_MAX];
	snprintf(tmpl, sizeof(tmpl), "/tmp/%s.mkstemp.XXXXXX", pfx);
	fd = mkstemp(tmpl);
	CHK(fd >= 0); if (fd >= 0) close(fd);
	printf("mkstemp %s\n", tmpl);
	snprintf(tmpl, sizeof(tmpl), "/tmp/%s.mkdtemp.XXXXXX", pfx);
	CHK(mkdtemp(tmpl) != NULL);
	printf("mkdtemp %s\n", tmpl);

	// sqlite (a shared-cache system dylib) opening its file and journal itself
	sqlite3* db = NULL;
	CHK(sqlite3_open(T("db"), &db) == SQLITE_OK);
	CHK(sqlite3_exec(db, "create table t(x); insert into t values(1);", NULL, NULL, NULL) == SQLITE_OK);
	sqlite3_close(db);
	db = NULL;
	CHK(sqlite3_open_v2(T("db2"), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK);
	CHK(sqlite3_exec(db, "create table t(x);", NULL, NULL, NULL) == SQLITE_OK);
	sqlite3_close(db);

	// chdir into /tmp/..., then a relative file lands there
	CHK(chdir(T("x")) == 0);
	touchf("rel");
	char cwd[PATH_MAX];
	CHK(getcwd(cwd, sizeof(cwd)) != NULL);
	printf("cwd %s\n", cwd);

	// scandir maps its dir, and its callbacks' path calls are mapped as well
	struct dirent** names = NULL;
	int nn = scandir("/tmp/nxdesktop/SDCARD", &names, scanSel, alphasort);
	CHK(nn > 0);
	for (int i = 0; i < nn; i++) {
		printf("scandir %s\n", names[i]->d_name);
		free(names[i]);
	}
	free(names);

	// a path whose mapped form exceeds PATH_MAX fails with ENAMETOOLONG instead of
	// falling back to the real /tmp ("/tmp/././.../<prefix>.long" is valid there)
	{
		char lp[PATH_MAX];
		int o = snprintf(lp, sizeof(lp), "/tmp/");
		while (o < 1000) o += snprintf(lp + o, sizeof(lp) - o, "./");
		snprintf(lp + o, sizeof(lp) - o, "%s.long", pfx);
		errno = 0;
		FILE* lf2 = fopen(lp, "w");
		int e1 = errno;
		if (lf2) fclose(lf2);
		errno = 0;
		int r2 = mkdir(lp, 0755);
		int e2 = errno;
		errno = 0;
		int r3 = rename(T("renamed"), lp);
		int e3 = errno;
		printf("toolong fopen=%s/%d mkdir=%d/%d rename=%d/%d\n", lf2 ? "ok" : "NULL", e1, r2, e2, r3, e3);
	}

	// errno survives the mapping
	errno = 0;
	CHK(open("/tmp/nxdesktop/SDCARD/does-not-exist", O_RDONLY) < 0 && errno == ENOENT);
	errno = 0;
	CHK(stat(T("nope"), &st) < 0 && errno == ENOENT);
	errno = 0;
	CHK(mkdir(T("x"), 0755) < 0 && errno == EEXIST);
	return bad;
}
CEOF
# shellcheck disable=SC2086
clang -O0 -Wall -o "$WORK/helper" "$WORK/helper.c" $SQLITE_CFLAGS $SQLITE_LIBS || { echo "FAIL: helper build"; exit 1; }

# two instance dirs, each with its own SD folder
for R in "$A" "$B"; do
	mkdir -p "$R/tmp" "$WORK/sd-$(basename "$R")"
	ln -s "$WORK/sd-$(basename "$R")" "$R/SDCARD"
done
mkdir "$WORK/sd-$P-A/OnlyInA" "$WORK/sd-$P-B/OnlyInB"

# the real /tmp/next (other tools may own it): its state before
real_next_before=$(stat -f '%i %m %z' /tmp/next 2>/dev/null || echo none)

run() { # run <root> <mark>
	DYLD_INSERT_LIBRARIES="$DYLIB" NXDESKTOP_ROOT="$1" "$WORK/helper" "$P" "$2" /tmp/next
}
# first make sure the dylib redirects at all, so a broken one never writes the real /tmp/next
DYLD_INSERT_LIBRARIES="$DYLIB" NXDESKTOP_ROOT="$A" "$WORK/helper" "$P" probe probe || true
if [ ! -e "$A/tmp/$P.probe" ] || [ -e "/tmp/$P.probe" ]; then
	echo "FAIL: /tmp/$P.probe not redirected into $A/tmp (dylib not injected or not mapping)"
	exit 1
fi
rm -f "$A/tmp/$P.probe"
outA=$(run "$A" markA) || fail "helper run A: $outA"
outB=$(run "$B" markB) || fail "helper run B: $outB"

check "A: /tmp/next in A/tmp" grep -qx markA "$A/tmp/next"
check "B: /tmp/next in B/tmp" grep -qx markB "$B/tmp/next"
check "real /tmp/next untouched" [ "$(stat -f '%i %m %z' /tmp/next 2>/dev/null || echo none)" = "$real_next_before" ]
check "A: stat saw A's /tmp/next" grep -qx 'stat 5' <<<"$outA"
check "A: opendir listed A's SD folder" grep -qx 'dir OnlyInA' <<<"$outA"
check "A: opendir did not list B's" bash -c '! grep -q "dir OnlyInB" <<<"$1"' _ "$outA"
check "B: opendir listed B's SD folder" grep -qx 'dir OnlyInB' <<<"$outB"
check "B: opendir did not list A's" bash -c '! grep -q "dir OnlyInA" <<<"$1"' _ "$outB"
check "A: readlink returns the stored target" grep -qx 'readlink /tmp/next' <<<"$outA"
check "A: a /tmp symlink resolves inside A" grep -qx 'vialink markA' <<<"$outA"
check "B: a /tmp symlink resolves inside B" grep -qx 'vialink markB' <<<"$outB"
check "A: realpath is A's file" grep -qx "realpath /private$A/tmp/next" <<<"$outA"
check "A: /mnt/SDCARD listed A's SD folder" grep -qx 'mnt OnlyInA' <<<"$outA"
check "B: /mnt/SDCARD listed B's SD folder" grep -qx 'mnt OnlyInB' <<<"$outB"
check "A: /mnt/SDCARD file in A's SD folder" test -e "$WORK/sd-$P-A/$P.mnt"
check "B: /mnt/SDCARD file in B's SD folder" test -e "$WORK/sd-$P-B/$P.mnt"
check "A: scandir listed A's SD folder" grep -qx 'scandir OnlyInA' <<<"$outA"
check "B: scandir listed B's SD folder" grep -qx 'scandir OnlyInB' <<<"$outB"
check "too long when mapped: ENAMETOOLONG (63), not the real /tmp" \
	grep -qx 'toolong fopen=NULL/63 mkdir=-1/63 rename=-1/63' <<<"$outA"
check "A: chdir went into A/tmp/x" grep -qx "cwd /private$A/tmp/$P.x" <<<"$outA"
check "A: mkstemp keeps the caller's /tmp template, Xs filled in" \
	bash -c 'grep -q "^mkstemp /tmp/$2\.mkstemp\.......$" <<<"$1" && ! grep -q "XXXXXX" <<<"$1"' _ "$outA" "$P"

for R in "$A" "$B"; do
	n=$(basename "$R")
	for f in x renamed open openat creat freopen link hard fifo dirat renamedat db db2 fromsel x/rel; do
		check "$n: tmp/$P.$f exists" test -e "$R/tmp/$P.$f" -o -L "$R/tmp/$P.$f"
	done
	for f in gone del rmme remove unlinkat renat; do
		check "$n: tmp/$P.$f gone" [ ! -e "$R/tmp/$P.$f" ]
	done
	check "$n: fifo is a fifo" [ -p "$R/tmp/$P.fifo" ]
	check "$n: chmod applied" [ "$(stat -f %Lp "$R/tmp/$P.open")" = 640 ]
	check "$n: sqlite wrote its db here" [ -s "$R/tmp/$P.db" ]
	m=$(sed -n 's/^mkstemp \/tmp\///p' <<<"$( [ "$R" = "$A" ] && echo "$outA" || echo "$outB")")
	check "$n: mkstemp file in this root" test -n "$m" -a -f "$R/tmp/$m"
	m=$(sed -n 's/^mkdtemp \/tmp\///p' <<<"$( [ "$R" = "$A" ] && echo "$outA" || echo "$outB")")
	check "$n: mkdtemp dir in this root" test -n "$m" -a -d "$R/tmp/$m"
done
check "nothing under the real /tmp" bash -c '! ls -d /tmp/"$1".* >/dev/null 2>&1' _ "$P"
check "A did not write B's SD folder" [ -z "$(ls -A "$WORK/sd-$P-B" | grep -v -e OnlyInB -e "^$P.mnt\$")" ]

# no NXDESKTOP_ROOT: no-op, the files go to the real /tmp (a unique name stands in for
# /tmp/next, which is left alone); its SD listing is whatever /tmp/nxdesktop/SDCARD is
outN=$(DYLD_INSERT_LIBRARIES="$DYLIB" "$WORK/helper" "$P" markN "/tmp/$P.next" 2>&1) || true
check "unset root: files land in the real /tmp" test -e "/tmp/$P.open" -a -e "/tmp/$P.db" -a -e "/tmp/$P.x/rel"
check "unset root: realpath is the real /tmp" grep -qx "realpath /private/tmp/$P.next" <<<"$outN"
check "unset root: nothing in A or B" test ! -e "$A/tmp/$P.next" -a ! -e "$B/tmp/$P.next"
check "real /tmp/next still untouched" [ "$(stat -f '%i %m %z' /tmp/next 2>/dev/null || echo none)" = "$real_next_before" ]

if [ "$FAILS" -ne 0 ]; then
	echo "test_paths_inject: $FAILS failure(s)"
	echo "--- A output:"; echo "$outA"
	echo "--- B output:"; echo "$outB"
	echo "--- unset-root output:"; echo "$outN"
	exit 1
fi
echo "test_paths_inject: ok"
