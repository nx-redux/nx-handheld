/*
 * nxglibc: point a PortMaster port's executables at the glibc 2.36 runtime.
 *
 *   nxglibc.elf PATH...
 *
 * Walks each PATH, a folder (not following symlinks) or a file, and rewrites
 * the ELF interpreter of every aarch64 executable that asks for the system
 * loader,
 * /lib/ld-linux-aarch64.so.1, to /tmp/nx_glibc/ld.so.1: the runtime's loader,
 * which finds the runtime's libc and libstdc++ before the firmware's (see
 * workspace/all/prebuilts/glibc.sh). The new path is shorter, so it is written
 * in place, NUL-padded; nothing else in the file changes. Shared libraries
 * (no interpreter), 32-bit and other-architecture files, and executables
 * already patched are left alone, so a second run changes nothing.
 *
 * The Ports launcher (pak/ports_launch.sh) runs it on ports whose port.json
 * asks for glibc 2.34 or later, before each launch. Prints every executable
 * that now uses the runtime, patched by this run or an earlier one: the
 * launcher keeps that list so later launches check only those files, not the
 * whole port. Exits 1 when a PATH cannot be read or a patch cannot be written.
 */
#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SYSTEM_INTERP "/lib/ld-linux-aarch64.so.1"
#define RUNTIME_INTERP "/tmp/nx_glibc/ld.so.1"

#define MAX_DEPTH 8
#define MAX_PHNUM 64

enum { PATCH_SKIPPED,
	   PATCH_DONE, // patched now or by an earlier run
	   PATCH_FAILED };

static uint16_t le16(const unsigned char* p) {
	return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t le32(const unsigned char* p) {
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const unsigned char* p) {
	return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32;
}

static int read_at(int fd, void* buf, size_t len, uint64_t off) {
	return pread(fd, buf, len, (off_t)off) == (ssize_t)len ? 0 : -1;
}

// Finds the PT_INTERP segment of a little-endian ELF64 aarch64 executable.
// Returns 0 with its file offset and size, -1 for anything else.
static int find_interp(int fd, uint64_t* off, uint64_t* size) {
	unsigned char eh[64];
	if (read_at(fd, eh, sizeof(eh), 0))
		return -1;
	if (memcmp(eh, "\177ELF", 4) || eh[4] != 2 /* ELFCLASS64 */ || eh[5] != 1 /* LSB */)
		return -1;
	uint16_t type = le16(eh + 16);
	if ((type != 2 /* ET_EXEC */ && type != 3 /* ET_DYN */) || le16(eh + 18) != 183 /* EM_AARCH64 */)
		return -1;
	uint64_t phoff = le64(eh + 32);
	uint16_t phentsize = le16(eh + 54);
	uint16_t phnum = le16(eh + 56);
	if (phentsize < 56 || phnum > MAX_PHNUM)
		return -1;
	for (uint16_t i = 0; i < phnum; i++) {
		unsigned char ph[56];
		if (read_at(fd, ph, sizeof(ph), phoff + (uint64_t)i * phentsize))
			return -1;
		if (le32(ph) == 3 /* PT_INTERP */) {
			*off = le64(ph + 8);
			*size = le64(ph + 32);
			return 0;
		}
	}
	return -1;
}

static int patch_file(const char* path) {
	int fd = open(path, O_RDONLY);
	if (fd < 0)
		return PATCH_SKIPPED;
	uint64_t off, size;
	char interp[sizeof(SYSTEM_INTERP)];
	char repl[sizeof(SYSTEM_INTERP)] = RUNTIME_INTERP; // the rest is NUL
	int ok = find_interp(fd, &off, &size) == 0 && size == sizeof(SYSTEM_INTERP) &&
			 read_at(fd, interp, sizeof(interp), off) == 0;
	close(fd);
	if (ok && memcmp(interp, repl, sizeof(repl)) == 0) {
		printf("%s\n", path);
		return PATCH_DONE;
	}
	if (!ok || memcmp(interp, SYSTEM_INTERP, sizeof(SYSTEM_INTERP)) != 0)
		return PATCH_SKIPPED;

	fd = open(path, O_WRONLY);
	if (fd < 0 || pwrite(fd, repl, sizeof(repl), (off_t)off) != (ssize_t)sizeof(repl)) {
		if (fd >= 0)
			close(fd);
		fprintf(stderr, "nxglibc: cannot patch %s\n", path);
		return PATCH_FAILED;
	}
	close(fd);
	printf("%s\n", path);
	return PATCH_DONE;
}

// Returns the number of files that could not be patched (or 1 when DIR
// itself cannot be read).
static int patch_dir(const char* dir, int depth) {
	DIR* d = opendir(dir);
	if (!d) {
		fprintf(stderr, "nxglibc: cannot open %s\n", dir);
		return 1;
	}
	int failed = 0;
	struct dirent* e;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		char path[4096];
		if (snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path))
			continue;
		struct stat st;
		if (lstat(path, &st))
			continue;
		if (S_ISDIR(st.st_mode)) {
			if (depth < MAX_DEPTH)
				failed += patch_dir(path, depth + 1);
		} else if (S_ISREG(st.st_mode) && st.st_size >= 64) {
			failed += patch_file(path) == PATCH_FAILED;
		}
	}
	closedir(d);
	return failed;
}

int main(int argc, char* argv[]) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s PATH...\n", argv[0]);
		return 2;
	}
	int failed = 0;
	for (int i = 1; i < argc; i++) {
		struct stat st;
		if (stat(argv[i], &st)) {
			fprintf(stderr, "nxglibc: cannot read %s\n", argv[i]);
			failed++;
		} else if (S_ISDIR(st.st_mode)) {
			failed += patch_dir(argv[i], 0);
		} else {
			failed += patch_file(argv[i]) == PATCH_FAILED;
		}
	}
	return failed ? 1 : 0;
}
