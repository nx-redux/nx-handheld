// Runs the L2+R2 daemon (screenshot.c's main) in a child with FIFOs for the input devices: a device that goes
// away must not cost the combo, on itself once it is back or on the others.
// The linker's --wrap keeps the daemon off the real /dev and /tmp and gives the test its clock. Nothing can supply
// pixels here, so a shot ends in the "not available" toast: that write is what counts as a shot.
#define _GNU_SOURCE // ppoll, as in screenshot.c
#include <assert.h>
#define main screenshot_main
#include "../screenshot.c"
#undef main

static struct shared {
	volatile int shots;
	volatile int opens4; // tries to open event4
	volatile int clock_add_s;
}* sh;
static char dir[] = "/tmp/nx_shot_XXXXXX";

int __real_open(const char* path, int flags, ...);
int __wrap_open(const char* path, int flags, ...) {
	if (strncmp(path, "/dev/input/", 11) != 0 && strcmp(path, PID_FILE) != 0) {
		errno = ENOENT;
		return -1;
	}
	char p[128];
	snprintf(p, sizeof(p), "%s/%s", dir, strrchr(path, '/') + 1);
	if (strstr(p, "event4"))
		sh->opens4++;
	return __real_open(p, flags, 0644);
}
FILE* __wrap_fopen(const char* path, const char* mode) {
	(void)mode;
	if (strcmp(path, OSD_TOAST_PATH) == 0)
		sh->shots++;
	return NULL;
}
int __wrap_usleep(useconds_t us) { // the capture's retries
	(void)us;
	return 0;
}
int __real_clock_gettime(clockid_t id, struct timespec* ts);
int __wrap_clock_gettime(clockid_t id, struct timespec* ts) {
	int r = __real_clock_gettime(id, ts);
	ts->tv_sec += sh->clock_add_s;
	return r;
}

static void nap(int ms) {
	poll(NULL, 0, ms);
}

static void node(char* out, size_t n, int i) {
	snprintf(out, n, "%s/event%d", dir, i);
}

// Returns once the daemon has the device open too.
static int plug(int i) {
	char p[64];
	node(p, sizeof(p), i);
	assert(mkfifo(p, 0600) == 0);
	return __real_open(p, O_WRONLY);
}

static void unplug(int fd, int i) {
	char p[64];
	node(p, sizeof(p), i);
	unlink(p);
	close(fd);
}

static void trigger(int fd, int code, int value) {
	struct input_event ev = {.type = EV_ABS, .code = code, .value = value};
	assert(write(fd, &ev, sizeof(ev)) == sizeof(ev));
	nap(50); // one event per wake: a real pad's two triggers are never quite together
}

static void press(int fd) {
	int before = sh->shots;
	sh->clock_add_s += 2; // past the cooldown
	trigger(fd, ABS_Z_CODE, 255);
	trigger(fd, ABS_RZ_CODE, 255);
	for (int i = 0; i < 100 && sh->shots == before; i++)
		nap(20);
	assert(sh->shots == before + 1);
}

static void release(int fd) {
	trigger(fd, ABS_Z_CODE, 0);
	trigger(fd, ABS_RZ_CODE, 0);
}

int main(void) {
	assert(mkdtemp(dir));
	sh = mmap(NULL, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	assert(sh != MAP_FAILED);
	signal(SIGPIPE, SIG_IGN);
	alarm(60); // plug() blocks when the daemon never opens the device

	char p3[64], p4[64];
	node(p3, sizeof(p3), 3);
	node(p4, sizeof(p4), 4);
	assert(mkfifo(p3, 0600) == 0 && mkfifo(p4, 0600) == 0);
	pid_t pid = fork();
	assert(pid >= 0);
	if (pid == 0) {
		alarm(60);
		char* argv[] = {"screenshot", NULL};
		_exit(screenshot_main(1, argv));
	}
	int pad = __real_open(p3, O_WRONLY);
	int other = __real_open(p4, O_WRONLY);
	assert(pad >= 0 && other >= 0);
	press(pad);

	// Lost with both triggers held, then back (a stick calibration)
	unplug(pad, 3);
	pad = plug(3);
	press(pad);
	release(pad);

	// Another device lost for good
	int opens = sh->opens4;
	unplug(other, 4);
	nap(100);
	assert(sh->opens4 > opens);
	press(pad);
	release(pad);

	// ... and no longer looked for after a while
	sh->clock_add_s += REOPEN_LIMIT_MS / 1000 + 1;
	nap(1200);
	opens = sh->opens4;
	nap(2200);
	assert(sh->opens4 == opens);
	press(pad);
	release(pad);

	int status = 0;
	kill(pid, SIGTERM);
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
	char pidfile[64];
	snprintf(pidfile, sizeof(pidfile), "%s/screenshot.pid", dir);
	unlink(pidfile);
	unlink(p3);
	rmdir(dir);
	puts("test_input_lost: OK");
	return 0;
}
