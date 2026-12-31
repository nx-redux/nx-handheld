/*
 * Host test for ma_save_write.c: the read-back of compressed saves, loading a
 * damaged save, and the copy kept of one. Needs libretro-common and zlib; see
 * run_tests.sh for the build.
 */
#include <signal.h>
#include <sys/resource.h>
#include "file_util.h"
#include "ma_save_write.h"
#include "streams/rzip_stream.h"

static int fails = 0;
#define CHECK(cond, msg)               \
	do {                               \
		if (cond) {                    \
			printf("PASS: %s\n", msg); \
		} else {                       \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		}                              \
	} while (0)

#define SIZE (200 * 1024) // more than one read-back chunk and one rzip chunk

static uint8_t save[SIZE + 1];
static uint8_t loaded[SIZE + 1];
static char dir[] = "/tmp/nx_save_write.XXXXXX";

static const char* in_dir(const char* name) {
	static char paths[4][128];
	static int next = 0;
	char* path = paths[next++ % 4];
	snprintf(path, sizeof(paths[0]), "%s/%s", dir, name);
	return path;
}

static void write_raw(const char* path, const void* data, size_t size) {
	FILE* f = fopen(path, "wb");
	if (!f || fwrite(data, 1, size, f) != size) {
		printf("cannot write %s\n", path);
		exit(1);
	}
	fclose(f);
}

static bool holds(const char* path, const void* data, size_t size) {
	long len = 0;
	char* got = allocFileCapped(path, 1 << 20, &len);
	bool same = got && (size_t)len == size && memcmp(got, data, size) == 0;
	free(got);
	return same;
}

// a file limit cuts the write short the way a full card does: the library's
// buffered data fails to reach the file as it closes
static int save_with_limit(const char* path, size_t size, rlim_t limit) {
	struct rlimit old, cut;
	fflush(stdout);
	getrlimit(RLIMIT_FSIZE, &old);
	cut = old;
	cut.rlim_cur = limit;
	setrlimit(RLIMIT_FSIZE, &cut);
	int ok = SaveWrite_file(path, save, size, 1);
	setrlimit(RLIMIT_FSIZE, &old);
	return ok;
}

static void test_verify(void) {
	const char* path = in_dir("verify.srm");
	CHECK(rzipstream_write_file(path, save, SIZE) && SaveWrite_verifyRzip(path, save, SIZE), "verify: good file");
	CHECK(!SaveWrite_verifyRzip(path, save, SIZE - 1), "verify: extra bytes");
	CHECK(!SaveWrite_verifyRzip(path, save, SIZE + 1), "verify: missing bytes");
	save[SIZE - 1] ^= 1;
	CHECK(!SaveWrite_verifyRzip(path, save, SIZE), "verify: different content");
	save[SIZE - 1] ^= 1;

	long len = 0;
	char* packed = allocFileCapped(path, 1 << 20, &len);
	write_raw(path, packed, (size_t)len - 10);
	CHECK(!SaveWrite_verifyRzip(path, save, SIZE), "verify: lost tail");
	write_raw(path, packed, 20);
	CHECK(!SaveWrite_verifyRzip(path, save, SIZE), "verify: bare header");
	free(packed);
	write_raw(path, "", 0);
	CHECK(!SaveWrite_verifyRzip(path, save, SIZE), "verify: empty file");
	write_raw(path, save, 19);
	CHECK(!SaveWrite_verifyRzip(path, save, 19), "verify: 19 raw bytes");
	CHECK(!SaveWrite_verifyRzip(in_dir("none.srm"), save, SIZE), "verify: no file");
}

static void test_file(void) {
	const char* path = in_dir("game.srm");
	const char* tmp = in_dir("game.srm.tmp");
	bool damaged;
	CHECK(SaveWrite_file(path, save, SIZE, 1) && SaveWrite_verifyRzip(path, save, SIZE), "write: compressed");
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == SIZE && !damaged && memcmp(loaded, save, SIZE) == 0, "load: compressed");
	CHECK(SaveWrite_file(path, save, SIZE, 0) && holds(path, save, SIZE), "write: raw");
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == SIZE && !damaged && memcmp(loaded, save, SIZE) == 0, "load: raw");

	write_raw(path, "old save", 8);
	CHECK(!save_with_limit(path, 8 * 1024, 0), "full card: reported");
	CHECK(holds(path, "old save", 8), "full card: old save kept");
	CHECK(access(tmp, F_OK) != 0, "full card: no temp file left");
}

