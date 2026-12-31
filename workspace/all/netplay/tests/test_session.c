// Host-compiled test: two lockstep engines over loopback, one process each, with a stub core whose state is a running
// hash of the inputs it was given. Build & run: workspace/all/netplay/tests/run_tests.sh
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../netplay.h"

void stopHotspotAndRestoreWiFiAsync(bool is_host) {
	(void)is_host;
}

static uint32_t core_state[64];
static size_t core_size = sizeof(core_state);

static size_t state_size(void) {
	return core_size;
}
static bool save_state(void* data, size_t size) {
	memset(data, 0, size);
	memcpy(data, core_state, sizeof(core_state));
	return true;
}
static bool load_state(const void* data, size_t size) {
	(void)size;
	memcpy(core_state, data, sizeof(core_state));
	return true;
}

static long now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int played; // frames run in the session

static void step(uint16_t input) {
	if (!Netplay_update(input, state_size, save_state, load_state))
		return;
	for (unsigned port = 0; port < 2; port++)
		core_state[0] = core_state[0] * 31u + Netplay_getPlayerButtons(port, input);
	if (Netplay_isActive()) {
		Netplay_postFrame();
		played++;
	}
}

static void play_until(int frames, long limit_ms) {
	long start = now_ms();
	while (played < frames && now_ms() - start < limit_ms)
		step((uint16_t)rand());
	assert(played >= frames);
}

// Steps until the session ends, and says why. At most limit_ms.
static NetplayEnd wait_end(long limit_ms) {
	long start = now_ms();
	while (now_ms() - start < limit_ms) {
		step(0);
		NetplayEnd end = Netplay_takeEnd();
		if (end != NETPLAY_END_NONE)
			return end;
	}
	return NETPLAY_END_NONE;
}

static void menu_open_for(long ms) {
	long start = now_ms();
	while (now_ms() - start < ms && !Netplay_isStateIncoming()) {
		Netplay_pollWhilePaused();
		usleep(10000);
	}
}

static void start_host(void) {
	core_state[0] = 1234;
	assert(Netplay_startHost(NULL, "127.0.0.1") == 0);
}
static void start_joiner(void) {
	core_state[0] = 99;
	for (int i = 0; i < 100; i++) {
		if (Netplay_connectToHost("127.0.0.1", NETPLAY_DEFAULT_PORT) == 0)
			return;
		usleep(20000);
	}
	assert(!"no host");
}
static void wait_joined(void) {
	while (!Netplay_isConnected())
		usleep(1000);
}

typedef void (*Side)(int result_fd);

// Runs both sides; each may leave one number, which must then be the same.
static void run(const char* name, Side host, Side joiner) {
	Side sides[2] = {host, joiner};
	int fds[2][2];
	pid_t pids[2];
	for (int i = 0; i < 2; i++) {
		assert(pipe(fds[i]) == 0);
		pids[i] = fork();
		assert(pids[i] >= 0);
		if (pids[i] == 0) {
			alarm(60);
			srand(i + 1);
			sides[i](fds[i][1]);
			Netplay_quit();
			_exit(0);
		}
		close(fds[i][1]);
	}
	uint32_t results[2] = {0, 0};
	bool ok = true;
	for (int i = 0; i < 2; i++) {
		int status;
		assert(waitpid(pids[i], &status, 0) == pids[i]);
		if (status != 0) {
			printf("%s: %s failed (status %d)\n", name, i ? "joiner" : "host", status);
			ok = false;
		}
		if (read(fds[i][0], &results[i], sizeof(results[i])) < 0)
			ok = false;
		close(fds[i][0]);
	}
	if (results[0] != results[1]) {
		printf("%s: the two games differ\n", name);
		ok = false;
	}
	if (!ok)
		exit(1);
	printf("%s: ok\n", name);
}

static void report(int fd) {
	assert(write(fd, core_state, sizeof(core_state[0])) == sizeof(core_state[0]));
}

// Start, state, 300 frames, then the host leaves.
static void play_host(int fd) {
	start_host();
	play_until(300, 20000);
	report(fd);
	sleep(1); // the joiner's last frames still need the inputs already sent
}
static void play_joiner(int fd) {
	start_joiner();
	play_until(300, 20000);
	report(fd);
	assert(wait_end(5000) == NETPLAY_END_GONE);
	step(0);
	assert(!Netplay_isConnected() && Netplay_takeEnd() == NETPLAY_END_NONE); // told once
}

// The host's menu is open as the joiner connects, for longer than the joiner waits on silence.
static void menu_host(int fd) {
	start_host();
	wait_joined();
	Netplay_pause();
	menu_open_for(11000);
	Netplay_resume();
	play_until(100, 20000);
	report(fd);
	sleep(1);
}
static void patient_joiner(int fd) {
	start_joiner();
	play_until(100, 30000);
	report(fd);
}

// The joiner's menu is open when the state comes: it is told, and the session starts.
static void slow_host(int fd) {
	start_host();
	wait_joined();
	usleep(500000);
	play_until(100, 20000);
	report(fd);
	sleep(1);
}
static void menu_joiner(int fd) {
	start_joiner();
	Netplay_pause();
	menu_open_for(20000);
	assert(Netplay_isStateIncoming());
	Netplay_resume();
	play_until(100, 20000);
	report(fd);
}

// The host connects but never sends anything: MENU works meanwhile, and the wait ends.
static void silent_host(int fd) {
	(void)fd;
	start_host();
	sleep(14);
}
static void waiting_joiner(int fd) {
	(void)fd;
	start_joiner();
	long before = now_ms();
	step(0);
	assert(now_ms() - before < 1000);
	assert(wait_end(12000) == NETPLAY_END_GONE);
}

// One side stops answering in the match.
static void stalling_host(int fd) {
	(void)fd;
	start_host();
	play_until(50, 20000);
	sleep(6);
}
static void stalled_joiner(int fd) {
	(void)fd;
	start_joiner();
	play_until(40, 20000);
	assert(wait_end(5000) == NETPLAY_END_GONE);
}

// Sleep leaves the session at once, on both sides.
static void sleeping_host(int fd) {
	(void)fd;
	start_host();
	play_until(50, 20000);
	Netplay_endForSleep();
	assert(Netplay_takeEnd() == NETPLAY_END_SLEPT);
	sleep(3);
}
static void awake_joiner(int fd) {
	(void)fd;
	start_joiner();
	play_until(40, 20000);
	long before = now_ms();
	assert(wait_end(2000) == NETPLAY_END_GONE);
	assert(now_ms() - before < 2000);
}

// Two core versions.
static void other_host(int fd) {
	(void)fd;
	start_host();
	wait_joined();
	NetplayEnd end = wait_end(5000);
	assert(end == NETPLAY_END_FAILED);
}
static void other_joiner(int fd) {
	(void)fd;
	core_size += 16;
	start_joiner();
	assert(wait_end(5000) == NETPLAY_END_MISMATCH);
}

int main(void) {
	setvbuf(stdout, NULL, _IONBF, 0);
	run("play and leave", play_host, play_joiner);
	run("host's menu open at the start", menu_host, patient_joiner);
	run("joiner's menu open at the start", slow_host, menu_joiner);
	run("silent host", silent_host, waiting_joiner);
	run("stall", stalling_host, stalled_joiner);
	run("sleep", sleeping_host, awake_joiner);
	run("another state size", other_host, other_joiner);
	printf("test_session: ALL PASS\n");
	return 0;
}
