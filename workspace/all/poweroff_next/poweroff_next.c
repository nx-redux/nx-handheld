#define _GNU_SOURCE

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#ifdef HAS_AXP2202_POWEROFF
#include <linux/i2c-dev.h>
#endif
#include <linux/reboot.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/swap.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "platform.h"
#include "settings_kv.h"
#include "utils.h"
#include "msettings_shm.h"
#include "vib_levels.h"

#ifdef HAS_AXP2202_POWEROFF
#define I2C_DEVICE "/dev/i2c-6"
#define AXP2202_ADDR 0x34
#endif
#define LOG_FILE "/root/powerofflog.txt"

static FILE* log_fp = NULL;

// SDCARD_PATH resolved through symlinks: on tg5050 /mnt/SDCARD is a symlink to
// /mnt/sdcard/mmcblk1p1, and that real path is what /proc/mounts and
// /proc/<pid>/fd targets contain. On tg5040 they are the same string.
static char sdcard_path[PATH_MAX] = SDCARD_PATH;

static void resolve_sdcard_path(void) {
	char resolved[PATH_MAX];
	if (realpath(SDCARD_PATH, resolved))
		snprintf(sdcard_path, sizeof(sdcard_path), "%s", resolved);
}

// True when path is the SD card mount point or lies under it.
static bool path_on_sdcard(const char* path) {
	size_t n = strlen(sdcard_path);
	return strncmp(path, sdcard_path, n) == 0 && (path[n] == '/' || path[n] == '\0');
}

static void log_msg(const char* format, ...) {
	va_list args;

	// Write to log file
	if (log_fp) {
		va_start(args, format);
		vfprintf(log_fp, format, args);
		va_end(args);
		fflush(log_fp);
	}

	// Also write to stdout for adb shell
	va_start(args, format);
	vprintf(format, args);
	va_end(args);
	fflush(stdout);
}

// Next process in /proc other than init and this one; 0 at the end.
static pid_t next_other_pid(DIR* proc) {
	pid_t self = getpid();
	struct dirent* entry;
	while ((entry = readdir(proc)) != NULL) {
		if (!isdigit((unsigned char)entry->d_name[0]))
			continue;
		pid_t pid = (pid_t)strtol(entry->d_name, NULL, 10);
		if (pid > 1 && pid != self)
			return pid;
	}
	return 0;
}

// Target of a /proc symlink (fd, cwd, exe); false when it cannot be read.
static bool read_proc_link(const char* path, char* out, size_t cap) {
	ssize_t len = readlink(path, out, cap - 1);
	if (len <= 0)
		return false;
	out[len] = '\0';
	return true;
}

// True when one of pid's open files satisfies match.
static bool pid_has_open_file(pid_t pid, bool (*match)(const char*)) {
	char fd_dir_path[64];
	snprintf(fd_dir_path, sizeof(fd_dir_path), "/proc/%d/fd", (int)pid);
	DIR* fd_dir = opendir(fd_dir_path);
	if (!fd_dir)
		return false;

	bool found = false;
	char fd_path[sizeof(fd_dir_path) + NAME_MAX + 2];
	char target[PATH_MAX];
	struct dirent* fd_entry;
	while (!found && (fd_entry = readdir(fd_dir)) != NULL) {
		if (fd_entry->d_name[0] == '.')
			continue;
		snprintf(fd_path, sizeof(fd_path), "%s/%s", fd_dir_path, fd_entry->d_name);
		found = read_proc_link(fd_path, target, sizeof(target)) && match(target);
	}

	closedir(fd_dir);
	return found;
}

static bool is_fuse_device(const char* path) {
	return strcmp(path, "/dev/fuse") == 0;
}

// A FUSE filesystem helper. On tg5050 an exFAT card is mounted through one:
// it has to outlive every other process, or their last writes (a game saving
// on SIGTERM) never reach the card. Unmounting the card makes it flush and
// exit by itself.
static bool is_fuse_daemon(pid_t pid) {
	return pid_has_open_file(pid, is_fuse_device);
}

