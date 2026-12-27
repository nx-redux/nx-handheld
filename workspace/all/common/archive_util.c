#include "archive_util.h"
#include "proc_spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

void Archive_7zPath(char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	const char* sys = getenv("SYSTEM_PATH");
	if (sys && sys[0]) {
		snprintf(out, out_size, "%s/shared/bin/7zzs.aarch64", sys);
		return;
	}
	const char* sd = getenv("SDCARD_PATH");
	if (sd && sd[0]) {
		snprintf(out, out_size, "%s/.system/shared/bin/7zzs.aarch64", sd);
		return;
	}
	snprintf(out, out_size, "/mnt/SDCARD/.system/shared/bin/7zzs.aarch64");
}

bool Archive_is7zTool(const char* tool_bin) {
	return tool_bin && strstr(tool_bin, "7zzs") != NULL;
}

static int wait_pid_exit(pid_t pid) {
	int status = 0;
	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR)
			return -1;
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

bool Archive_list7zEntries(const char* bin_7z, const char* archive_path, ArchiveEntryFn fn, void* ctx) {
	if (!bin_7z || !bin_7z[0] || !archive_path || !archive_path[0] || !fn)
		return false;

	int pipefd[2];
	if (pipe(pipefd) != 0)
		return false;
	fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);

	pid_t pid = fork();
	if (pid < 0) {
		close(pipefd[0]);
		close(pipefd[1]);
		return false;
	}
	if (pid == 0) {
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
		char* argv[] = {(char*)bin_7z, "l", "-ba", "-slt", "-sccUTF-8", "--", (char*)archive_path, NULL};
		if (strchr(argv[0], '/') != NULL)
			execv(argv[0], argv);
		else
			execvp(argv[0], argv);
		_exit(127);
	}

	close(pipefd[1]);
	FILE* fp = fdopen(pipefd[0], "r");
	if (!fp) {
		close(pipefd[0]);
		(void)wait_pid_exit(pid);
		return false;
	}
	bool parsed = Archive_parse7zSlt(fp, fn, ctx);
	fclose(fp);
	int rc = wait_pid_exit(pid);
	return parsed && (rc == 0 || rc == -1 /* early stop SIGPIPE */);
}

typedef struct {
	long long total;
	bool found;
} Sum7zCtx;

static bool sum_7z_cb(const char* path, long long size, bool is_dir, void* ctx) {
	(void)path;
	(void)is_dir;
	Sum7zCtx* s = (Sum7zCtx*)ctx;
	if (size >= 0) {
		s->total += size;
		s->found = true;
	}
	return true;
}

long long Archive_sum7zUnpackedSize(const char* bin_7z, const char* archive_path) {
	if (!bin_7z || !bin_7z[0] || !archive_path || !archive_path[0])
		return -1;
	int pipefd[2];
	if (pipe(pipefd) != 0)
		return -1;
	fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
	fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);

	pid_t pid = fork();
	if (pid < 0) {
		close(pipefd[0]);
		close(pipefd[1]);
		return -1;
	}
	if (pid == 0) {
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
		char* argv[] = {(char*)bin_7z, "l", "-ba", "-slt", "-sccUTF-8", "--", (char*)archive_path, NULL};
		if (strchr(argv[0], '/') != NULL)
			execv(argv[0], argv);
		else
			execvp(argv[0], argv);
		_exit(127);
	}

	close(pipefd[1]);
	FILE* fp = fdopen(pipefd[0], "r");
	if (!fp) {
		close(pipefd[0]);
		(void)wait_pid_exit(pid);
		return -1;
	}
	Sum7zCtx s = {0, false};
	Archive_parse7zSlt(fp, sum_7z_cb, &s);
	fclose(fp);
	int rc = wait_pid_exit(pid);
	return (rc == 0 && s.found) ? s.total : -1;
}

