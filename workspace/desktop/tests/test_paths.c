// make -C workspace/desktop test
// The pure path mapper of libnxdesktop_paths.dylib (nxdp_map), no interposing.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "nxdesktop_paths.h"

#define ROOT "/tmp/nxdesktop/42-1"

static void maps(const char* in, const char* want) {
	char out[1024];
	memset(out, 'x', sizeof(out));
	bool r = nxdp_map(ROOT, in, out, sizeof(out));
	if (!r || strcmp(out, want) != 0) {
		fprintf(stderr, "FAIL: %s -> %s (%s), want %s\n", in, r ? out : "(unchanged)", r ? "true" : "false", want);
		assert(0);
	}
}

static void unchanged(const char* in) {
	char out[1024] = "untouched";
	if (nxdp_map(ROOT, in, out, sizeof(out))) {
		fprintf(stderr, "FAIL: %s -> %s, want unchanged\n", in, out);
		assert(0);
	}
}

int main(void) {
	// the brief's cases
	maps("/tmp/next", ROOT "/tmp/next");
	maps("/tmp/nxdesktop/SDCARD/Roms/a", ROOT "/SDCARD/Roms/a");
	maps("/tmp/nxdesktop/SDCARD", ROOT "/SDCARD");
	unchanged(ROOT "/tmp/next");
	unchanged("/Users/x/a");
	unchanged("/tmpfoo");
	{
		char small[8] = "keep";
		assert(!nxdp_map(ROOT, "/tmp/next", small, sizeof(small)));
		// exactly one byte short of ROOT "/tmp/next" + NUL
		char just[sizeof(ROOT "/tmp/next") - 1];
		assert(!nxdp_map(ROOT, "/tmp/next", just, sizeof(just)));
		char fits[sizeof(ROOT "/tmp/next")];
		assert(nxdp_map(ROOT, "/tmp/next", fits, sizeof(fits)) && strcmp(fits, ROOT "/tmp/next") == 0);
	}

	// /tmp itself and its trailing-slash form
	maps("/tmp", ROOT "/tmp");
	maps("/tmp/", ROOT "/tmp/");
	maps("/tmp/nxdesktop/SDCARD/", ROOT "/SDCARD/");
	// /private/tmp is the same directory
	maps("/private/tmp/next", ROOT "/tmp/next");
	maps("/private/tmp", ROOT "/tmp");
	maps("/private/tmp/nxdesktop/SDCARD/Roms", ROOT "/SDCARD/Roms");
	unchanged("/private/tmpfoo");
	unchanged("/private/var/x");
	unchanged("/private" ROOT "/tmp/next"); // already the instance's, via /private
	// never mapped twice: the root itself and everything under it
	unchanged(ROOT);
	unchanged(ROOT "/");
	unchanged(ROOT "/SDCARD/Roms/a");
	// ...but only on a whole path component
	maps("/tmp/nxdesktop/42-10/x", ROOT "/tmp/nxdesktop/42-10/x");
	maps("/tmp/nxdesktop/42-1x", ROOT "/tmp/nxdesktop/42-1x");
	maps("/tmp/nxdesktop/SDCARDx", ROOT "/tmp/nxdesktop/SDCARDx");
	// another instance's dir is just another /tmp path
	maps("/tmp/nxdesktop/42-2/tmp/next", ROOT "/tmp/nxdesktop/42-2/tmp/next");
	maps("/tmp/nxdesktop", ROOT "/tmp/nxdesktop");
	// the device's SD mount point (settings_updater.c and others hardcode it) is the SD folder too
	maps("/mnt/SDCARD", ROOT "/SDCARD");
	maps("/mnt/SDCARD/", ROOT "/SDCARD/");
	maps("/mnt/SDCARD/.tmp_update.zip", ROOT "/SDCARD/.tmp_update.zip");
	maps("/mnt/SDCARD/.system/version.txt", ROOT "/SDCARD/.system/version.txt");
	unchanged("/mnt/SDCARDx");
	unchanged("/mnt/SDCARDx/a");
	unchanged("/mnt/sdcard/a");
	unchanged("/mnt");
	unchanged("/mnt/other");
	unchanged("/private/mnt/SDCARD/a");
	unchanged("mnt/SDCARD/a");
	// relative and other paths pass through
	unchanged("tmp/next");
	unchanged("./tmp/next");
	unchanged("");
	unchanged("/");
	unchanged("/var/tmp/x");
	unchanged("//tmp/next");
	// no root / bad input: never rewritten
	{
		char out[64];
		assert(!nxdp_map(NULL, "/tmp/next", out, sizeof(out)));
		assert(!nxdp_map("", "/tmp/next", out, sizeof(out)));
		assert(!nxdp_map(ROOT, NULL, out, sizeof(out)));
		assert(!nxdp_map(ROOT, "/tmp/next", NULL, 0));
	}
	// a root given with a trailing '/' or as /private/tmp/... behaves the same
	{
		char out[256];
		assert(nxdp_map(ROOT "/", "/tmp/next", out, sizeof(out)) && strcmp(out, ROOT "/tmp/next") == 0);
		assert(!nxdp_map(ROOT "/", ROOT "/tmp/next", out, sizeof(out)));
		assert(nxdp_map("/private" ROOT, "/tmp/next", out, sizeof(out)) && strcmp(out, ROOT "/tmp/next") == 0);
		assert(!nxdp_map("/private" ROOT, ROOT "/tmp/next", out, sizeof(out)));
	}

	// nxdp_unmap (readlink's targets): exactly the inverse on the instance's paths
	{
		char out[256], back[256];
		const char* ins[] = {"/tmp/next", "/tmp", "/tmp/nxdesktop/SDCARD", "/tmp/nxdesktop/SDCARD/Roms/a",
							 "/tmp/nxdesktop/42-2/x"};
		for (size_t i = 0; i < sizeof(ins) / sizeof(ins[0]); i++) {
			assert(nxdp_map(ROOT, ins[i], out, sizeof(out)));
			assert(nxdp_unmap(ROOT, out, back, sizeof(back)) && strcmp(back, ins[i]) == 0);
		}
		assert(nxdp_unmap(ROOT, "/private" ROOT "/tmp/next", back, sizeof(back)) && strcmp(back, "/tmp/next") == 0);
		assert(!nxdp_unmap(ROOT, ROOT, back, sizeof(back)));		  // the root itself: nothing to map back to
		assert(!nxdp_unmap(ROOT, ROOT "/other", back, sizeof(back))); // neither tmp nor SDCARD
		assert(!nxdp_unmap(ROOT, ROOT "/tmpx", back, sizeof(back)));
		assert(!nxdp_unmap(ROOT, "/tmp/next", back, sizeof(back))); // not the instance's
		assert(!nxdp_unmap(ROOT, "/usr/share/zoneinfo/UTC", back, sizeof(back)));
		assert(!nxdp_unmap(ROOT, ROOT "/SDCARD/Roms", back, 5)); // too small
		assert(!nxdp_unmap(NULL, ROOT "/tmp/x", back, sizeof(back)));
		// /mnt/SDCARD is one-way: its mapped form reads back as the desktop SDCARD_PATH
		assert(nxdp_map(ROOT, "/mnt/SDCARD/Roms", out, sizeof(out)));
		assert(nxdp_unmap(ROOT, out, back, sizeof(back)) && strcmp(back, "/tmp/nxdesktop/SDCARD/Roms") == 0);
	}

	printf("test_paths: ok\n");
	return 0;
}