static void kill_processes(int sig, bool spare_fuse) {
	DIR* proc = opendir("/proc");
	if (!proc) {
		log_msg("poweroff_next: opendir(/proc): %s\n", strerror(errno));
		return;
	}
	pid_t pid;
	while ((pid = next_other_pid(proc)) != 0) {
		if (spare_fuse && is_fuse_daemon(pid))
			continue;
		if (kill(pid, sig) != 0 && errno != ESRCH) {
			int err = errno;
			log_msg("poweroff_next: failed to send signal %d to %d: %s\n",
					sig, pid, strerror(err));
		}
	}

	closedir(proc);
}

// Userspace processes only: kernel threads and zombies have an empty
// /proc/<pid>/cmdline and ignore SIGTERM/SIGKILL, so they never count.
// fuse_only counts the FUSE helpers alone; otherwise they are left out.
static int count_userspace_processes(bool fuse_only) {
	DIR* proc = opendir("/proc");
	if (!proc)
		return -1;

	int count = 0;
	pid_t pid;
	while ((pid = next_other_pid(proc)) != 0) {
		char path[64];
		snprintf(path, sizeof(path), "/proc/%d/cmdline", (int)pid);
		int fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue; // exited between readdir and open

		char c;
		ssize_t n = read(fd, &c, 1);
		close(fd);
		if (n > 0 && is_fuse_daemon(pid) == fuse_only)
			count++;
	}

	closedir(proc);
	return count;
}

// Poll every 50ms, up to `steps` times, until no such process is left.
static void wait_for_processes_gone(bool fuse_only, int steps) {
	struct timespec step = {.tv_sec = 0, .tv_nsec = 50000000};
	for (int i = 0; i < steps; ++i) {
		if (count_userspace_processes(fuse_only) == 0)
			break;
		nanosleep(&step, NULL);
	}
}

// Stops everything except the FUSE helpers (see is_fuse_daemon).
static void kill_all_processes(void) {
	kill_processes(SIGTERM, true);

	// Give processes up to 2s to exit, but move on as soon as they're gone —
	// on a typical shutdown everything is dead within a few hundred ms.
	wait_for_processes_gone(false, 40);

	// A killed process keeps its files, cwd and executable (all of which pin
	// the SD card mount) until it is really gone, so wait for that too.
	kill_processes(SIGKILL, true);
	wait_for_processes_gone(false, 10);
}

static void swapoff_device(const char* path) {
	if (swapoff(path) != 0 && errno != ENOENT && errno != EINVAL) {
		int err = errno;
		log_msg("poweroff_next: swapoff(%s) failed: %s\n", path, strerror(err));
	}
}

static void swapoff_all(void) {
	FILE* swaps = fopen("/proc/swaps", "r");
	if (!swaps) {
		log_msg("poweroff_next: fopen(/proc/swaps): %s\n", strerror(errno));
		return;
	}

	char line[256];
	// Skip header
	if (!fgets(line, sizeof(line), swaps)) {
		fclose(swaps);
		return;
	}

	while (fgets(line, sizeof(line), swaps)) {
		char device[128];
		if (sscanf(line, "%127s", device) == 1) {
			swapoff_device(device);
		}
	}

	fclose(swaps);
}

static void safe_umount(const char* path, int flags) {
	if (umount2(path, flags) != 0 && errno != EINVAL && errno != ENOENT) {
		int err = errno;
		log_msg("poweroff_next: umount2(%s) failed: %s\n", path, strerror(err));
	}
}

// Shutdown-complete cue: one short, light motor tap right before the power
// cut, so the user knows the device can be put down. Runs after every other
// process is dead, so it drives the sysfs motor controls directly (the
// SDL-backed VIB_ layer is not linked here). Honours the Haptic feedback
// setting, read by read_settings before the card was unmounted.
#define SHUTDOWN_PULSE_MS 120

