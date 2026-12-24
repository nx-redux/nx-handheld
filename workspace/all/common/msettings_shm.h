#ifndef MSETTINGS_SHM_H
#define MSETTINGS_SHM_H

#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// Bare mirror of libmsettings' private Settings struct, for tools that read
// the shared-memory block or the persisted msettings.bin WITHOUT linking
// libmsettings (osdctl: cheap gets from OSD update scripts; poweroff_next:
// runs after every app is dead). Field order must match the platform's
// libmsettings/msettings.c Settings typedef, and MSETTINGS_SHM_VERSION its
// SETTINGS_VERSION. HAS_FAN selects the tg5050 layout (osdctl and
// poweroff_next Makefiles define it for that platform).
typedef struct {
	int version;
	int brightness;
	int colortemperature;
	int headphones;
	int speaker;
	int fn_mode;
	int contrast;
	int saturation;
	int exposure;
	int fn_brightness;
	int fn_colortemperature;
	int fn_contrast;
	int fn_saturation;
	int fn_exposure;
	int fn_volume;
	// fn_dpad_* and turbo_*: unused since the FN switch no longer drives input.
#ifndef HAS_FAN
	int fn_dpad_disabled;
	int fn_dpad_joystick;
#endif
	int turbo_a;
	int turbo_b;
	int turbo_x;
	int turbo_y;
	int turbo_l1;
	int turbo_l2;
	int turbo_r1;
	int turbo_r2;
	int rumble_off;		 // OSD motor switch; inverted so old files read as on
	int rumble_strength; // 0 Normal (default), 1 Light, 2 Strong (vib_levels.h)
	int game_volume;
	int music_volume;
	int speaker_mute; // OSD output mute, silences output only, independent of the FN switch
	int jack;
	int audiosink;
#ifdef HAS_FAN
	int fanSpeed;
#endif
} SettingsShm;

#ifdef HAS_FAN
#define MSETTINGS_SHM_VERSION 3
typedef char settings_shm_size_guard[(sizeof(SettingsShm) == 31 * sizeof(int)) ? 1 : -1];
#else
#define MSETTINGS_SHM_VERSION 12
typedef char settings_shm_size_guard[(sizeof(SettingsShm) == 32 * sizeof(int)) ? 1 : -1];
#endif

#define MSETTINGS_SHM_KEY "/SharedSettings"

static inline SettingsShm* msettings_shm_open_rw(void) {
	int fd = shm_open(MSETTINGS_SHM_KEY, O_RDWR, 0644);
	if (fd == -1)
		return NULL;
	SettingsShm* s = (SettingsShm*)mmap(NULL, sizeof(SettingsShm), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (s == MAP_FAILED)
		return NULL;
	return s;
}

static inline void msettings_shm_close(SettingsShm* s) {
	if (s)
		munmap(s, sizeof(SettingsShm));
}

static inline int msettings_shm_effective_volume(const SettingsShm* s, int fn_no_change) {
	if (!s)
		return 0;
	if (s->fn_mode && s->fn_volume != fn_no_change)
		return s->fn_volume;
	if (s->jack || s->audiosink != 0)
		return s->headphones;
	return s->speaker;
}

// Stored softvol values encode 0..20 as 1..21 so legacy zero-filled structs
// default to `fallback` (20).
static inline int msettings_shm_decode_softvol(int encoded, int fallback) {
	int v = encoded > 0 ? encoded - 1 : fallback;
	if (v < 0)
		v = 0;
	if (v > 20)
		v = 20;
	return v;
}

// Persist `s` to <userdata_dir>/msettings.bin, skipping the write+fsync when
// the existing file already holds identical bytes.
static inline bool msettings_shm_save(const SettingsShm* s, const char* userdata_dir) {
	if (!s || !userdata_dir || !userdata_dir[0])
		return false;
	char path[256];
	int n = snprintf(path, sizeof(path), "%s/msettings.bin", userdata_dir);
	if (n < 0 || (size_t)n >= sizeof(path))
		return false;
	int fd = open(path, O_CREAT | O_RDWR, 0644);
	if (fd < 0)
		return false;
	SettingsShm existing;
	ssize_t got = pread(fd, &existing, sizeof(existing), 0);
	if (got == (ssize_t)sizeof(existing) && memcmp(&existing, s, sizeof(existing)) == 0) {
		close(fd);
		return true;
	}
	bool ok = pwrite(fd, s, sizeof(SettingsShm), 0) == (ssize_t)sizeof(SettingsShm) && fsync(fd) == 0;
	if (close(fd) != 0)
		ok = false;
	return ok;
}

#endif
