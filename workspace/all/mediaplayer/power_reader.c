// Kept apart from the app's headers: linux/input.h and platform.h both define BTN_A etc.
#include "power_reader.h"

#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define MAX_INPUT_DEVICES 16

static int fds[MAX_INPUT_DEVICES];
static int fd_count = 0;
static PowerKeyState key;

static int64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void PowerReader_open(int ignore_ms) {
	PowerReader_close();
	key = (PowerKeyState){.ignore_until = now_ms() + ignore_ms};
	for (int i = 0; i < MAX_INPUT_DEVICES; i++) {
		char path[32];
		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		// Events are stamped with the clock of now_ms(): polls can be seconds
		// apart, and a tap and a hold must still differ
		int clock = CLOCK_MONOTONIC;
		if (ioctl(fd, EVIOCSCLOCKID, &clock) < 0) {
			close(fd);
			continue;
		}
		fds[fd_count++] = fd;
	}
}

PowerKeyAction PowerReader_poll(void) {
	for (int i = 0; i < fd_count; i++) {
		struct input_event ev;
		while (read(fds[i], &ev, sizeof(ev)) == sizeof(ev)) {
			if (ev.type != EV_KEY || ev.code != KEY_POWER || ev.value > 1)
				continue;
			int64_t at = (int64_t)ev.time.tv_sec * 1000 + ev.time.tv_usec / 1000;
			PowerKeyAction action = PowerKey_step(&key, ev.value ? POWER_KEY_DOWN : POWER_KEY_UP, at);
			if (action != POWER_ACTION_NONE)
				return action;
		}
	}
	return PowerKey_step(&key, POWER_KEY_NONE, now_ms());
}

void PowerReader_close(void) {
	while (fd_count > 0)
		close(fds[--fd_count]);
}
