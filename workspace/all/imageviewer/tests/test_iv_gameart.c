// Host unit test for iv_gameart.c: the "Use as Game Art" picker lists and the
// art install. Builds a small Roms tree under /tmp. Built with ASan by run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "iv_gameart.h"

static char root[64];
static char arcade_dir[128];
static char roms[128];

static void path(char* out, const char* rel) {
	snprintf(out, 512, "%s/%s", roms, rel);
}
static void mkd(const char* rel) {
	char p[512];
	path(p, rel);
	assert(mkdir(p, 0755) == 0);
}
static void put(const char* rel, const char* text) {
	char p[512];
	path(p, rel);
	FILE* f = fopen(p, "w");
	assert(f);
	fputs(text, f);
	fclose(f);
}
static bool there(const char* rel) {
	char p[512];
	path(p, rel);
	return access(p, F_OK) == 0;
}
static int row(const IvGameList* l, const char* label) {
	for (int i = 0; i < l->count; i++)
		if (strcmp(l->rows[i].label, label) == 0)
			return i;
	return -1;
}

static void build_tree(void) {
	snprintf(root, sizeof(root), "/tmp/nx_iv_gameart_XXXXXX");
	assert(mkdtemp(root));
	snprintf(roms, sizeof(roms), "%s/Roms", root);
	assert(mkdir(roms, 0755) == 0);
	snprintf(arcade_dir, sizeof(arcade_dir), "%s/arcade", root);
	assert(mkdir(arcade_dir, 0755) == 0);
	char t[256];
	snprintf(t, sizeof(t), "%s/FBN.txt", arcade_dir);
	FILE* f = fopen(t, "w");
	assert(f);
	fputs("mslug\tMetal Slug - Super Vehicle-001\nsf2\tStreet Fighter II\t(World 910522)\nneogeo\t.\n", f);
	fclose(f);
	IvGameArt_setArcadeDir(arcade_dir);
	mkd("Game Boy (GB)");
	put("Game Boy (GB)/Zelda (USA).gb", "rom");
	put("Game Boy (GB)/.hidden.gb", "rom");
	mkd("Game Boy (GB)/Hacks");
	put("Game Boy (GB)/Hacks/Hack.gb", "rom");
	mkd("Game Boy (GB)/.media");
	mkd("Sony PlayStation (PS)");
	mkd("Sony PlayStation (PS)/FF7");
	put("Sony PlayStation (PS)/FF7/FF7.m3u", "x");
	put("Sony PlayStation (PS)/FF7/FF7 (Disc 1).cue", "x");
	mkd("Sega Genesis (MD)");
	put("Sega Genesis (MD)/Sonic.md", "rom");
	mkd("Sega Genesis (GPGX)");
	put("Sega Genesis (GPGX)/Sonic.md", "rom");
	mkd("Empty (X)");
	put("Empty (X)/.keep", "");
	mkd("Arcade (FBN)");
	put("Arcade (FBN)/mslug.zip", "zip");
	put("Arcade (FBN)/sf2.zip", "zip");
	put("Arcade (FBN)/neogeo.zip", "zip");
	put("Arcade (FBN)/map.txt", "sf2.zip\tStreet Fighter II (mine)\n");
	put("Game Boy (GB)/map.txt", "Zelda (USA).gb\tLink's Awakening\nTetris.gb\t.hidden\n");
	put("Game Boy (GB)/Tetris.gb", "rom");
	mkd(".system");
	put(".system/x", "");
	put("map.txt", "");
}

static void test_consoles(void) {
	IvGameList l = {0};
	assert(IvGameArt_listConsoles(roms, &l));
	assert(l.count == 5);
	assert(row(&l, "Arcade") == 0);
	assert(row(&l, "Game Boy") == 1);
	assert(row(&l, "Sega Genesis (GPGX)") >= 0);
	assert(row(&l, "Sega Genesis (MD)") >= 0);
	assert(row(&l, "Sony PlayStation") == 4);
	assert(row(&l, "Empty") < 0);
	for (int i = 0; i < l.count; i++)
		assert(!l.rows[i].is_game);
	IvGameArt_free(&l);
	assert(l.rows == NULL && l.count == 0);
}

static void test_games(void) {
	char dir[512];
	IvGameList l = {0};
	path(dir, "Game Boy (GB)");
	assert(IvGameArt_listGames(dir, &l));
	assert(l.count == 2);														   // Tetris hidden by its "." alias
	assert(strcmp(l.rows[0].label, "Hacks") == 0 && !l.rows[0].is_game);		   // folders first
	assert(strcmp(l.rows[1].label, "Link's Awakening") == 0 && l.rows[1].is_game); // map.txt alias
	IvGameArt_free(&l);

	// map.txt alias beats the arcade table; the table names the rest; a BIOS set (title ".") is hidden
	path(dir, "Arcade (FBN)");
	assert(IvGameArt_listGames(dir, &l));
	assert(l.count == 2);
	assert(row(&l, "Metal Slug - Super Vehicle-001") >= 0);
	assert(row(&l, "Street Fighter II (mine)") >= 0);
	IvGameArt_free(&l);

	path(dir, "Sony PlayStation (PS)");
	assert(IvGameArt_listGames(dir, &l));
	assert(l.count == 1);
	assert(strcmp(l.rows[0].label, "FF7") == 0 && l.rows[0].is_game); // folder game
	IvGameArt_free(&l);
}