// OSD "Motor" master switch, persisted by libmsettings in msettings.bin on
// the SD card. Read once at startup (before the card is unmounted) without
// linking libmsettings: a version mismatch or missing file means "on".
static bool haptics_enabled = true;
static int motor_enabled = 1;
static int motor_level = VIB_LEVEL_NORMAL;

static void read_motor_switch(void) {
	char path[PATH_MAX];
	const char* userdata = getenv("USERDATA_PATH");
	if (userdata)
		snprintf(path, sizeof(path), "%s/msettings.bin", userdata);
	else
		snprintf(path, sizeof(path), "%s/.userdata/%s/msettings.bin", SDCARD_PATH, PLATFORM);

	SettingsShm s;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	ssize_t n = read(fd, &s, sizeof(s));
	close(fd);
	if (n != (ssize_t)sizeof(s) || s.version != MSETTINGS_SHM_VERSION) {
		log_msg("poweroff_next: msettings.bin unreadable or version %d != %d, motor assumed on\n",
				n == (ssize_t)sizeof(s) ? s.version : -1, MSETTINGS_SHM_VERSION);
		return;
	}
	motor_enabled = !s.rumble_off;
	motor_level = s.rumble_strength;
}

// Drive for the shutdown tap: the floor of the user's "Vibration strength"
// level, i.e. the same strength the weakest game rumble gets.
static void motor_drive(int on) {
	int floor_pct, ceil_pct;
	VIB_levelRange(motor_level, &floor_pct, &ceil_pct);
	int pct = on ? floor_pct : 0;
#ifdef RUMBLE_VOLTAGE_PATH
	// tg5040 family: voltage-driven motor, Brick Pro capped (see platform.h)
	const char* device = getenv("DEVICE");
	int max_uv = (device && strcmp(device, "brickpro") == 0) ? RUMBLE_MAX_VOLTAGE_BRICKPRO : RUMBLE_MAX_VOLTAGE;
	putInt(RUMBLE_VOLTAGE_PATH, on ? RUMBLE_MIN_VOLTAGE + (int)((long long)(max_uv - RUMBLE_MIN_VOLTAGE) * pct / 100) : 0);
	putInt(RUMBLE_PATH, on ? 1 : 0);
#else
	// tg5050: PWM level drives the motor directly (no rumble GPIO exists)
	putInt(RUMBLE_LEVEL_PATH, (int)(0xFFFFLL * pct / 100));
#endif
}

static void shutdown_pulse(void) {
	if (!haptics_enabled)
		return;
	if (!motor_enabled) {
		log_msg("poweroff_next: motor switch off, skipping shutdown pulse\n");
		return;
	}

	log_msg("poweroff_next: shutdown-complete haptic pulse (strength level %d)\n", motor_level);
	motor_drive(1);
	struct timespec on = {.tv_sec = 0, .tv_nsec = SHUTDOWN_PULSE_MS * 1000000L};
	nanosleep(&on, NULL);
	motor_drive(0);
}

static void finalize_reboot(void) {
	sync();

	if (syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
				LINUX_REBOOT_CMD_RESTART, NULL) != 0) {
		log_msg("poweroff_next: syscall(SYS_reboot, RESTART) failed: %s\n", strerror(errno));
	}

	execlp("busybox", "busybox", "reboot", NULL);
	execlp("reboot", "reboot", NULL);

	reboot(RB_AUTOBOOT);
	log_msg("poweroff_next: All reboot methods failed: %s\n", strerror(errno));
}

