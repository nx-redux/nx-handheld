// Host test for proc_util.h (pidof over a fake /proc).
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../proc_util.h"

#define PROC "/tmp/nx_fx_proc_util"

static void write_file(const char* path, const char* body) {
	FILE* f = fopen(path, "w");
	assert(f);
	fputs(body, f);
	fclose(f);
}

int main(void) {
	assert(system("rm -rf " PROC " && mkdir -p " PROC "/1 " PROC "/42 " PROC "/self " PROC "/77") == 0);
	write_file(PROC "/1/comm", "init\n");
	write_file(PROC "/42/comm", "nextui.elf\n");
	write_file(PROC "/self/comm", "osdmusic.elf\n"); // not a pid directory
	// 77 has no comm (the process exited mid-scan)

	assert(proc_running_in(PROC, "nextui.elf"));
	assert(proc_running_in(PROC, "init"));
	assert(!proc_running_in(PROC, "nextui")); // exact names only
	assert(!proc_running_in(PROC, "osdmusic.elf"));
	assert(!proc_running_in(PROC "/missing", "init"));

	// proc_signal_all_in skips self, signals matching child PIDs
	char my_dir[128];
	snprintf(my_dir, sizeof(my_dir), PROC "/%ld", (long)getpid());
	assert(mkdir(my_dir, 0755) == 0);
	char my_comm[160];
	snprintf(my_comm, sizeof(my_comm), "%s/comm", my_dir);
	write_file(my_comm, "nx_self_probe\n");
	assert(proc_signal_all_in(PROC, "nx_self_probe", 0) == 0);

	pid_t child = fork();
	assert(child >= 0);
	if (child == 0) {
		pause();
		_exit(0);
	}
	char child_dir[128], child_comm[160];
	snprintf(child_dir, sizeof(child_dir), PROC "/%ld", (long)child);
	assert(mkdir(child_dir, 0755) == 0);
	snprintf(child_comm, sizeof(child_comm), "%s/comm", child_dir);
	write_file(child_comm, "nx_child_probe\n");
	assert(proc_signal_all_in(PROC, "nx_child_probe", 0) == 1);
	assert(proc_signal_all_in(PROC, "nonexistent_proc", 0) == 0);
	kill(child, SIGKILL);
	waitpid(child, NULL, 0);

	assert(system("rm -rf " PROC) == 0);
	printf("test_proc_util: OK\n");
	return 0;
}
