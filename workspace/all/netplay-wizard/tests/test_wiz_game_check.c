// Host tests for the game file and BIOS check values (wiz_game_check.c): the
// same value for a file however it is packed, none where a value would mislead.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include "wiz_game_check.h"

static char dir[256];

static const char* at(const char* name) {
	static char path[4][512];
	static int next;
	next = (next + 1) % 4;
	snprintf(path[next], sizeof(path[next]), "%s/%s", dir, name);
	return path[next];
}

static void write_file(const char* name, const void* data, size_t len) {
	FILE* f = fopen(at(name), "wb");
	assert(f && fwrite(data, 1, len, f) == len && fclose(f) == 0);
}

static void put(FILE* f, uint32_t v, int bytes) {
	for (int i = 0; i < bytes; i++)
		fputc((int)(v >> (8 * i)) & 0xFF, f);
}

typedef struct {
	const char* name;
	const char* data;
} Entry;

// A stored zip; the reader only looks at its directory.
static void write_zip(const char* name, const Entry* entries, int count, const char* comment) {
	FILE* f = fopen(at(name), "wb");
	assert(f);
	uint32_t offsets[8];
	for (int i = 0; i < count; i++) {
		uint32_t len = (uint32_t)strlen(entries[i].data);
		offsets[i] = (uint32_t)ftell(f);
		put(f, 0x04034b50, 4);
		put(f, 20, 2);
		put(f, 0, 8);
		put(f, (uint32_t)crc32(0, (const Bytef*)entries[i].data, len), 4);
		put(f, len, 4);
		put(f, len, 4);
		put(f, (uint32_t)strlen(entries[i].name), 2);
		put(f, 0, 2);
		fputs(entries[i].name, f);
		fputs(entries[i].data, f);
	}
	uint32_t start = (uint32_t)ftell(f);
	for (int i = 0; i < count; i++) {
		uint32_t len = (uint32_t)strlen(entries[i].data);
		put(f, 0x02014b50, 4);
		put(f, 20, 2);
		put(f, 20, 2);
		put(f, 0, 8);
		put(f, (uint32_t)crc32(0, (const Bytef*)entries[i].data, len), 4);
		put(f, len, 4);
		put(f, len, 4);
		put(f, (uint32_t)strlen(entries[i].name), 2);
		put(f, 0, 4);
		put(f, 0, 4);
		put(f, 0, 4);
		put(f, offsets[i], 4);
		fputs(entries[i].name, f);
	}
	uint32_t end = (uint32_t)ftell(f);
	put(f, 0x06054b50, 4);
	put(f, 0, 4);
	put(f, (uint32_t)count, 2);
	put(f, (uint32_t)count, 2);
	put(f, end - start, 4);
	put(f, start, 4);
	put(f, (uint32_t)strlen(comment), 2);
	fputs(comment, f);
	assert(fclose(f) == 0);
}

static void expect_rom(const char* core, const char* file, const char* want) {
	char got[WIZ_ROM_CHECK_SIZE] = "x";
	bool ok = WizCheck_rom(core, at(file), got, sizeof(got));
	if (ok != (want[0] != '\0') || strcmp(got, want) != 0) {
		fprintf(stderr, "rom %s/%s: expected '%s', got '%s'\n", core, file, want, got);
		abort();
	}
}

static void expect_bios(const char* core, const char* file, const char* want) {
	char got[WIZ_BIOS_CHECK_SIZE] = "x";
	bool ok = WizCheck_bios(core, at(file), at("Bios"), got, sizeof(got));
	if (ok != (want[0] != '\0') || strcmp(got, want) != 0) {
		fprintf(stderr, "bios %s/%s: expected '%s', got '%s'\n", core, file, want, got);
		abort();
	}
}

static uint32_t crc_of(const char* text) {
	return (uint32_t)crc32(0, (const Bytef*)text, (uInt)strlen(text));
}