static void test_damaged(void) {
	const char* path = in_dir("damaged.srm");
	bool damaged;
	unlink(path);
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == -1 && !damaged, "load: no save yet");
	write_raw(path, "", 0);
	SaveWrite_load(path, loaded, SIZE, &damaged);
	CHECK(!damaged, "load: empty file holds nothing to keep");
	write_raw(path, save, 100);
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == 100 && !damaged, "load: raw file shorter than the core's size");
	rzipstream_write_file(path, save, 100);
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == 100 && !damaged, "load: compressed file shorter than the core's size");
	CHECK(SaveWrite_load(path, loaded, 50, &damaged) == 50 && !damaged, "load: file longer than the core's size");

	rzipstream_write_file(path, save, SIZE);
	long len = 0;
	char* packed = allocFileCapped(path, 1 << 20, &len);
	write_raw(path, packed, (size_t)len - 10);
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == -1 && damaged, "load: cut compressed file is damaged");
	memset(packed + 8, 0, 12); // chunk and data size
	write_raw(path, packed, (size_t)len);
	CHECK(SaveWrite_load(path, loaded, SIZE, &damaged) == -1 && damaged, "load: broken header is damaged");
	free(packed);
}

static void test_keep_copy(void) {
	const char* path = in_dir("Game (USA).srm");
	const char* root = in_dir("userdata/save-backup");
	const char* copy = in_dir("userdata/save-backup/GBA/Game (USA).srm");
	write_raw(path, save, SIZE);
	CHECK(SaveWrite_keepCopy(path, root, "GBA") && holds(copy, save, SIZE), "copy: made at <root>/<tag>/<name>");
	write_raw(path, "newer", 5);
	CHECK(SaveWrite_keepCopy(path, root, "GBA") && holds(copy, "newer", 5), "copy: replaces an older one");
	unlink(path);
	CHECK(!SaveWrite_keepCopy(path, root, "GBA") && holds(copy, "newer", 5), "copy: failure keeps the older one");
}

static void test_move_aside(void) {
	const char* path = in_dir("Game (USA).st0");
	const char* root = in_dir("userdata/save-backup");
	const char* kept = in_dir("userdata/save-backup/FBN/Game (USA).st0");
	char moved[256];
	write_raw(path, save, SIZE);
	CHECK(SaveWrite_moveAside(path, root, "FBN", moved, sizeof(moved)) && !strcmp(moved, kept), "move: to <root>/<tag>/<name>");
	CHECK(holds(kept, save, SIZE) && access(path, F_OK) != 0, "move: whole, and gone from its place");
	CHECK(!SaveWrite_moveAside(path, root, "FBN", moved, sizeof(moved)) && holds(kept, save, SIZE), "move: no file, the older one stays");
	write_raw(path, "newer", 5);
	char tiny[8];
	CHECK(!SaveWrite_moveAside(path, root, "FBN", tiny, sizeof(tiny)) && holds(path, "newer", 5), "move: no room for the path, not moved");
	CHECK(SaveWrite_moveAside(path, root, "FBN", moved, sizeof(moved)) && holds(kept, "newer", 5), "move: replaces an older one");
}

int main(void) {
	signal(SIGXFSZ, SIG_IGN);
	uint32_t x = 1;
	for (int i = 0; i <= SIZE; i++) {
		x = x * 1103515245 + 12345;
		save[i] = (uint8_t)(x >> 16);
	}
	if (!mkdtemp(dir))
		return 1;

	test_verify();
	test_file();
	test_damaged();
	test_keep_copy();
	test_move_aside();

	char cmd[64];
	snprintf(cmd, sizeof(cmd), "rm -rf %s", dir);
	if (system(cmd) != 0)
		fails++;
	printf(fails ? "%d FAILED\n" : "all passed\n", fails);
	return fails ? 1 : 0;
}
