// Host test for pidfile.h (flock acquisition, contention, pidfile_write, pidfile_read_live_in).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../pidfile.h"

#define DIR_ "/tmp/nx_fx_pidfile"

static void write_text(const char* path, const char* body) {
	FILE* f = fopen(path, "w");
	assert(f);
	fputs(body, f);
	fclose(f);
}

int main(void) {
	assert(system("rm -rf " DIR_ " && mkdir -p " DIR_) == 0);

	// pidfile_acquire locks file and writes current PID; child sees lock contention.
	int fd = pidfile_acquire(DIR_ "/daemon.pid", 0644);
	assert(fd >= 0);

	pid_t child = fork();
	assert(child >= 0);
	if (child == 0) {
		int fd2 = pidfile_acquire(DIR_ "/daemon.pid", 0644);
		_exit(fd2 < 0 ? 0 : 1);
	}
	int st = 0;
	assert(waitpid(child, &st, 0) == child && WIFEXITED(st) && WEXITSTATUS(st) == 0);

	// Self PID is rejected by pidfile_read_live_in
	assert(pidfile_read_live_in(DIR_ "/proc", DIR_ "/daemon.pid", NULL) == 0);

	pidfile_release(&fd, DIR_ "/daemon.pid");
	assert(fd == -1 && access(DIR_ "/daemon.pid", F_OK) != 0);

	// pidfile_write writes PID and closes cleanly
	assert(pidfile_write(DIR_ "/ready.pid", 0644));
	FILE* f = fopen(DIR_ "/ready.pid", "r");
	assert(f);
	long p = 0;
	assert(fscanf(f, "%ld", &p) == 1 && p == (long)getpid());
	fclose(f);

	// Live peer process with matching synthetic /proc/<pid>/comm & cmdline
	pid_t peer = fork();
	assert(peer >= 0);
	if (peer == 0) {
		pause();
		_exit(0);
	}
	char pbuf[64];
	snprintf(pbuf, sizeof(pbuf), "%ld\n", (long)peer);
	write_text(DIR_ "/peer.pid", pbuf);
	assert(pidfile_read_live_in(NULL, DIR_ "/peer.pid", NULL) == peer);

	char pdir[128];
	snprintf(pdir, sizeof(pdir), DIR_ "/proc/%ld", (long)peer);
	assert(mkdir(DIR_ "/proc", 0755) == 0 && mkdir(pdir, 0755) == 0);
	char comm_path[160];
	snprintf(comm_path, sizeof(comm_path), "%s/comm", pdir);
	write_text(comm_path, "usblink.elf\n");
	assert(pidfile_read_live_in(DIR_ "/proc", DIR_ "/peer.pid", "usblink.elf") == peer);
	assert(pidfile_read_live_in(DIR_ "/proc", DIR_ "/peer.pid", "other.elf") == 0);

	kill(peer, SIGKILL);
	waitpid(peer, NULL, 0);
	assert(pidfile_read_live_in(DIR_ "/proc", DIR_ "/peer.pid", "usblink.elf") == 0);

	assert(system("rm -rf " DIR_) == 0);
	printf("test_pidfile: OK\n");
	return 0;
}