static void test_rom(void) {
	char want[16];

	// the CRC-32 check value every implementation agrees on is cbf43926
	write_file("a.sfc", "123456789", 9);
	expect_rom("snes9x", "a.sfc", "3926");
	write_zip("a.zip", (Entry[]){{"readme.txt", "hi"}, {"a.sfc", "123456789"}, {"__MACOSX/._a.sfc", "longer than the game"}}, 3, "");
	expect_rom("snes9x", "a.zip", "3926");
	write_zip("comment.ZIP", (Entry[]){{"a.sfc", "123456789"}}, 1, "a comment after the directory");
	expect_rom("snes9x", "comment.ZIP", "3926");
	write_file("b.sfc", "another version", 15);
	snprintf(want, sizeof(want), "%04x", (unsigned)(crc_of("another version") & 0xFFFF));
	expect_rom("snes9x", "b.sfc", want);

	// link cable games may be two versions; an arcade set's name is its version
	write_file("a.gb", "123456789", 9);
	expect_rom("gambatte", "a.gb", "");
	expect_rom("mgba", "a.gb", "");
	expect_rom("fbneo", "a.zip", "");
	// not the whole game, or not comparable with a .chd of the same disc
	write_file("d.cue", "123456789", 9);
	expect_rom("picodrive", "d.cue", "");
	write_zip("disc.zip", (Entry[]){{"d.iso", "123456789"}}, 1, "");
	expect_rom("picodrive", "disc.zip", "");
	write_file("a.7z", "123456789", 9);
	expect_rom("snes9x", "a.7z", "");
	// broken or missing files
	write_file("bad.zip", "PK not a zip, really not a zip", 30);
	expect_rom("snes9x", "bad.zip", "");
	write_file("empty.sfc", "", 0);
	expect_rom("snes9x", "empty.sfc", "");
	expect_rom("snes9x", "missing.sfc", "");

	// 64 MiB is read, more is not (a sparse file)
	assert(truncate((write_file("big.n64", "x", 1), at("big.n64")), 64L * 1024 * 1024 + 1) == 0);
	expect_rom("mupen64plus_next", "big.n64", "");

	uint8_t chd[124] = "MComprHD";
	chd[15] = 5;
	expect_rom("flycast", "missing.chd", "");
	write_file("raw.chd", chd, sizeof(chd));
	expect_rom("flycast", "raw.chd", ""); // no sum in the header
	chd[64] = 0xab;
	chd[65] = 0x0c;
	write_file("d.chd", chd, sizeof(chd));
	expect_rom("flycast", "d.chd", "ab0c");
	expect_rom("pcsx_rearmed", "d.chd", "ab0c");
	chd[15] = 4;
	write_file("old.chd", chd, sizeof(chd));
	expect_rom("flycast", "old.chd", "");
}

static void test_bios(void) {
	char want[16];
	unsigned us = crc_of("us bios") & 0xFF;
	unsigned us1 = crc_of("us bios model 1") & 0xFF;
	unsigned jp = crc_of("jp bios") & 0xFF;

	expect_bios("picodrive", "d.chd", ""); // no BIOS folder at all
	mkdir(at("Bios"), 0755);
	write_file("Bios/bios_CD_U.bin", "us bios", 7);
	write_file("Bios/bios_CD_J.bin", "jp bios", 7);
	snprintf(want, sizeof(want), "%02x--%02x", us, jp);
	expect_bios("picodrive", "d.chd", want);
	expect_bios("genesis_plus_gx", "d.cue", want);
	expect_bios("genesis_plus_gx", "a.sfc", ""); // a cartridge needs none

	// picodrive takes its other names first, zipped too; Genesis Plus GX knows one
	write_zip("Bios/us_scd1_9210.zip", (Entry[]){{"bios.bin", "us bios model 1"}}, 1, "");
	expect_bios("genesis_plus_gx", "d.cue", want);
	snprintf(want, sizeof(want), "%02x--%02x", us1, jp);
	expect_bios("picodrive", "d.chd", want);

	write_file("g.fds", "disk", 4);
	write_zip("g.zip", (Entry[]){{"g.fds", "disk"}}, 1, "");
	expect_bios("fceumm", "g.fds", "");
	static char fds[8192 + 16];
	memset(fds, 'f', sizeof(fds));
	write_file("Bios/disksys.rom", fds, sizeof(fds));
	snprintf(want, sizeof(want), "%06x", (unsigned)(crc32(0, (const Bytef*)fds, 8192) & 0xFFFFFF));
	expect_bios("fceumm", "g.fds", want);
	expect_bios("fceumm", "g.zip", want);
	expect_bios("fceumm", "a.sfc", "");

	// Neo Geo: the zip's files in any order, beside the game before the folder
	write_zip("mslug.zip", (Entry[]){{"201-p1.p1", "p"}, {"201-c1.c1", "c"}}, 2, "");
	write_zip("sf2.zip", (Entry[]){{"sf2e_30g.11e", "p"}, {"buf1", "b"}}, 2, "");
	expect_bios("fbneo", "mslug.zip", "");
	write_zip("Bios/neogeo.zip", (Entry[]){{"sp-s2.sp1", "one"}, {"sm1.sm1", "two"}}, 2, "");
	snprintf(want, sizeof(want), "%06x", (unsigned)((crc_of("one") + crc_of("two")) & 0xFFFFFF));
	expect_bios("fbneo", "mslug.zip", want);
	expect_bios("fbneo", "sf2.zip", "");
	write_zip("neogeo.zip", (Entry[]){{"sm1.sm1", "two"}, {"sp-s2.sp1", "one"}}, 2, "");
	unlink(at("Bios/neogeo.zip"));
	expect_bios("fbneo", "mslug.zip", want);

	expect_bios("snes9x", "a.sfc", "");
}

int main(void) {
	snprintf(dir, sizeof(dir), "%s/wiz_game_check.XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
	assert(mkdtemp(dir));
	test_rom();
	test_bios();
	char cmd[300];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
	assert(system(cmd) == 0);
	printf("wiz_game_check: OK\n");
	return 0;
}
