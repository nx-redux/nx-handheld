// Host test for msettings_shm.h (volume decoding, effective volume, idempotent save).
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>

#include "../msettings_shm.h"

#define DIR_ "/tmp/nx_fx_msettings_shm"

int main(void) {
	assert(system("rm -rf " DIR_ " && mkdir -p " DIR_) == 0);

	SettingsShm s;
	memset(&s, 0, sizeof(s));
	s.version = MSETTINGS_SHM_VERSION;
	s.speaker = 12;
	s.headphones = 7;
	s.fn_mode = 0;
	s.fn_volume = -1;

	assert(msettings_shm_effective_volume(&s, -1) == 12);
	s.jack = 1;
	assert(msettings_shm_effective_volume(&s, -1) == 7);
	s.jack = 0;
	s.audiosink = 1;
	assert(msettings_shm_effective_volume(&s, -1) == 7);
	s.fn_mode = 1;
	assert(msettings_shm_effective_volume(&s, -1) == 7); // fn_volume == no-change
	s.fn_volume = 0;
	assert(msettings_shm_effective_volume(&s, -1) == 0);

	assert(msettings_shm_decode_softvol(0, 20) == 20);
	assert(msettings_shm_decode_softvol(1, 20) == 0);
	assert(msettings_shm_decode_softvol(11, 20) == 10);
	assert(msettings_shm_decode_softvol(21, 20) == 20);
	assert(msettings_shm_decode_softvol(99, 20) == 20);

	// Saving the same values again leaves the file alone (its old mtime stays); a changed one is written
	assert(msettings_shm_save(&s, DIR_));
	struct timeval old[2] = {{1000, 0}, {1000, 0}};
	struct stat st;
	assert(utimes(DIR_ "/msettings.bin", old) == 0);
	assert(msettings_shm_save(&s, DIR_));
	assert(stat(DIR_ "/msettings.bin", &st) == 0 && st.st_mtime == 1000);
	s.speaker = 13;
	assert(msettings_shm_save(&s, DIR_));
	assert(stat(DIR_ "/msettings.bin", &st) == 0 && st.st_mtime != 1000);
	FILE* f = fopen(DIR_ "/msettings.bin", "rb");
	assert(f);
	SettingsShm loaded;
	assert(fread(&loaded, 1, sizeof(loaded), f) == sizeof(loaded));
	fclose(f);
	assert(memcmp(&loaded, &s, sizeof(s)) == 0);

	assert(system("rm -rf " DIR_) == 0);
	printf("test_msettings_shm: OK\n");
	return 0;
}
