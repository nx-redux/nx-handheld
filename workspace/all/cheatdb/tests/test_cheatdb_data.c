#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "archive_util.h"
#include "card_space.h"
#include "cheatdb_data.h"

static int fails = 0;
#define CHECK(c, m)                  \
	do {                             \
		if (c)                       \
			printf("PASS: %s\n", m); \
		else {                       \
			printf("FAIL: %s\n", m); \
			fails++;                 \
		}                            \
	} while (0)

static void write_file(const char* path, const char* text) {
	FILE* f = fopen(path, "w");
	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static bool file_is(const char* path, const char* text) {
	char buf[64] = {0};
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	return n == strlen(text) && strcmp(buf, text) == 0;
}

int main(void) {
	CheatdbPaths p;
	Cheatdb_initPaths(&p);

	CHECK(!Cheatdb_installed(&p), "not installed when no manifest");

	// Measured: the most a fresh install has on the card, per cluster size.
	const struct {
		uint64_t cluster_kb, peak_mb;
	} measured[] = {{4, 313}, {32, 1025}, {64, 1863}, {128, 3560}, {256, 6950}};
	for (int i = 0; i < 5; i++)
		CHECK(Cheatdb_needBytes(&p, measured[i].cluster_kb * 1024) >= measured[i].peak_mb * 1000000,
			  "the space asked for covers the measured install");
	FILE* big = fopen(p.manifest, "w");
	for (int i = 0; i < 40000 && big; i++)
		fprintf(big, "%s\n", p.manifest); // any file that is there
	if (big)
		fclose(big);
	CHECK(Cheatdb_needBytes(&p, 128 * 1024) == (CHEATDB_ZIP_MB + CARD_SPACE_MARGIN_MB) * CARD_SPACE_MB,
		  "an update always needs room for the zip");
	big = fopen(p.manifest, "w");
	for (int i = 0; i < 1000 && big; i++)
		fprintf(big, "%s/GBA/never written %d.cht\n", p.cheats_dir, i);
	if (big)
		fclose(big);
	CHECK(Cheatdb_needBytes(&p, 128 * 1024) ==
			  card_need_bytes(CHEATDB_DATA_MB, CHEATDB_ZIP_MB, CHEATDB_FILES, 128 * 1024),
		  "listed files that are not on the card free no space");
	remove(p.manifest);

	// Install two mapped systems from the fixture zip (env CHEATDB_TEST_ZIP) into
	// their Cheats/<TAG> dirs: each folder's manifest lines first, then its files.
	char mkfix[2600];
	snprintf(mkfix, sizeof(mkfix),
			 "set -e; F='%s/fix'; mkdir -p \"$F/Nintendo - Game Boy\" \"$F/Nintendo - Game Boy Color\" "
			 "\"$F/Microsoft - MSX\" \"$F/Microsoft - MSX2\"; cd \"$F\"; "
			 "echo x >'Nintendo - Game Boy/Wario [J] [DMG-01] (GameShark).cht'; "
			 "echo x >'Nintendo - Game Boy/Tom & Jerry.cht'; echo x >'Nintendo - Game Boy/readme.txt'; "
			 "echo msx >'Microsoft - MSX/Both.cht'; echo msx2 >'Microsoft - MSX2/Both.cht'; "
			 "echo msx2 >'Microsoft - MSX2/Second.cht'; "
			 "echo x >'Nintendo - Game Boy Color/Zelda.cht'; zip -qr '%s' .; rm -rf \"$F\"",
			 p.state_dir, p.zip);
	CHECK(system(mkfix) == 0, "fixture zip extended");
	char dest[600];
	snprintf(dest, sizeof(dest), "%s/GBA", p.cheats_dir);
	CHECK(Cheatdb_appendManifest(&p, "Nintendo - Game Boy Advance", dest) == -1, "no archive list: manifest failure");
	CHECK(Cheatdb_listArchive(&p), "archive listed");
	CHECK(Cheatdb_appendManifest(&p, "Nintendo - Game Boy Advance", dest) == 0, "manifest written");
	CHECK(Cheatdb_totalCount(&p) == 1 && access(dest, F_OK) != 0, "a folder is listed before it is extracted");
	CHECK(Cheatdb_extractFolder(&p, "Nintendo - Game Boy Advance", dest) == 0, "folder extracted");
	CHECK(Cheatdb_appendManifest(&p, "No Such Folder", dest) == 0 && Cheatdb_extractFolder(&p, "No Such Folder", dest) == 0,
		  "folder missing from the archive: not a failure");
	CHECK(Cheatdb_extractFolder(&p, "Nintendo - Game Boy", p.zip) == -1, "destination is a file: failure");
	snprintf(dest, sizeof(dest), "%s/MD", p.cheats_dir);
	Cheatdb_appendManifest(&p, "Sega - Mega Drive - Genesis", dest);
	Cheatdb_extractFolder(&p, "Sega - Mega Drive - Genesis", dest);

	CHECK(Cheatdb_installed(&p), "installed after extract");
	CHECK(Cheatdb_totalCount(&p) == 2, "total count = 2 pack files");

	// Hand-made file present, NOT in the manifest.
	char handmade[700];
	snprintf(handmade, sizeof(handmade), "%s/GBA/MyHomebrew.cht", p.cheats_dir);
	write_file(handmade, "user cheat\n");

	// The names go to the manifest exactly as extracted; a folder's prefix twin
	// (Game Boy Color) and other files stay out.
	snprintf(dest, sizeof(dest), "%s/GB", p.cheats_dir);
	Cheatdb_appendManifest(&p, "Nintendo - Game Boy", dest);
	Cheatdb_extractFolder(&p, "Nintendo - Game Boy", dest);
	CHECK(Cheatdb_totalCount(&p) == 4, "only the folder's own .cht files are listed");
	FILE* mf = fopen(p.manifest, "r");
	char entry[700];
	int present = 0;
	while (mf && fgets(entry, sizeof(entry), mf)) {
		entry[strcspn(entry, "\n")] = '\0';
		present += access(entry, F_OK) == 0;
	}
	if (mf)
		fclose(mf);
	CHECK(present == 4, "listed names match the extracted files");

	const uint64_t kb128 = 128 * 1024;
	uint64_t fresh = card_need_bytes(CHEATDB_DATA_MB, CHEATDB_ZIP_MB, CHEATDB_FILES, kb128);
	CHECK(Cheatdb_needBytes(&p, kb128) == fresh - 4 * kb128, "an update counts the installed files' space as free");

	Cheatdb_writeDbVersion(&p, "Mon, 14 Sep 2026 18:05:15 GMT");
	char v[128] = {0};
	CHECK(Cheatdb_readDbVersion(&p, v, sizeof(v)) && strcmp(v, "Mon, 14 Sep 2026 18:05:15 GMT") == 0, "db version round-trips");

	Cheatdb_removeAll(&p);
	CHECK(!Cheatdb_installed(&p), "not installed after removeAll");
	CHECK(access(dest, F_OK) != 0, "removeAll leaves nothing of a fully listed folder");
	CHECK(file_is(handmade, "user cheat\n"), "hand-made cheat preserved by removeAll");

	// A hand-made cheat with a database file's name, on the card before the install.
	char same_name[700], beside[700];
	snprintf(same_name, sizeof(same_name), "%s/Tom & Jerry.cht", dest);
	snprintf(beside, sizeof(beside), "%s/Wario [J] [DMG-01] (GameShark).cht", dest);
	mkdir(dest, 0755);
	write_file(same_name, "user cheat\n");
	CHECK(Cheatdb_appendManifest(&p, "Nintendo - Game Boy", dest) == 0 && Cheatdb_totalCount(&p) == 1,
		  "hand-made cheat with a database name is not listed");
	CHECK(Cheatdb_extractFolder(&p, "Nintendo - Game Boy", dest) == 0, "keeping a file is not a failure");
	CHECK(file_is(same_name, "user cheat\n"), "hand-made cheat with a database name is not replaced");
	CHECK(file_is(beside, "x\n"), "the rest of its folder is extracted");
	Cheatdb_removeAll(&p);
	CHECK(file_is(same_name, "user cheat\n") && access(beside, F_OK) != 0,
		  "removeAll keeps the hand-made cheat and removes the rest");

	// Without keep_existing a file already there is replaced.
	CHECK(Archive_extractFlat(p.unzip, p.zip, dest, "Nintendo - Game Boy/*.cht", false, false) && file_is(same_name, "x\n"),
		  "extracting without keep_existing replaces a file");

	// Two archive folders with one destination and a name in both.
	char both[700];
	snprintf(dest, sizeof(dest), "%s/MSX", p.cheats_dir);
	snprintf(both, sizeof(both), "%s/Both.cht", dest);
	Cheatdb_appendManifest(&p, "Microsoft - MSX", dest);
	Cheatdb_extractFolder(&p, "Microsoft - MSX", dest);
	Cheatdb_appendManifest(&p, "Microsoft - MSX2", dest);
	Cheatdb_extractFolder(&p, "Microsoft - MSX2", dest);
	CHECK(Cheatdb_totalCount(&p) == 2, "a name in two folders with one destination is listed once");
	CHECK(file_is(both, "msx\n"), "the first folder's file is kept");
	Cheatdb_removeAll(&p);
	CHECK(access(dest, F_OK) != 0, "removeAll removes both folders' files");

	// A manifest naming more than 64 folders, plus a line longer than removeAll's 600-byte read
	// buffer whose tail is the path of a file that is not in the manifest.
	char sentinel[700];
	snprintf(sentinel, sizeof(sentinel), "%s/keep-me.cht", p.cheats_dir);
	FILE* f = fopen(sentinel, "w");
	if (f)
		fclose(f);
	FILE* man = fopen(p.manifest, "w");
	char path[700];
	for (int i = 0; i < 70 && man; i++) {
		snprintf(path, sizeof(path), "%s/T%02d", p.cheats_dir, i);
		mkdir(path, 0755);
		snprintf(path, sizeof(path), "%s/T%02d/x.cht", p.cheats_dir, i);
		f = fopen(path, "w");
		if (f)
			fclose(f);
		fprintf(man, "%s\n", path);
	}
	if (man) {
		char head[600];
		size_t pad = 599 - strlen(p.cheats_dir) - 1;
		memset(head, 'x', pad);
		head[pad] = '\0';
		fprintf(man, "%s/%s%s\n", p.cheats_dir, head, sentinel);
		fclose(man);
	}
	Cheatdb_removeAll(&p);
	int left = 0, dirs_left = 0;
	for (int i = 0; i < 70; i++) {
		snprintf(path, sizeof(path), "%s/T%02d/x.cht", p.cheats_dir, i);
		left += access(path, F_OK) == 0;
		snprintf(path, sizeof(path), "%s/T%02d", p.cheats_dir, i);
		dirs_left += access(path, F_OK) == 0;
		rmdir(path);
	}
	CHECK(left == 0, "removeAll removes every listed file past 64 folders");
	CHECK(dirs_left == 6, "removeAll prunes the first 64 folders and keeps the rest");
	CHECK(access(sentinel, F_OK) == 0, "tail of an over-long manifest line is not removed as a path");
	remove(sentinel);

	// Damaged lines: a non-cheat inside the cheats folder, and cheat-named files outside a console folder.
	char dir[600], other[700], outside[700];
	snprintf(dir, sizeof(dir), "%s/GBA", p.cheats_dir);
	mkdir(dir, 0755);
	snprintf(other, sizeof(other), "%s/GBA/notes.txt", p.cheats_dir);
	snprintf(outside, sizeof(outside), "%s/outside.cht", p.state_dir);
	const char* kept[] = {other, outside};
	man = fopen(p.manifest, "w");
	for (int i = 0; i < 2; i++) {
		f = fopen(kept[i], "w");
		if (f)
			fclose(f);
		if (man)
			fprintf(man, "%s\n", kept[i]);
	}
	if (man) {
		fprintf(man, "%s/GBA/../../.userdata/shared/xtras/outside.cht\n", p.cheats_dir);
		fclose(man);
	}
	Cheatdb_removeAll(&p);
	CHECK(access(other, F_OK) == 0 && access(outside, F_OK) == 0, "removeAll removes nothing but cheat files");
	remove(other);
	remove(outside);

	// mapping sanity
	CHECK(CHEATDB_MAP_COUNT == 33, "33 tag mappings");
	// one folder per console: a second core's tag has no copy of its own
	for (int i = 0; i < CHEATDB_MAP_COUNT; i++)
		CHECK(strcmp(CHEATDB_MAP[i].tag, "MGBA") && strcmp(CHEATDB_MAP[i].tag, "SUPA") &&
				  strcmp(CHEATDB_MAP[i].tag, "PSX") && strcmp(CHEATDB_MAP[i].tag, "GPGX"),
			  "no per-core copy (MGBA/SUPA/PSX/GPGX read their console's folder)");
	int msx = 0, msx2 = 0;
	for (int i = 0; i < CHEATDB_MAP_COUNT; i++)
		if (strcmp(CHEATDB_MAP[i].tag, "MSX") == 0) {
			msx |= strcmp(CHEATDB_MAP[i].folder, "Microsoft - MSX") == 0;
			msx2 |= strcmp(CHEATDB_MAP[i].folder, "Microsoft - MSX2") == 0;
		}
	CHECK(msx && msx2, "MSX -> Microsoft - MSX and Microsoft - MSX2 (the folders cheats.zip has)");
	const char* psp = NULL;
	for (int i = 0; i < CHEATDB_MAP_COUNT; i++)
		if (strcmp(CHEATDB_MAP[i].tag, "PSP") == 0)
			psp = CHEATDB_MAP[i].folder;
	CHECK(psp && strcmp(psp, "Sony - PlayStation Portable") == 0, "PSP -> Sony - PlayStation Portable");
	const char* wsc = NULL;
	for (int i = 0; i < CHEATDB_MAP_COUNT; i++)
		if (strcmp(CHEATDB_MAP[i].tag, "WSC") == 0)
			wsc = CHEATDB_MAP[i].folder;
	CHECK(wsc && strcmp(wsc, "Bandai - WonderSwan Color") == 0, "WSC -> Bandai - WonderSwan Color");

	// Last-Modified probe: TLS verified against the CA bundle when one is
	// given (the vendored wget needs --check-certificate=on, --ca-certificate
	// alone doesn't verify); no bundle, or one whose path holds a quote, keeps
	// the no-verification fallback. The wget shim logs each call's argv
	// (one line per call) to $WGET_ARGS_LOG.
	const char* log = getenv("WGET_ARGS_LOG");
	char lm[128], line[1024] = {0};
	if (log) {
		remove(log);
		int got = Cheatdb_remoteLastModified("/sd/.system/shared/ssl/ca-certificates.crt", lm, sizeof(lm));
		CHECK(got > 0 && strcmp(lm, "Mon, 14 Sep 2026 18:05:15 GMT") == 0, "Last-Modified parsed");
		FILE* lf = fopen(log, "r");
		if (lf && fgets(line, sizeof(line), lf)) {}
		if (lf)
			fclose(lf);
		CHECK(strstr(line, "--check-certificate=on --ca-certificate=/sd/.system/shared/ssl/ca-certificates.crt") &&
				  !strstr(line, "--no-check-certificate"),
			  "Last-Modified probe verifies TLS against the bundle");

		remove(log);
		Cheatdb_remoteLastModified(NULL, lm, sizeof(lm));
		line[0] = '\0';
		lf = fopen(log, "r");
		if (lf && fgets(line, sizeof(line), lf)) {}
		if (lf)
			fclose(lf);
		CHECK(strstr(line, "--no-check-certificate") && !strstr(line, "--check-certificate=on"),
			  "no bundle -> no-verification fallback");

		remove(log);
		Cheatdb_remoteLastModified("/sd/it's.crt", lm, sizeof(lm));
		line[0] = '\0';
		lf = fopen(log, "r");
		if (lf && fgets(line, sizeof(line), lf)) {}
		if (lf)
			fclose(lf);
		CHECK(strstr(line, "--no-check-certificate") != NULL, "bundle path with a quote is not spliced into the shell");
	} else {
		CHECK(0, "WGET_ARGS_LOG not set (run via scripts/tests/test-cheatdb-data.sh)");
	}

	printf(fails ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", fails);
	return fails ? 1 : 0;
}
