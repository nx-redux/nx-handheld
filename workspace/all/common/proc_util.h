#ifndef PROC_UTIL_H
#define PROC_UTIL_H

// pidof and killall without spawning a shell. Header-only, no SDL; host-tested
// in common/tests/test_proc_util.c.

#include <dirent.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

// True when a process whose <proc_root>/<pid>/comm is exactly `comm_name`
// exists (comm is the kernel's 15-character process name).
static inline bool proc_running_in(const char* proc_root, const char* comm_name) {
	DIR* proc = opendir(proc_root);
	if (!proc)
		return false;
	bool found = false;
	struct dirent* entry;
	while (!found && (entry = readdir(proc))) {
		if (entry->d_name[0] < '0' || entry->d_name[0] > '9')
			continue;
		char path[512];
		snprintf(path, sizeof(path), "%s/%s/comm", proc_root, entry->d_name);
		FILE* f = fopen(path, "r");
		if (!f)
			continue;
		char comm[64] = {0};
		if (fgets(comm, sizeof(comm), f)) {
			comm[strcspn(comm, "\n")] = '\0';
			found = strcmp(comm, comm_name) == 0;
		}
		fclose(f);
	}
	closedir(proc);
	return found;
}

static inline bool proc_running(const char* comm_name) {
	return proc_running_in("/proc", comm_name);
}

// Send `sig` to every process (other than self) whose <proc_root>/<pid>/comm
// matches `comm_name`. Returns the number of processes successfully signaled.
static inline int proc_signal_all_in(const char* proc_root, const char* comm_name, int sig) {
	if (!proc_root || !comm_name || !comm_name[0])
		return 0;
	DIR* proc = opendir(proc_root);
	if (!proc)
		return 0;
	pid_t self = getpid();
	int signaled = 0;
	struct dirent* entry;
	while ((entry = readdir(proc)) != NULL) {
		if (entry->d_name[0] < '0' || entry->d_name[0] > '9')
			continue;
		char* end = NULL;
		long pid_l = strtol(entry->d_name, &end, 10);
		if (!end || *end != '\0' || pid_l <= 0)
			continue;
		pid_t pid = (pid_t)pid_l;
		if (pid == self)
			continue;
		char path[512];
		snprintf(path, sizeof(path), "%s/%s/comm", proc_root, entry->d_name);
		FILE* f = fopen(path, "r");
		if (!f)
			continue;
		char comm[64] = {0};
		bool match = false;
		if (fgets(comm, sizeof(comm), f)) {
			comm[strcspn(comm, "\r\n")] = '\0';
			match = strcmp(comm, comm_name) == 0;
		}
		fclose(f);
		if (match && kill(pid, sig) == 0)
			signaled++;
	}
	closedir(proc);
	return signaled;
}

static inline int proc_signal_all(const char* comm_name, int sig) {
	return proc_signal_all_in("/proc", comm_name, sig);
}

#endif // PROC_UTIL_H