static void finalize_poweroff(void) {
	sync();

	// Use the syscall directly with proper magic numbers
	// This is equivalent to kernel_power_off() in kernel space
	if (syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
				LINUX_REBOOT_CMD_POWER_OFF, NULL) != 0) {
		log_msg("poweroff_next: syscall(SYS_reboot, POWER_OFF) failed: %s\n", strerror(errno));
	}

	// Fallback to busybox/poweroff if syscall failed
	execlp("busybox", "busybox", "poweroff", NULL);
	execlp("poweroff", "poweroff", NULL);

	// Last resort - use the glibc wrapper
	reboot(RB_POWER_OFF);
	log_msg("poweroff_next: All poweroff methods failed: %s\n", strerror(errno));
}

// Anything still using the card after the kill sweep (a service respawned by
// init, for one): open files, working directory or executable on it.
static void kill_sdcard_users(void) {
	DIR* proc = opendir("/proc");
	if (!proc) {
		log_msg("poweroff_next: kill_sdcard_users: Failed to open /proc\n");
		return;
	}

	pid_t pid;
	while ((pid = next_other_pid(proc)) != 0) {
		char link[64];
		char target[PATH_MAX];
		bool uses_card = pid_has_open_file(pid, path_on_sdcard);
		snprintf(link, sizeof(link), "/proc/%d/cwd", (int)pid);
		uses_card = uses_card || (read_proc_link(link, target, sizeof(target)) && path_on_sdcard(target));
		snprintf(link, sizeof(link), "/proc/%d/exe", (int)pid);
		uses_card = uses_card || (read_proc_link(link, target, sizeof(target)) && path_on_sdcard(target));
		if (uses_card)
			kill(pid, SIGKILL);
	}

	closedir(proc);
}

// trimui_osdd's directory. On tg5050 with an exFAT card the overlay mounted
// there has the card's OSD tree as a layer, which keeps the card busy.
#define OSD_OVERLAY_PATH "/usr/trimui/osd"

// A real (not lazy) unmount, so the kernel writes the filesystem's clean
// state to the card before the power is cut: a FAT32 card otherwise stays
// marked "not properly unmounted". Call with every other process stopped.
// Returns false when the card stayed busy and was only detached; its data is
// on disk either way (the caller syncs before and after).
static bool unmount_sdcard(void) {
	int err = 0;
	struct timespec step = {.tv_sec = 0, .tv_nsec = 100000000}; // 100ms
	for (int attempt = 0; attempt < 15; ++attempt) {
		// The overlay goes first, on every attempt: a process killed a moment
		// ago can hold it (and the card) until it has finished exiting.
		umount2(OSD_OVERLAY_PATH, 0);

		// EINVAL / ENOENT: not a mount point, i.e. already unmounted
		if (umount2(sdcard_path, 0) == 0 || errno == EINVAL || errno == ENOENT) {
			log_msg("poweroff_next: %s unmounted (attempt %d)\n", sdcard_path, attempt + 1);
			return true;
		}
		err = errno;
		kill_sdcard_users();
		nanosleep(&step, NULL);
	}

	log_msg("poweroff_next: %s still busy (%s), detaching instead\n", sdcard_path, strerror(err));
	safe_umount(sdcard_path, MNT_DETACH);
	return false;
}

#ifdef HAS_AXP2202_POWEROFF
static int axp2202_write_reg(int fd, uint8_t reg, uint8_t value) {
	uint8_t buffer[2] = {reg, value};
	ssize_t bytes = write(fd, buffer, sizeof(buffer));
	int result = bytes == (ssize_t)sizeof(buffer) ? 0 : -1;
	if (result != 0)
		log_msg("poweroff_next: [DEBUG] axp2202_write_reg: Failed to write 0x%02x to reg 0x%02x\n", value, reg);
	return result;
}

