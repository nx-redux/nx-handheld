#include "sync_rsyncd.h"
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "defines.h"
#include "pidfile.h"
#include "proc_spawn.h"
#include "proc_util.h"
#include "utils.h"

const char* sync_rsyncd_bin(void) {
	static char path[MAX_PATH];
	if (!path[0])
		snprintf(path, sizeof(path), "%s/rsync", SHARED_BIN_PATH);
	return path;
}

// Ends the daemon a pidfile names and removes the pidfile. Waits up to 1 s for
// it to exit, so a daemon started next can bind the port.
static void stop_pidfile_daemon(const char* pid_path) {
	pid_t pid = pidfile_read_live(pid_path, "rsync");
	if (pid > 0 && kill(pid, SIGTERM) == 0) {
		for (int i = 0; i < 20 && kill(pid, 0) == 0; i++)
			usleep(50000);
	}
	unlink(pid_path);
}

int sync_rsyncd_start(const char* conf_path, const char* pid_path) {
	// A pidfile left by a killed app would read as this start's success, and its
	// daemon (allowing an older peer) would hold the port
	stop_pidfile_daemon(pid_path);

	char cfg[MAX_PATH + 16];
	snprintf(cfg, sizeof(cfg), "--config=%s", conf_path);
	char* argv[] = {(char*)sync_rsyncd_bin(), "--daemon", cfg, NULL};
	if (!spawn_quiet_wait(argv, false))
		return -1;

	usleep(500000);
	return access(pid_path, F_OK) == 0 ? 0 : -1;
}

void sync_rsyncd_stop(const char* pid_path, const char* conf_path) {
	pid_t pid = pidfile_read_live(pid_path, "rsync");
	if (pid > 0)
		kill(pid, SIGTERM);
	unlink(pid_path);
	(void)proc_signal_all("rsync", SIGTERM);
	unlink(conf_path);
}

int sync_rsyncd_busy(const char* pid_path) {
	int daemon_pid = 0;
	FILE* fp = fopen(pid_path, "r");
	if (fp) {
		if (fscanf(fp, "%d", &daemon_pid) != 1)
			daemon_pid = 0;
		fclose(fp);
	}
	if (daemon_pid <= 0)
		return 0;

	DIR* dir = opendir("/proc");
	if (!dir)
		return 0;
	int busy = 0;
	struct dirent* entry;
	while (!busy && (entry = readdir(dir)) != NULL) {
		int pid = atoi(entry->d_name);
		if (pid <= 0)
			continue;
		char path[32];
		snprintf(path, sizeof(path), "/proc/%d/stat", pid);
		FILE* stat = fopen(path, "r");
		if (!stat)
			continue;
		// "pid (comm) state ppid ...": comm may hold spaces and parens
		char line[256];
		if (fgets(line, sizeof(line), stat)) {
			const char* comm_end = strrchr(line, ')');
			int ppid = 0;
			if (comm_end && sscanf(comm_end + 1, " %*c %d", &ppid) == 1 && ppid == daemon_pid)
				busy = 1;
		}
		fclose(stat);
	}
	closedir(dir);
	return busy;
}