bool Archive_test(const char* tool_bin, const char* archive_path) {
	if (!tool_bin || !tool_bin[0] || !archive_path || !archive_path[0])
		return false;
	if (Archive_is7zTool(tool_bin)) {
		char* argv[] = {(char*)tool_bin, "t", "--", (char*)archive_path, NULL};
		return spawn_quiet_vp_wait(argv, false);
	}
	char* argv[] = {(char*)tool_bin, "-tq", (char*)archive_path, NULL};
	return spawn_quiet_vp_wait(argv, false);
}

static bool write_path_cb(const char* path, long long size, bool is_dir, void* ctx) {
	(void)size;
	(void)is_dir;
	FILE* out = (FILE*)ctx;
	if (path && path[0])
		fprintf(out, "%s\n", path);
	return true;
}

bool Archive_writePathList(const char* tool_bin, const char* archive_path, const char* list_out_path) {
	if (!tool_bin || !tool_bin[0] || !archive_path || !archive_path[0] || !list_out_path || !list_out_path[0])
		return false;

	if (Archive_is7zTool(tool_bin)) {
		FILE* out = fopen(list_out_path, "wb");
		if (!out)
			return false;
		bool ok = Archive_list7zEntries(tool_bin, archive_path, write_path_cb, out);
		if (ferror(out))
			ok = false;
		if (fclose(out) != 0)
			ok = false;
		if (!ok)
			return false;
	} else {
		int out_fd = open(list_out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (out_fd < 0)
			return false;
		int null_fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
		char* argv[] = {(char*)tool_bin, "-Z1", (char*)archive_path, NULL};
		int rc = spawn_vp_status(argv, null_fd, out_fd, true);
		if (null_fd >= 0)
			close(null_fd);
		close(out_fd);
		if (rc != 0)
			return false;
	}
	struct stat st;
	return stat(list_out_path, &st) == 0 && st.st_size > 0;
}

bool Archive_extractFlat(const char* tool_bin, const char* archive_path, const char* destdir,
						 const char* entry_or_glob, bool literal_entry, bool keep_existing) {
	if (!tool_bin || !tool_bin[0] || !archive_path || !archive_path[0] || !destdir || !destdir[0])
		return false;

	int null_in = open("/dev/null", O_RDONLY | O_CLOEXEC);
	int null_out = open("/dev/null", O_WRONLY | O_CLOEXEC);
	int rc = -1;

	if (Archive_is7zTool(tool_bin)) {
		char out_arg[1040];
		int n = snprintf(out_arg, sizeof(out_arg), "-o%s", destdir);
		if (n > 0 && (size_t)n < sizeof(out_arg)) {
			char* argv[10];
			int idx = 0;
			argv[idx++] = (char*)tool_bin;
			argv[idx++] = "e";
			argv[idx++] = "-y";
			if (keep_existing)
				argv[idx++] = "-aos";
			if (literal_entry)
				argv[idx++] = "-spd";
			argv[idx++] = out_arg;
			argv[idx++] = "--";
			argv[idx++] = (char*)archive_path;
			if (entry_or_glob && entry_or_glob[0])
				argv[idx++] = (char*)entry_or_glob;
			argv[idx] = NULL;
			rc = spawn_vp_status(argv, null_in, null_out, true);
		}
		if (null_in >= 0)
			close(null_in);
		if (null_out >= 0)
			close(null_out);
		return literal_entry ? (rc == 0) : (rc == 0 || rc == 1);
	}

	// Info-ZIP unzip fallback (no `--` before archive path across versions)
	char* argv[9];
	int idx = 0;
	argv[idx++] = (char*)tool_bin;
	argv[idx++] = "-j";
	argv[idx++] = keep_existing ? "-n" : "-o";
	argv[idx++] = "-q";
	argv[idx++] = (char*)archive_path;
	if (entry_or_glob && entry_or_glob[0])
		argv[idx++] = (char*)entry_or_glob;
	argv[idx++] = "-d";
	argv[idx++] = (char*)destdir;
	argv[idx] = NULL;
	rc = spawn_vp_status(argv, null_in, null_out, true);
	if (null_in >= 0)
		close(null_in);
	if (null_out >= 0)
		close(null_out);
	return literal_entry ? (rc == 0) : (rc == 0 || rc == 1 || rc == 11);
}
