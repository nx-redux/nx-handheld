// sleepmon - lightweight power button sleep/poweroff service
//
// Monitors input devices for the power button (KEY_POWER = 116).
// Short press: suspend (backlight off → /bin/suspend → backlight on)
// Long press (1s+): poweroff
//
// Usage: sleepmon.elf &
// Stop:  killall sleepmon.elf

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <linux/input.h>
#include <signal.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/wait.h>

#include <msettings.h>
#include "proc_spawn.h"
#include "proc_util.h"

#define KEY_POWER 116
#define POWEROFF_HOLD_MS 1000

#define MAX_INPUT_DEVICES 16
#define INPUT_DIR "/dev/input"

#define EPOLL_TAG_INOTIFY 0xFF000000
#define EPOLL_TAG_INPUT 0x00000000

static int input_fds[MAX_INPUT_DEVICES];
static int input_count = 0;
static int epoll_fd = -1;

static volatile int quit = 0;
static void on_term(int sig) {
	quit = 1;
}

static uint64_t now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static uint64_t boottime_ms(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0)
		return now_ms();
	return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static void keep_power_key_only(int fd) {
#ifdef EVIOCSMASK
	unsigned long types[1] = {1UL << EV_KEY};
	unsigned long keys[(KEY_MAX / (8 * sizeof(unsigned long))) + 1];
	memset(keys, 0, sizeof(keys));
	keys[KEY_POWER / (8 * sizeof(unsigned long))] |= 1UL << (KEY_POWER % (8 * sizeof(unsigned long)));
	struct input_mask by_type = {.type = EV_SYN, .codes_size = sizeof(types), .codes_ptr = (uintptr_t)types};
	struct input_mask by_key = {.type = EV_KEY, .codes_size = sizeof(keys), .codes_ptr = (uintptr_t)keys};
	ioctl(fd, EVIOCSMASK, &by_key);
	ioctl(fd, EVIOCSMASK, &by_type);
#else
	(void)fd;
#endif
}

static int any_power_key_held(void) {
	unsigned char key_bits[(KEY_MAX / 8) + 1];
	for (int i = 0; i < input_count; i++) {
		if (input_fds[i] < 0)
			continue;
		memset(key_bits, 0, sizeof(key_bits));
		if (ioctl(input_fds[i], EVIOCGKEY(sizeof(key_bits)), key_bits) >= 0) {
			if (key_bits[KEY_POWER / 8] & (1U << (KEY_POWER % 8)))
				return 1;
		}
	}
	return 0;
}

