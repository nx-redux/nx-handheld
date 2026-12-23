// Host unit test for libgametimedb/next_cmd.h: recovering the ROM path from
// the single-quoted launch command in /tmp/next. Built with ASan by
// run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../../libgametimedb/next_cmd.h"

#define STR_MAX 256

static void check(const char* cmd, const char* want) {
	char got[STR_MAX];
	int ok = NextCmd_lastWord(cmd, got, sizeof(got));
	if (!ok || strcmp(got, want) != 0) {
		fprintf(stderr, "FAIL: cmd=[%s]\n  want=[%s]\n  got =[%s] (rc %d)\n", cmd, want, got, ok);
		assert(0);
	}
}

int main(void) {
	// An apostrophe in the title: escapeSingleQuotes turns ' into '\''.
	check("'/mnt/SDCARD/Emus/GB.pak/launch.sh' '/mnt/SDCARD/Roms/Game Boy (GB)/Link'\\''s Awakening.gb'",
		  "/mnt/SDCARD/Roms/Game Boy (GB)/Link's Awakening.gb");

	// Plain path, and the doubled-space folder from the GBC report.
	check("'/x/GBC.pak/launch.sh' '/mnt/SDCARD/Roms/Game Boy Color (GBC)/Pokemon - Crystal.gbc'",
		  "/mnt/SDCARD/Roms/Game Boy Color (GBC)/Pokemon - Crystal.gbc");
	check("'/x/GBC.pak/launch.sh' '/mnt/SDCARD/Roms/Game Boy Color  (GBC)/Pokemon  Crystal.gbc'",
		  "/mnt/SDCARD/Roms/Game Boy Color  (GBC)/Pokemon  Crystal.gbc");

	// Two apostrophes, and one at the very end of the name.
	check("'/x/l.sh' '/r/Tom'\\''s and Jerry'\\''s.gb'", "/r/Tom's and Jerry's.gb");
	check("'/x/l.sh' '/r/Rock'\\'''", "/r/Rock'");

	// A pak launch has a single word.
	check("'/mnt/SDCARD/Tools/tg5040/Files.pak/launch.sh'", "/mnt/SDCARD/Tools/tg5040/Files.pak/launch.sh");
	check("'/mnt/SDCARD/Tools/tg5040/Emulator Settings.pak/launch.sh'",
		  "/mnt/SDCARD/Tools/tg5040/Emulator Settings.pak/launch.sh");

	// Trailing newline / whitespace, tabs between words, unquoted words.
	check("'/x/l.sh' '/r/a.gb'\n", "/r/a.gb");
	check("'/x/l.sh'\t'/r/a.gb'  ", "/r/a.gb");
	check("/x/l.sh /r/plain.gb", "/r/plain.gb");
	check("/x/l.sh /r/back\\ slashed.gb", "/r/back slashed.gb");

	// Empty / blank command: nothing to look up.
	char got[STR_MAX];
	assert(NextCmd_lastWord("", got, sizeof(got)) == 0);
	assert(NextCmd_lastWord("   \n", got, sizeof(got)) == 0);
	assert(NextCmd_lastWord(NULL, got, sizeof(got)) == 0);

	// Output is truncated, never overrun (ASan would catch a write past 8).
	char tiny[8];
	assert(NextCmd_lastWord("'/x/l.sh' '/r/a-very-long-name.gb'", tiny, sizeof(tiny)) == 1);
	assert(strlen(tiny) == 7);

	// /tmp/next longer than STR_MAX: a deep folder plus apostrophes (each one
	// grows by 3 bytes in the command).
	{
		char rom[512];
		snprintf(rom, sizeof(rom), "/mnt/SDCARD/Roms/Game Boy Advance (GBA)/Collections/Nintendo/Spin-offs and Side Stories/%s/%s",
				 "Pokemon - Legends of the Pokemon World - Special Edition Vol. 1 (Japan) (Rev 2)",
				 "Pokemon's Mystery Dungeon - Red Rescue Team's Ultimate Edition (USA, Europe) (Rev 1).gba");
		assert(strlen(rom) > 255);
		char cmd[NEXT_CMD_MAX];
		size_t n = (size_t)snprintf(cmd, sizeof(cmd), "'/mnt/SDCARD/.system/tg5040/paks/Emus/GBA.pak/launch.sh' '");
		for (const char* p = rom; *p; p++)
			n += (size_t)snprintf(cmd + n, sizeof(cmd) - n, *p == '\'' ? "'\\''" : "%c", *p);
		snprintf(cmd + n, sizeof(cmd) - n, "'\n");
		char path[] = "/tmp/nx_test_next_cmd_XXXXXX";
		int fd = mkstemp(path);
		assert(fd >= 0);
		assert(write(fd, cmd, strlen(cmd)) == (ssize_t)strlen(cmd));
		close(fd);
		char out[512];
		assert(NextCmd_readRomPath(path, out, sizeof(out)) == 1);
		assert(strcmp(out, rom) == 0);
		// a path that does not fit is refused, not cut
		char small[64];
		assert(NextCmd_readRomPath(path, small, sizeof(small)) == 0);
		unlink(path);
		assert(NextCmd_readRomPath(path, out, sizeof(out)) == 0); // missing file
	}

	printf("test_next_cmd: all passed\n");
	return 0;
}