static int execute_axp2202_poweroff(void) {
	int fd = open(I2C_DEVICE, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		log_msg("poweroff_next: open(I2C_DEVICE): %s\n", strerror(errno));
		return -1;
	}

	// Try normal I2C_SLAVE first, then force if busy
	if (ioctl(fd, I2C_SLAVE, AXP2202_ADDR) < 0) {
		log_msg("poweroff_next: ioctl(I2C_SLAVE) failed: %s, trying I2C_SLAVE_FORCE\n", strerror(errno));
		if (ioctl(fd, I2C_SLAVE_FORCE, AXP2202_ADDR) < 0) {
			log_msg("poweroff_next: ioctl(I2C_SLAVE_FORCE): %s\n", strerror(errno));
			close(fd);
			return -1;
		}
	}

	for (int reg = 0x40; reg <= 0x44; ++reg)
		axp2202_write_reg(fd, (uint8_t)reg, 0x00);

	for (int reg = 0x48; reg <= 0x4C; ++reg)
		axp2202_write_reg(fd, (uint8_t)reg, 0xFF);

	axp2202_write_reg(fd, 0x22, 0x0A);
	struct timespec wait = {.tv_sec = 0, .tv_nsec = 50000000};
	nanosleep(&wait, NULL);

	int ret = axp2202_write_reg(fd, 0x27, 0x01);
	close(fd);

	// A cut that works ends here. After an accepted write give it longer: the
	// caller then falls back to the kernel power-off, which can hang.
	struct timespec latch = {.tv_sec = ret == 0 ? 5 : 1, .tv_nsec = 0};
	nanosleep(&latch, NULL);

	return ret;
}
#endif // HAS_AXP2202_POWEROFF

// Stops every process, then unmounts the SD card for real. The order matters:
// a running process (its files, working directory or executable) keeps the
// mount busy, and apps get their SIGTERM, and time to save, before anything
// is taken away from them.
static void stop_processes_and_unmount(void) {
	sync();
	kill_all_processes();
	sync();
	swapoff_all();
	safe_umount("/etc/profile", MNT_FORCE);

	unmount_sdcard();

	// The unmount tells a FUSE helper to flush and exit; give it up to 2s,
	// then stop whatever is left (the helper, anything init respawned).
	wait_for_processes_gone(true, 40);
	kill_processes(SIGKILL, false);
	sync();
}

// The three settings this program needs, read straight from the settings file
// while the card is still mounted. Read-only on purpose: loading them through
// CFG_init could rewrite the file in the middle of a shutdown.
static bool debug_logging = false;
static bool protection_enabled = true;

static void read_settings(void) {
	char path[PATH_MAX];
	const char* shared = getenv("SHARED_USERDATA_PATH");
	if (!shared || !shared[0])
		shared = SDCARD_PATH "/.userdata/shared";
	snprintf(path, sizeof(path), "%s/minuisettings.txt", shared);

	debug_logging = settings_kv_int(path, "debugLogging", 0) != 0;
	protection_enabled = settings_kv_int(path, "powerOffProtection", 1) != 0;
	haptics_enabled = settings_kv_int(path, "haptics", 1) != 0;
}

// Started from the SD card (launch.sh and sleepmon find it in .system/bin),
// this program's own executable would keep the card mounted. Copy it to /tmp
// (RAM) and run that copy instead. On any failure, carry on in place: the
// card is then detached rather than unmounted, as it always used to be.
static void rerun_from_tmp(bool reboot_mode) {
	char exe[PATH_MAX];
	if (!read_proc_link("/proc/self/exe", exe, sizeof(exe)) || !path_on_sdcard(exe))
		return;

	char copy[64];
	snprintf(copy, sizeof(copy), "/tmp/poweroff_next.%d", (int)getpid());
	int in = open(exe, O_RDONLY | O_CLOEXEC);
	int out = open(copy, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0755);
	bool copied = in >= 0 && out >= 0;
	char buf[16384];
	ssize_t n = 0;
	while (copied && (n = read(in, buf, sizeof(buf))) > 0)
		copied = write(out, buf, (size_t)n) == n;
	copied = copied && n == 0;
	if (in >= 0)
		close(in);
	if (out >= 0)
		close(out);

	if (copied) {
		// launch.sh puts the card's lib folders first; the copy must load
		// its libraries from the rootfs or they pin the mount instead.
		unsetenv("LD_LIBRARY_PATH");
		unsetenv("LD_PRELOAD");
		execl(copy, "poweroff_next", reboot_mode ? "--reboot" : (char*)NULL, (char*)NULL);
	}
	unlink(copy);
}

