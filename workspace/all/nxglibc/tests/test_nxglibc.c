/*
 * Host-compiled unit test for nxglibc.c. Writes minimal ELF files (header,
 * program headers, interpreter string) into a temp tree, runs the walk and
 * checks which files changed. nxglibc.c is included whole with main renamed.
 * Build & run (from workspace/all/nxglibc):
 *   cc -std=gnu99 -Wall -Werror -fsanitize=address -g tests/test_nxglibc.c -o /tmp/t && /tmp/t
 */
#define main nxglibc_main
#include "../nxglibc.c"
#undef main

#include <assert.h>
#include <stdlib.h>

static char root[] = "/tmp/nx_test_nxglibc_XXXXXX";
static char outside[] = "/tmp/nx_test_nxglibc_out_XXXXXX"; // reached only via a symlink

static void put16(unsigned char* p, uint16_t v) {
	p[0] = v & 0xff;
	p[1] = v >> 8;
}

static void put32(unsigned char* p, uint32_t v) {
	for (int i = 0; i < 4; i++)
		p[i] = (v >> (8 * i)) & 0xff;
}

static void put64(unsigned char* p, uint64_t v) {
	for (int i = 0; i < 8; i++)
		p[i] = (v >> (8 * i)) & 0xff;
}

// A 256-byte ELF64 file: header, a PT_LOAD and (when interp is set) a
// PT_INTERP pointing at interp, stored at offset 176 the way ld lays it out.
static void write_elf(const char* name, uint8_t cls, uint16_t type, uint16_t machine, const char* interp) {
	unsigned char b[256] = {0};
	memcpy(b, "\177ELF", 4);
	b[4] = cls;
	b[5] = 1;
	b[6] = 1;
	put16(b + 16, type);
	put16(b + 18, machine);
	put64(b + 32, 64); // e_phoff
	put16(b + 52, 64);
	put16(b + 54, 56);
	put16(b + 56, interp ? 2 : 1);
	put32(b + 64, 1); // PT_LOAD
	if (interp) {
		unsigned char* ph = b + 64 + 56;
		put32(ph, 3); // PT_INTERP
		put64(ph + 8, 176);
		put64(ph + 32, strlen(interp) + 1);
		memcpy(b + 176, interp, strlen(interp) + 1);
	}
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", root, name);
	FILE* f = fopen(path, "wb");
	assert(f);
	assert(fwrite(b, 1, sizeof(b), f) == sizeof(b));
	fclose(f);
}

static void read_file(const char* name, unsigned char out[256]) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", root, name);
	FILE* f = fopen(path, "rb");
	assert(f);
	assert(fread(out, 1, 256, f) == 256);
	fclose(f);
}

static const char* interp_of(const char* name) {
	static unsigned char b[256];
	read_file(name, b);
	return (const char*)b + 176;
}

// Overwrites len bytes at off in a test file.
static void poke(const char* name, long off, const void* bytes, size_t len) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", root, name);
	FILE* f = fopen(path, "r+b");
	assert(f && fseek(f, off, SEEK_SET) == 0 && fwrite(bytes, 1, len, f) == len);
	fclose(f);
}

// Runs nxglibc with one PATH and returns what it printed, PATH prefix
// (root) removed from each line.
static const char* run(const char* path, int* status) {
	static char out[2048];
	char tmpl[] = "/tmp/nx_test_nxglibc_out_XXXXXX";
	int fd = mkstemp(tmpl);
	assert(fd >= 0);
	fflush(stdout);
	int saved = dup(1);
	dup2(fd, 1);
	char* argv[] = {"nxglibc", (char*)path, NULL};
	*status = nxglibc_main(2, argv);
	fflush(stdout);
	dup2(saved, 1);
	close(saved);
	FILE* f = fdopen(fd, "r");
	rewind(f);
	size_t n = 0;
	char line[1024];
	out[0] = 0;
	while (fgets(line, sizeof(line), f)) {
		const char* l = strncmp(line, root, strlen(root)) ? line : line + strlen(root) + 1;
		n += snprintf(out + n, sizeof(out) - n, "%s", l);
		assert(n < sizeof(out));
	}
	fclose(f);
	unlink(tmpl);
	return out;
}

// Lines of s, sorted, joined by spaces: readdir order is not fixed.
static const char* sorted(const char* s) {
	static char out[2048];
	char lines[32][256];
	int n = 0;
	for (const char* p = s; *p && n < 32;) {
		const char* e = strchr(p, '\n');
		size_t len = e ? (size_t)(e - p) : strlen(p);
		snprintf(lines[n++], sizeof(lines[0]), "%.*s", (int)len, p);
		p += len + (e != NULL);
	}
	qsort(lines, n, sizeof(lines[0]), (int (*)(const void*, const void*))strcmp);
	out[0] = 0;
	for (int i = 0; i < n; i++)
		snprintf(out + strlen(out), sizeof(out) - strlen(out), "%s%s", i ? " " : "", lines[i]);
	return out;
}

static void mkdir_in(const char* name) {
	char path[512];
	snprintf(path, sizeof(path), "%s/%s", root, name);
	assert(mkdir(path, 0755) == 0);
}

