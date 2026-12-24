#include "proc_spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void exec_argv(char* const argv[], bool allow_path) {
	if (!allow_path || strchr(argv[0], '/') != NULL)
		execv(argv[0], argv);
	else
		execvp(argv[0], argv);
	_exit(127);
}

static pid_t spawn_quiet_impl(char* const argv[], int stdin_fd, bool new_session, bool allow_path) {
	if (!argv || !argv[0])
		return -1;
	pid_t pid = fork();
	if (pid != 0)
		return pid; // parent (or -1: fork failed)

	// Child: only async-signal-safe calls until exec.
	if (new_session)
		setsid();
	if (stdin_fd >= 0 && stdin_fd != STDIN_FILENO) {
		dup2(stdin_fd, STDIN_FILENO);
		close(stdin_fd);
	}
	int null_fd = open("/dev/null", O_RDWR);
	if (null_fd >= 0) {
		if (stdin_fd < 0)
			dup2(null_fd, STDIN_FILENO);
		dup2(null_fd, STDOUT_FILENO);
		dup2(null_fd, STDERR_FILENO);
		if (null_fd > STDERR_FILENO)
			close(null_fd);
	}
	exec_argv(argv, allow_path);
	return -1; // unreachable
}

static int wait_child_status(pid_t pid) {
	int status = 0;
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			return -1;
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

pid_t spawn_quiet(char* const argv[], int stdin_fd, bool new_session) {
	return spawn_quiet_impl(argv, stdin_fd, new_session, false);
}

bool spawn_quiet_wait(char* const argv[], bool new_session) {
	pid_t pid = spawn_quiet(argv, -1, new_session);
	if (pid < 0)
		return false;
	return wait_child_status(pid) == 0;
}

pid_t spawn_quiet_vp(char* const argv[], int stdin_fd, bool new_session) {
	return spawn_quiet_impl(argv, stdin_fd, new_session, true);
}

bool spawn_quiet_vp_wait(char* const argv[], bool new_session) {
	pid_t pid = spawn_quiet_vp(argv, -1, new_session);
	if (pid < 0)
		return false;
	return wait_child_status(pid) == 0;
}

int spawn_vp_status(char* const argv[], int stdin_fd, int stdout_fd, bool quiet_stderr) {
	if (!argv || !argv[0])
		return -1;
	pid_t pid = fork();
	if (pid < 0)
		return -1;
	if (pid == 0) {
		if (stdin_fd >= 0 && stdin_fd != STDIN_FILENO) {
			dup2(stdin_fd, STDIN_FILENO);
			close(stdin_fd);
		}
		if (stdout_fd >= 0 && stdout_fd != STDOUT_FILENO) {
			dup2(stdout_fd, STDOUT_FILENO);
			close(stdout_fd);
		}
		if (quiet_stderr) {
			int null_fd = open("/dev/null", O_WRONLY);
			if (null_fd >= 0) {
				dup2(null_fd, STDERR_FILENO);
				if (null_fd > STDERR_FILENO)
					close(null_fd);
			}
		}
		exec_argv(argv, true);
	}
	return wait_child_status(pid);
}

void spawn_async_vp(char* const argv[]) {
	if (!argv || !argv[0])
		return;
	pid_t pid = fork();
	if (pid < 0)
		return;
	if (pid == 0) {
		pid_t grand = fork();
		if (grand == 0)
			exec_argv(argv, true);
		_exit(0);
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
}

static long long deadline_now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

int proc_run_deadline(char* const argv[], char* output, size_t output_len, int timeout_s) {
	if (output && output_len > 0)
		output[0] = '\0';
	if (!argv || !argv[0])
		return -1;

	int pipefd[2];
	if (pipe(pipefd) != 0)
		return -1;
	int fl = fcntl(pipefd[0], F_GETFL, 0);
	if (fl >= 0)
		fcntl(pipefd[0], F_SETFL, fl | O_NONBLOCK);
	fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);

	pid_t pid = fork();
	if (pid < 0) {
		close(pipefd[0]);
		close(pipefd[1]);
		return -1;
	}
	if (pid == 0) {
		setpgid(0, 0);
		close(pipefd[0]);
		if (pipefd[1] != STDOUT_FILENO) {
			dup2(pipefd[1], STDOUT_FILENO);
			close(pipefd[1]);
		}
		int null_fd = open("/dev/null", O_RDWR);
		if (null_fd >= 0) {
			dup2(null_fd, STDIN_FILENO);
			dup2(null_fd, STDERR_FILENO);
			if (null_fd > STDERR_FILENO)
				close(null_fd);
		}
		exec_argv(argv, true);
	}

	setpgid(pid, pid);
	close(pipefd[1]);

	long long deadline = timeout_s > 0 ? deadline_now_ms() + (long long)timeout_s * 1000LL : 0;
	size_t total = 0;
	bool timed_out = false;
	char drain[256];

	for (;;) {
		struct timeval tv;
		struct timeval* tvp = NULL;
		if (timeout_s > 0) {
			long long rem = deadline - deadline_now_ms();
			if (rem <= 0) {
				timed_out = true;
				break;
			}
			tv.tv_sec = (time_t)(rem / 1000);
			tv.tv_usec = (suseconds_t)((rem % 1000) * 1000);
			tvp = &tv;
		}
		fd_set rfds;
		FD_ZERO(&rfds);
		FD_SET(pipefd[0], &rfds);
		int rc = select(pipefd[0] + 1, &rfds, NULL, NULL, tvp);
		if (rc < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (rc == 0) {
			timed_out = true;
			break;
		}
		ssize_t n;
		if (output && output_len > 1 && total < output_len - 1) {
			n = read(pipefd[0], output + total, output_len - 1 - total);
			if (n > 0)
				total += (size_t)n;
		} else {
			n = read(pipefd[0], drain, sizeof(drain));
		}
		if (n == 0)
			break;
		if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
			break;
	}
	close(pipefd[0]);

	if (output && output_len > 0)
		output[total] = '\0';

	if (timed_out) {
		kill(-pid, SIGKILL);
		(void)wait_child_status(pid);
		return -1;
	}
	return wait_child_status(pid);
}