// Working directory and stdio off the card: launch.sh runs from .system/bin,
// and its output may go to a log file there.
static void leave_sdcard(void) {
	if (chdir("/") != 0)
		log_msg("poweroff_next: chdir(/): %s\n", strerror(errno));

	for (int fd = 0; fd <= 2; ++fd) {
		char link[32];
		char target[PATH_MAX];
		snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
		if (!read_proc_link(link, target, sizeof(target)) || !path_on_sdcard(target))
			continue;
		int null_fd = open("/dev/null", O_RDWR);
		if (null_fd < 0)
			continue;
		dup2(null_fd, fd);
		if (null_fd > 2)
			close(null_fd);
	}
}

int main(int argc, char* argv[]) {
	bool reboot_mode = argc > 1 && strcmp(argv[1], "--reboot") == 0;

	// Block SIGTERM, SIGINT and SIGHUP so the kill sweep can't stop this process
	sigset_t block_set;
	sigemptyset(&block_set);
	sigaddset(&block_set, SIGTERM);
	sigaddset(&block_set, SIGINT);
	sigaddset(&block_set, SIGHUP);
	sigprocmask(SIG_BLOCK, &block_set, NULL);
	// stdout may be a pipe or terminal whose other end dies in the kill sweep
	signal(SIGPIPE, SIG_IGN);

	// Must happen before anything unmounts the SD card (realpath needs the
	// live symlink), and before anything compares a path against it.
	resolve_sdcard_path();

	rerun_from_tmp(reboot_mode);

	// Two instances would SIGKILL each other in the kill sweep and leave the
	// device on with nothing running. flock, not O_EXCL: the kernel drops the
	// lock if the holder dies, so a later attempt can still power off.
	int lock_fd = open("/tmp/poweroff_next.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK)
		return 0;

	read_settings();

	// Shutdown trace lives on the internal flash (/tmp is gone by the time
	// anyone could read it). Only write it when the Developer "Debug logging"
	// setting is on; otherwise every shutdown rewrites a file on the rootfs.
	if (debug_logging) {
		log_fp = fopen(LOG_FILE, "w");
		if (log_fp) {
			// Make unbuffered so we don't lose messages if we crash/poweroff
			setvbuf(log_fp, NULL, _IONBF, 0);
		}
	}

	read_motor_switch();
	leave_sdcard();

	log_msg("poweroff_next: [DEBUG] main: Power-off protection = %s\n", protection_enabled ? "enabled" : "disabled");

	stop_processes_and_unmount();
	if (reboot_mode) {
		finalize_reboot();
		return 0;
	}
	shutdown_pulse();

#ifdef HAS_AXP2202_POWEROFF
	// tg5040 with power-off protection: cut power at the PMIC directly — the
	// kernel poweroff path is what causes the "limbo bug" there. sync() above
	// is synchronous; a short settle before the cut is plenty.
	if (protection_enabled) {
		struct timespec pre_pmic_wait = {.tv_sec = 0, .tv_nsec = 100000000};
		nanosleep(&pre_pmic_wait, NULL);
		if (execute_axp2202_poweroff() == 0)
			log_msg("poweroff_next: the PMIC accepted the power-off but power is still on, using the kernel power-off.\n");
		else
			log_msg("poweroff_next: PMIC shutdown sequence failed, using the kernel power-off.\n");
	}
#endif

	// Everything else powers off through the reboot syscall (the same call
	// busybox poweroff ends in, minus its slow init teardown).
	finalize_poweroff();
	return 0;
}