int main(void) {
	assert(mkdtemp(root));
	mkdir_in("bin");
	mkdir_in("bin/deep");

	write_elf("game.aarch64", 2, 2, 183, SYSTEM_INTERP);	// ET_EXEC
	write_elf("bin/pie.aarch64", 2, 3, 183, SYSTEM_INTERP); // PIE (ET_DYN)
	write_elf("bin/deep/tool", 2, 2, 183, SYSTEM_INTERP);	// nested
	write_elf("libfoo.so", 2, 3, 183, NULL);				// no interpreter
	write_elf("game.armhf", 1, 2, 40, "/lib/ld-linux-armhf.so.3");
	write_elf("game.x86_64", 2, 2, 62, SYSTEM_INTERP); // other machine
	write_elf("musl.aarch64", 2, 2, 183, "/lib/ld-musl-aarch64.so.1");
	// Malformed: interpreter past the end of the file, too many program
	// headers, program header entries too small, interpreter segment of
	// another size.
	unsigned char v[8];
	write_elf("bad_off", 2, 2, 183, SYSTEM_INTERP);
	put64(v, 1000);
	poke("bad_off", 64 + 56 + 8, v, 8);
	write_elf("bad_phnum", 2, 2, 183, SYSTEM_INTERP);
	put16(v, 65);
	poke("bad_phnum", 56, v, 2);
	write_elf("bad_phent", 2, 2, 183, SYSTEM_INTERP);
	put16(v, 32);
	poke("bad_phent", 54, v, 2);
	write_elf("bad_size", 2, 2, 183, SYSTEM_INTERP);
	put64(v, sizeof(SYSTEM_INTERP) + 4);
	poke("bad_size", 64 + 56 + 32, v, 8);
	{
		char path[512];
		assert(mkdtemp(outside));
		snprintf(path, sizeof(path), "%s/link", root);
		assert(symlink(outside, path) == 0);
		write_elf("link/outside", 2, 2, 183, SYSTEM_INTERP);
		snprintf(path, sizeof(path), "%s/notes.txt", root);
		FILE* f = fopen(path, "w");
		fputs("not an ELF file, but long enough to be read as one: 0123456789abcdef", f);
		fclose(f);
	}

	unsigned char before[256], after[256];
	read_file("libfoo.so", before);

	int status;
	char bin_dir[512];
	snprintf(bin_dir, sizeof(bin_dir), "%s/bin", root);
	// Only the folder given is walked; each executable now on the runtime is listed.
	assert(!strcmp(sorted(run(bin_dir, &status)), "bin/deep/tool bin/pie.aarch64") && status == 0);
	assert(!strcmp(interp_of("bin/pie.aarch64"), RUNTIME_INTERP));
	assert(!strcmp(interp_of("bin/deep/tool"), RUNTIME_INTERP));
	assert(!strcmp(interp_of("game.aarch64"), SYSTEM_INTERP));

	// Already patched ones are listed too.
	assert(!strcmp(sorted(run(root, &status)), "bin/deep/tool bin/pie.aarch64 game.aarch64") && status == 0);
	assert(!strcmp(interp_of("game.aarch64"), RUNTIME_INTERP));
	// The rest of the old path's space is NUL, the size is unchanged.
	unsigned char b[256];
	read_file("game.aarch64", b);
	for (size_t i = strlen(RUNTIME_INTERP); i < sizeof(SYSTEM_INTERP); i++)
		assert(b[176 + i] == 0);
	assert(b[176 + sizeof(SYSTEM_INTERP)] == 0);

	assert(!strcmp(interp_of("game.armhf"), "/lib/ld-linux-armhf.so.3"));
	assert(!strcmp(interp_of("game.x86_64"), SYSTEM_INTERP));
	assert(!strcmp(interp_of("musl.aarch64"), "/lib/ld-musl-aarch64.so.1"));
	assert(!strcmp(interp_of("link/outside"), SYSTEM_INTERP)); // symlink not followed
	assert(!strcmp(interp_of("bad_off"), SYSTEM_INTERP));
	assert(!strcmp(interp_of("bad_phnum"), SYSTEM_INTERP));
	assert(!strcmp(interp_of("bad_phent"), SYSTEM_INTERP));
	assert(!strcmp(interp_of("bad_size"), SYSTEM_INTERP));
	read_file("libfoo.so", after);
	assert(!memcmp(before, after, sizeof(before)));

	// A second run changes nothing.
	read_file("game.aarch64", before);
	run(root, &status);
	read_file("game.aarch64", after);
	assert(!memcmp(before, after, sizeof(before)));

	// A file PATH: an executable put back unpatched is patched again.
	char game[512];
	snprintf(game, sizeof(game), "%s/game.aarch64", root);
	write_elf("game.aarch64", 2, 2, 183, SYSTEM_INTERP);
	assert(!strcmp(run(game, &status), "game.aarch64\n") && status == 0);
	assert(!strcmp(interp_of("game.aarch64"), RUNTIME_INTERP));
	char lib[512];
	snprintf(lib, sizeof(lib), "%s/libfoo.so", root);
	assert(!strcmp(run(lib, &status), "") && status == 0);

	char missing[600];
	snprintf(missing, sizeof(missing), "%s/missing", root);
	run(missing, &status);
	assert(status == 1);
	char* none[] = {"nxglibc", NULL};
	assert(nxglibc_main(1, none) == 2);

	char cmd[600];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s' '%s'", root, outside);
	assert(system(cmd) == 0);
	printf("test_nxglibc: all passed\n");
	return 0;
}