static int open_input_device(const char* path, int index) {
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return -1;
	keep_power_key_only(fd);

	struct epoll_event ev;
	ev.events = EPOLLIN;
	ev.data.u32 = EPOLL_TAG_INPUT | index;
	if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static void close_input_device(int index) {
	if (input_fds[index] < 0)
		return;
	epoll_ctl(epoll_fd, EPOLL_CTL_DEL, input_fds[index], NULL);
	close(input_fds[index]);
	input_fds[index] = -1;
}

static void scan_input_devices(void) {
	char path[64];

	for (int i = 0; i < input_count; i++)
		close_input_device(i);
	input_count = 0;

	for (int i = 0; i < MAX_INPUT_DEVICES; i++) {
		snprintf(path, sizeof(path), INPUT_DIR "/event%d", i);
		int fd = open_input_device(path, i);
		input_fds[i] = fd;
		if (i >= input_count && fd >= 0)
			input_count = i + 1;
	}
}

static void do_suspend(void) {
	(void)spawn_quiet_vp_wait((char*[]){"musicplayerctl.elf", "sleep", NULL}, false);
	// Turn off backlight
	SetRawBrightness(0);

	// Mute volume
	SetRawVolume(0);

	// Close the play row, or the time asleep counts as play time
	(void)spawn_quiet_vp_wait((char*[]){"gametimectl.elf", "stop_all", NULL}, false);

	// The platform's suspend script, by its full path only when PATH doesn't have
	// it (127): it retries a failed sleep itself, so running it again
	// would double the wait and stop Wi-Fi while the first run brings it back up.
	int rc = spawn_vp_status((char*[]){"suspend", NULL}, -1, -1, false);
	if (rc == 127)
		(void)spawn_vp_status((char*[]){"/mnt/SDCARD/.system/bin/suspend", NULL}, -1, -1, false);

	// Restore backlight and volume on wake
	(void)spawn_quiet_vp_wait((char*[]){"musicplayerctl.elf", "wake", NULL}, false);
	SetBrightness(GetBrightness());
	SetVolume(GetVolume());
	(void)spawn_quiet_vp_wait((char*[]){"gametimectl.elf", "resume", NULL}, false);
}

static void do_poweroff(void) {
	(void)spawn_quiet_vp_wait((char*[]){"musicplayerctl.elf", "shutdown", NULL}, false);
	(void)spawn_quiet_vp_wait((char*[]){"gametimectl.elf", "stop_all", NULL}, false);
	// Signal the main loop to poweroff
	FILE* f = fopen("/tmp/poweroff", "w");
	if (f)
		fclose(f);
	sync();
	// Kill the foreground app so the MinUI loop picks up /tmp/poweroff
	(void)proc_signal_all("minarch.elf", SIGTERM);
	(void)proc_signal_all("nextui.elf", SIGTERM);
	// Ports and NDS run without minarch/nextui, so nothing above reaches the
	// game. A TERM during the wait means a launcher is already shutting down
	// and will run poweroff_next itself; a second instance would SIGKILL it.
	usleep(3000000);
	if (quit)
		return;
	// poweroff_next TERMs the game, then syncs and unmounts the SD card.
	execlp("poweroff_next", "poweroff_next", (char*)NULL);
	execlp("poweroff", "poweroff", (char*)NULL);
}

int main(int argc, char* argv[]) {
	struct sigaction sa = {0};
	sa.sa_handler = on_term;
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	InitSettings();

	epoll_fd = epoll_create1(EPOLL_CLOEXEC);
	if (epoll_fd < 0) {
		perror("epoll_create1");
		return 1;
	}

	int inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (inotify_fd < 0) {
		perror("inotify_init1");
		return 1;
	}
	inotify_add_watch(inotify_fd, INPUT_DIR, IN_CREATE | IN_DELETE);

	struct epoll_event ev;
	ev.events = EPOLLIN;
	ev.data.u32 = EPOLL_TAG_INOTIFY;
	epoll_ctl(epoll_fd, EPOLL_CTL_ADD, inotify_fd, &ev);

	memset(input_fds, -1, sizeof(input_fds));
	scan_input_devices();

	uint64_t power_pressed_at = 0;
	int power_held = 0;
	uint64_t resume_at = 0;
	uint64_t then_mono = now_ms();
	uint64_t then_boot = boottime_ms();

	struct epoll_event events[16];
	struct input_event input_ev;

	while (!quit) {
		int timeout_ms = power_held ? 50 : -1;

		int nfds = epoll_wait(epoll_fd, events, 16, timeout_ms);
		if (nfds < 0) {
			if (errno == EINTR)
				continue;
			break;
		}

		uint64_t now = now_ms();
		uint64_t boot_now = boottime_ms();
		uint64_t mono_delta = now >= then_mono ? now - then_mono : 0;
		uint64_t boot_delta = boot_now >= then_boot ? boot_now - then_boot : 0;

		// Ignore stale input after kernel suspend/resume (CLOCK_BOOTTIME advances during suspend, MONOTONIC does not)
		if (boot_delta > mono_delta + 1500) {
			power_pressed_at = 0;
			power_held = 0;
			for (int i = 0; i < input_count; i++) {
				if (input_fds[i] < 0)
					continue;
				while (read(input_fds[i], &input_ev, sizeof(input_ev)) > 0)
					;
			}
			then_mono = now;
			then_boot = boot_now;
			continue;
		}
		then_mono = now;
		then_boot = boot_now;

		for (int n = 0; n < nfds; n++) {
			uint32_t tag = events[n].data.u32;

			if (tag == EPOLL_TAG_INOTIFY) {
				char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
				while (read(inotify_fd, buf, sizeof(buf)) > 0)
					;
				scan_input_devices();
				if (power_held && !any_power_key_held()) {
					power_pressed_at = 0;
					power_held = 0;
				}
				continue;
			}

			int idx = tag & 0x00FFFFFF;
			if (idx >= MAX_INPUT_DEVICES || input_fds[idx] < 0)
				continue;

			while (read(input_fds[idx], &input_ev, sizeof(input_ev)) == sizeof(input_ev)) {
				if (input_ev.type != EV_KEY || input_ev.code != KEY_POWER)
					continue;

				if (input_ev.value == 1) {
					// Press — ignore if within 1s of resume
					if (resume_at && now - resume_at < 1000) {
						power_pressed_at = 0;
						power_held = 0;
					} else {
						power_pressed_at = now;
						power_held = 1;
					}
				} else if (input_ev.value == 0) {
					// Release
					if (power_held && power_pressed_at &&
						now - power_pressed_at < POWEROFF_HOLD_MS) {
						do_suspend();
						// Drain all pending input after wake
						for (int i = 0; i < input_count; i++) {
							if (input_fds[i] < 0)
								continue;
							struct input_event drain;
							while (read(input_fds[i], &drain, sizeof(drain)) > 0)
								;
						}
						resume_at = now_ms();
						then_mono = resume_at;
						then_boot = boottime_ms();
					}
					power_pressed_at = 0;
					power_held = 0;
				}
			}
		}

		// Check for long press → poweroff
		if (power_held && power_pressed_at &&
			now - power_pressed_at >= POWEROFF_HOLD_MS) {
			do_poweroff();
			// Returns when a launcher is already shutting down (quit is set
			// and the loop ends) or when no power-off command could run
			power_pressed_at = 0;
			power_held = 0;
		}
	}

	for (int i = 0; i < input_count; i++)
		close_input_device(i);
	close(inotify_fd);
	close(epoll_fd);

	return 0;
}
