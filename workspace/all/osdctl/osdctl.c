#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <errno.h>
#include "msettings.h"
#include "msettings_shm.h"
#include "proc_util.h"

#define SHM_KEY MSETTINGS_SHM_KEY

static void save_settings(SettingsShm* s) {
	const char* userdata = getenv("USERDATA_PATH");
	if (!userdata)
		userdata = "/mnt/SDCARD/.userdata/" PLATFORM;
	msettings_shm_save(s, userdata);
}

static void usage(void) {
	fprintf(stderr, "Usage: osdctl get <property>\n"
					"       osdctl set <property> <value>\n"
					"\n"
					"Properties:\n"
					"  volume      (0-20)\n"
					"  gamevolume  (0-20)\n"
					"  musicvolume (0-20)\n"
					"  brightness  (0-10)\n"
					"  fanspeed    (-3 to 100)\n"
					"  mute        (0-1) output mute, independent of the FN switch\n"
					"  rumble      (0-1) master motor switch\n"
					"  rumblestrength (0 normal, 1 light, 2 strong)\n"
					"  tiles       (get only) brightness, mute, rumble and, with a fan, fanspeed\n");
	exit(1);
}

int main(int argc, char* argv[]) {
	if (argc < 3)
		usage();

	const char* cmd = argv[1];
	const char* prop = argv[2];

	SettingsShm* s = msettings_shm_open_rw();
	if (!s) {
		fprintf(stderr, "osdctl: shared memory not available\n");
		return 1;
	}

	int settings_initialized = 0;
	if (strcmp(cmd, "set") == 0) {
		if (!getenv("USERDATA_PATH"))
			setenv("USERDATA_PATH", "/mnt/SDCARD/.userdata/" PLATFORM, 0);
		// Not InitSettings: its re-apply runs the codec at full scale for a
		// moment (a speaker pop) and resets the backlight (a flash) on every
		// OSD press. Only the one setting below is applied.
		InitSettingsNoApply();
		settings_initialized = 1;
	}

	if (strcmp(cmd, "get") == 0) {
		if (strcmp(prop, "volume") == 0)
			printf("%d\n", msettings_shm_effective_volume(s, SETTINGS_DEFAULT_FN_NO_CHANGE));
		else if (strcmp(prop, "gamevolume") == 0)
			printf("%d\n", msettings_shm_decode_softvol(s->game_volume, 20));
		else if (strcmp(prop, "musicvolume") == 0)
			printf("%d\n", msettings_shm_decode_softvol(s->music_volume, 20));
		else if (strcmp(prop, "brightness") == 0)
			printf("%d\n", s->brightness);
#ifdef HAS_FAN
		else if (strcmp(prop, "fanspeed") == 0)
			printf("%d\n", s->fanSpeed);
#endif
		else if (strcmp(prop, "mute") == 0)
			printf("%d\n", s->speaker_mute);
		else if (strcmp(prop, "rumble") == 0)
			printf("%d\n", !s->rumble_off);
		else if (strcmp(prop, "rumblestrength") == 0)
			printf("%d\n", s->rumble_strength);
		else if (strcmp(prop, "tiles") == 0) {
			// For the OSD's tile refresh: one process a round instead of four
			printf("%d %d %d", s->brightness, s->speaker_mute, !s->rumble_off);
#ifdef HAS_FAN
			printf(" %d", s->fanSpeed);
#endif
			printf("\n");
		} else
			usage();
	} else if (strcmp(cmd, "set") == 0) {
		if (argc < 4)
			usage();
		int value = atoi(argv[3]);
		if (strcmp(prop, "volume") == 0) {
			value = value < 0 ? 0 : (value > 20 ? 20 : value);
			// Update shm
			if (s->jack || s->audiosink != 0)
				s->headphones = value;
			else
				s->speaker = value;
			// Apply to hardware (silent while output-muted, but still stored)
			SetRawVolume(s->speaker_mute ? 0 : value * 5); // scaleVolume: 0-20 → 0-100
			save_settings(s);
		} else if (strcmp(prop, "gamevolume") == 0 || strcmp(prop, "musicvolume") == 0) {
			if (value < 0)
				value = 0;
			if (value > 20)
				value = 20;
			if (strcmp(prop, "gamevolume") == 0) {
				s->game_volume = value + 1;
				save_settings(s);
				// audiomon owns the route and applies the softvol control. The
				// signal wakes its bounded settings poll immediately.
				(void)proc_signal_all("audiomon.elf", SIGUSR1);
			} else {
				s->music_volume = value + 1;
				save_settings(s);
			}
		} else if (strcmp(prop, "brightness") == 0) {
			value = value < 0 ? 0 : (value > 10 ? 10 : value);
			s->brightness = value;
			// The device's own curve, as Settings and every app apply it
			SetRawBrightness(scaleBrightness(value));
			save_settings(s);
#ifdef HAS_FAN
		} else if (strcmp(prop, "fanspeed") == 0) {
			value = value < -3 ? -3 : (value > 100 ? 100 : value); // -1..-3 = auto modes
			s->fanSpeed = value;
			SetRawFanSpeed(value);
			save_settings(s);
#endif
		} else if (strcmp(prop, "mute") == 0) {
			// Pure output mute: silence output only, touch no display or input.
			s->speaker_mute = value ? 1 : 0;
			if (s->speaker_mute)
				SetRawVolume(0);
			else
				SetRawVolume((s->jack || s->audiosink != 0 ? s->headphones : s->speaker) * 5);
			save_settings(s);
		} else if (strcmp(prop, "rumble") == 0) {
			// Master motor switch: the VIB thread in every app reads it live
			// from shm, so a game that is rumbling stops within a tick.
			s->rumble_off = !value;
			save_settings(s);
		} else if (strcmp(prop, "rumblestrength") == 0) {
			s->rumble_strength = (value < 0 || value > 2) ? 0 : value;
			save_settings(s);
		} else {
			usage();
		}
	} else {
		usage();
	}

	if (settings_initialized)
		QuitSettings();
	msettings_shm_close(s);
	return 0;
}