static void test_locate(void) {
	char rom[512], want_dir[512], want_row[512], dir[512], rowp[512];
	path(rom, "Game Boy (GB)/Hacks/Hack.gb");
	assert(IvGameArt_locate(rom, roms, dir, sizeof(dir), rowp, sizeof(rowp)));
	path(want_dir, "Game Boy (GB)/Hacks");
	assert(strcmp(dir, want_dir) == 0 && strcmp(rowp, rom) == 0);

	path(rom, "Sony PlayStation (PS)/FF7/FF7 (Disc 1).cue");
	assert(IvGameArt_locate(rom, roms, dir, sizeof(dir), rowp, sizeof(rowp)));
	path(want_dir, "Sony PlayStation (PS)");
	path(want_row, "Sony PlayStation (PS)/FF7");
	assert(strcmp(dir, want_dir) == 0 && strcmp(rowp, want_row) == 0);

	path(rom, "Game Boy (GB)/Gone.gb");
	assert(!IvGameArt_locate(rom, roms, dir, sizeof(dir), rowp, sizeof(rowp)));
	assert(!IvGameArt_locate("/elsewhere/x.gb", roms, dir, sizeof(dir), rowp, sizeof(rowp)));
}

static void test_target_base(void) {
	char game[512], base[512], want[512];
	path(game, "Game Boy (GB)/Zelda (USA).gb");
	assert(IvGameArt_targetBase(game, base, sizeof(base)));
	path(want, "Game Boy (GB)/.media/screenshot/Zelda (USA)");
	assert(strcmp(base, want) == 0);
	path(game, "Sony PlayStation (PS)/FF7");
	assert(IvGameArt_targetBase(game, base, sizeof(base)));
	path(want, "Sony PlayStation (PS)/.media/screenshot/FF7");
	assert(strcmp(base, want) == 0);
}

static int converts;
static bool fake_convert(const char* src, const char* dst_png) {
	(void)src;
	converts++;
	size_t n = strlen(dst_png);
	assert(n > 4 && strcmp(dst_png + n - 4, ".png") == 0);
	FILE* f = fopen(dst_png, "w");
	assert(f);
	fputs("png", f);
	fclose(f);
	return true;
}

static void test_install(void) {
	char game[512], base[512], src[512];
	path(game, "Game Boy (GB)/Zelda (USA).gb");
	assert(IvGameArt_targetBase(game, base, sizeof(base)));
	assert(!IvGameArt_hasArt(base));

	// first install creates .media/screenshot
	path(src, "shot.JPEG");
	put("shot.JPEG", "jpeg-bytes");
	assert(IvGameArt_install(src, base, fake_convert));
	assert(there("Game Boy (GB)/.media/screenshot/Zelda (USA).jpg"));
	assert(IvGameArt_hasArt(base));

	// a PNG replaces it, and the JPEG goes (else .png/.jpg order would pick the wrong one)
	put("shot.bmp", "bmp-bytes");
	path(src, "shot.bmp");
	assert(IvGameArt_install(src, base, fake_convert));
	assert(converts == 1);
	assert(there("Game Boy (GB)/.media/screenshot/Zelda (USA).png"));
	assert(!there("Game Boy (GB)/.media/screenshot/Zelda (USA).jpg"));

	// WebP copied as is; old PNG removed; no temp left behind
	put("shot.webp", "webp-bytes");
	path(src, "shot.webp");
	assert(IvGameArt_install(src, base, fake_convert));
	assert(there("Game Boy (GB)/.media/screenshot/Zelda (USA).webp"));
	assert(!there("Game Boy (GB)/.media/screenshot/Zelda (USA).png"));
	char cmd[700];
	snprintf(cmd, sizeof(cmd), "test -z \"$(ls -A '%s/Game Boy (GB)/.media/screenshot' | grep -v '^Zelda (USA).webp$')\"", roms);
	assert(system(cmd) == 0);
	assert(IvGameArt_hasArt(base));

	// unsupported source / missing source fail without touching the art
	put("notes.txt", "x");
	path(src, "notes.txt");
	assert(!IvGameArt_install(src, base, fake_convert));
	path(src, "missing.jpg");
	assert(!IvGameArt_install(src, base, fake_convert));
	assert(there("Game Boy (GB)/.media/screenshot/Zelda (USA).webp"));
}

int main(void) {
	build_tree();
	test_consoles();
	test_games();
	test_locate();
	test_target_base();
	test_install();
	char cmd[200];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
	assert(system(cmd) == 0);
	printf("test_iv_gameart: OK\n");
	return 0;
}
