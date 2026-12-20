// Host unit test for shot_link.c: the hidden sidecar that ties a screenshot to
// the game it was taken in. Built with ASan by run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "shot_link.h"

static void put(const char* path, const char* text) {
	FILE* f = fopen(path, "w");
	assert(f);
	fputs(text, f);
	fclose(f);
}

static void test_sidecar_path(void) {
	char out[256];
	assert(ShotLink_sidecarPath("/a/b/SCR_1.jpg", out, sizeof(out)));
	assert(strcmp(out, "/a/b/.SCR_1.jpg.rom") == 0);
	assert(ShotLink_sidecarPath("SCR_2.jpg", out, sizeof(out)));
	assert(strcmp(out, ".SCR_2.jpg.rom") == 0);
	char tiny[8];
	assert(!ShotLink_sidecarPath("/a/b/SCR_1.jpg", tiny, sizeof(tiny)));
}

static bool rom_from(const char* cmd, const char* root, char* out, size_t size) {
	char path[] = "/tmp/nx_shot_cmd_XXXXXX";
	int fd = mkstemp(path);
	assert(fd >= 0);
	close(fd);
	put(path, cmd);
	bool ok = ShotLink_romFromCmdFile(path, root, out, size);
	unlink(path);
	return ok;
}

static void test_rom_from_cmd(void) {
	char out[512];
	assert(rom_from("'/x/launch.sh' '/R/GB/Link'\\''s.gb'", "/R", out, sizeof(out)));
	assert(strcmp(out, "/R/GB/Link's.gb") == 0);
	assert(!rom_from("'/T/Image Viewer.pak/launch.sh'", "/R", out, sizeof(out)));
	assert(!rom_from("'/x/launch.sh' '/Roms2/x.gb'", "/Roms", out, sizeof(out)));
	assert(!rom_from("'/x/launch.sh' '/R/'", "/R", out, sizeof(out)));
	assert(!rom_from("", "/R", out, sizeof(out)));
	char tiny[8];
	assert(!rom_from("'/x/launch.sh' '/R/GB/Zelda.gb'", "/R", tiny, sizeof(tiny)));
	assert(!ShotLink_romFromCmdFile("/nonexistent/next", "/R", out, sizeof(out)));
}

static void test_round_trip(void) {
	char dir[] = "/tmp/nx_shot_link_XXXXXX";
	assert(mkdtemp(dir));
	char img[256], img2[256], side[256], side2[256], out[512];
	snprintf(img, sizeof(img), "%s/SCR_1.jpg", dir);
	snprintf(img2, sizeof(img2), "%s/Title.jpg", dir);
	put(img, "jpg");

	assert(!ShotLink_read(img, out, sizeof(out))); // no sidecar yet
	assert(ShotLink_write(img, "/R/GB/Zelda.gb"));
	assert(ShotLink_read(img, out, sizeof(out)));
	assert(strcmp(out, "/R/GB/Zelda.gb") == 0);

	// a hand-edited sidecar with a newline still reads
	ShotLink_sidecarPath(img, side, sizeof(side));
	put(side, "/R/GB/Zelda.gb\r\n");
	assert(ShotLink_read(img, out, sizeof(out)));
	assert(strcmp(out, "/R/GB/Zelda.gb") == 0);
	put(side, "\n");
	assert(!ShotLink_read(img, out, sizeof(out))); // empty

	assert(ShotLink_write(img, "/R/GB/Zelda.gb"));
	ShotLink_rename(img, img2);
	ShotLink_sidecarPath(img2, side2, sizeof(side2));
	assert(access(side, F_OK) != 0);
	assert(access(side2, F_OK) == 0);
	assert(ShotLink_read(img2, out, sizeof(out)));

	ShotLink_remove(img2);
	assert(access(side2, F_OK) != 0);
	ShotLink_remove(img2); // nothing there: harmless
	// a leftover link at the new name doesn't attach to a picture without one
	assert(ShotLink_write(img2, "/R/GB/Old.gb"));
	ShotLink_rename(img, img2);
	assert(!ShotLink_read(img2, out, sizeof(out)));
	ShotLink_rename(img, img2); // nothing there: harmless

	unlink(img);
	rmdir(dir);
}

int main(void) {
	test_sidecar_path();
	test_rom_from_cmd();
	test_round_trip();
	printf("test_shot_link: OK\n");
	return 0;
}
