// make -C workspace/desktop test
// The exec family and posix_spawn under nx_desktop.h: every call is logged as skipped and
// nothing runs (forked child _exit(127)s; posix_spawn returns EPERM), including through
// the real common/proc_spawn.c (Image Viewer's ffmpeg rotate).
#include "nx_desktop.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>

// the shared source the desktop tools compile, with the same force-included header
#include "../../all/common/proc_spawn.c"

static char marker[256];

static bool marker_exists(void) {
	struct stat st;
	return stat(marker, &st) == 0;
}

// Runs fn in a forked child with stderr into a pipe; returns the child's exit code and
// the captured stderr in out.
static int in_child(void (*fn)(void), char* out, size_t outsz) {
	int fds[2];
	assert(pipe(fds) == 0);
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		close(fds[0]);
		dup2(fds[1], STDERR_FILENO);
		fn();
		_exit(99); // the exec returned: wrong
	}
	close(fds[1]);
	size_t n = 0;
	ssize_t r;
	while (n + 1 < outsz && (r = read(fds[0], out + n, outsz - 1 - n)) > 0)
		n += (size_t)r;
	out[n] = '\0';
	close(fds[0]);
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid);
	assert(WIFEXITED(status));
	return WEXITSTATUS(status);
}

static void do_execv(void) {
	char* argv[] = {"/usr/bin/touch", marker, NULL};
	execv("/usr/bin/touch", argv);
}
static void do_execve(void) {
	char* argv[] = {"/usr/bin/touch", marker, NULL};
	char* envp[] = {NULL};
	execve("/usr/bin/touch", argv, envp);
}
static void do_execl(void) {
	execl("/usr/bin/touch", "touch", marker, (char*)NULL);
}
static void do_execlp(void) {
	execlp("touch", "touch", marker, (char*)NULL);
}
static void do_execle(void) {
	char* envp[] = {NULL};
	execle("/usr/bin/touch", "touch", marker, (char*)NULL, envp);
}

static void expect_skipped(void (*fn)(void), const char* name, const char* want_log) {
	char log[1024];
	unlink(marker);
	int code = in_child(fn, log, sizeof(log));
	if (code != 127 || marker_exists() || !strstr(log, want_log)) {
		fprintf(stderr, "FAIL %s: exit %d, ran %d, log '%s' (want '%s')\n", name, code, marker_exists(), log, want_log);
		assert(0);
	}
}

int main(void) {
	snprintf(marker, sizeof(marker), "%s/nxds-exec-wrap-%d", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
	char want[512];
	snprintf(want, sizeof(want), "[desktop] skipped: /usr/bin/touch %s\n", marker);

	expect_skipped(do_execv, "execv", want);
	expect_skipped(do_execve, "execve", want);
	expect_skipped(do_execl, "execl", want);
	expect_skipped(do_execle, "execle", want);
	snprintf(want, sizeof(want), "[desktop] skipped: touch %s\n", marker);
	expect_skipped(do_execlp, "execlp", want);

	// posix_spawn / posix_spawnp: nothing started, EPERM, pid untouched
	unlink(marker);
	pid_t pid = 4242;
	char* argv[] = {"/usr/bin/touch", marker, NULL};
	char* envp[] = {NULL};
	assert(posix_spawn(&pid, "/usr/bin/touch", NULL, NULL, argv, envp) == EPERM && pid == 4242);
	assert(posix_spawnp(&pid, "touch", NULL, NULL, argv, envp) == EPERM && pid == 4242);
	usleep(100 * 1000);
	assert(!marker_exists());

	// common/proc_spawn.c (Image Viewer's ffmpeg rotate): the fork child's exec is skipped,
	// so spawn_quiet_wait reports failure and the command never ran
	unlink(marker);
	assert(spawn_quiet_wait(argv, false) == false);
	assert(!marker_exists());

	printf("test_exec_wrap: OK\n");
	return 0;
}
