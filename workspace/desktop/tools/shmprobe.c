// Desktop build dev/test tool: stands in for the desktop app's side of the shm.
//
//   shmprobe [--key <scancode>]... --out frame.ppm [--after after.ppm] [--timeout 5]
//
// Creates the shm (NXDESKTOP_SHM, default NXDS_NAME), waits up to --timeout seconds
// for nextui to publish a frame, writes it as a binary PPM (P6), then pushes each
// --key as a down + up pair and waits for nextui to take them (until the timeout).
// --after then writes the frame shown after the keys. The shm is unlinked on exit.
// Prints each frame's size and seq; exits 1 on a timeout or keys left in the ring.
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "nxdesktop_shm.h"

#define MAX_KEYS 64

static const char* shm_name;
static void unlink_shm(void) {
	if (shm_name)
		shm_unlink(shm_name);
}
static void on_signal(int sig) {
	unlink_shm();
	_exit(128 + sig);
}

static double now(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int usage(void) {
	fprintf(stderr, "usage: shmprobe [--key <scancode>]... --out frame.ppm [--after after.ppm] [--timeout 5]\n");
	return 2;
}

// the latest frame as a P6 PPM; 0 on success
static int write_ppm(NXDSShared* s, const char* path) {
	uint64_t seq = atomic_load_explicit(&s->frame_seq, memory_order_acquire);
	uint32_t w = atomic_load_explicit(&s->width, memory_order_relaxed);
	uint32_t h = atomic_load_explicit(&s->height, memory_order_relaxed);
	if (w == 0 || h == 0 || w > NXDS_MAX_W || (uint64_t)w * h > (uint64_t)NXDS_MAX_W * NXDS_MAX_H) {
		fprintf(stderr, "shmprobe: bad frame size %ux%u\n", w, h);
		return 1;
	}
	FILE* f = fopen(path, "wb");
	if (!f) {
		fprintf(stderr, "shmprobe: %s: %s\n", path, strerror(errno));
		return 1;
	}
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	uint32_t first = s->pixels[0];
	int one_colour = 1;
	for (uint32_t i = 0; i < w * h; i++) {
		uint32_t p = s->pixels[i];
		if (p != first)
			one_colour = 0;
		unsigned char rgb[3] = {(p >> 16) & 0xFF, (p >> 8) & 0xFF, p & 0xFF};
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
	printf("shmprobe: frame %ux%u seq %llu pid %d -> %s%s\n", w, h, (unsigned long long)seq,
		   atomic_load(&s->nextui_pid), path, one_colour ? " (all one colour)" : "");
	fflush(stdout);
	return 0;
}

int main(int argc, char** argv) {
	const char* out = NULL;
	const char* after = NULL;
	double timeout = 5;
	uint32_t keys[MAX_KEYS];
	int nkeys = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--out") && i + 1 < argc)
			out = argv[++i];
		else if (!strcmp(argv[i], "--after") && i + 1 < argc)
			after = argv[++i];
		else if (!strcmp(argv[i], "--timeout") && i + 1 < argc)
			timeout = atof(argv[++i]);
		else if (!strcmp(argv[i], "--key") && i + 1 < argc && nkeys < MAX_KEYS)
			keys[nkeys++] = (uint32_t)strtoul(argv[++i], NULL, 0);
		else
			return usage();
	}
	if (!out)
		return usage();

	shm_name = getenv("NXDESKTOP_SHM");
	if (!shm_name || !*shm_name)
		shm_name = NXDS_NAME;
	// a leftover object from a killed run: start fresh (macOS refuses a second
	// ftruncate on an existing shm object with EINVAL)
	shm_unlink(shm_name);
	int fd = shm_open(shm_name, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd < 0) {
		fprintf(stderr, "shmprobe: shm_open %s: %s\n", shm_name, strerror(errno));
		return 1;
	}
	atexit(unlink_shm);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	if (ftruncate(fd, sizeof(NXDSShared)) != 0) {
		fprintf(stderr, "shmprobe: ftruncate: %s\n", strerror(errno));
		return 1;
	}
	NXDSShared* s = mmap(NULL, sizeof(NXDSShared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (s == MAP_FAILED) {
		fprintf(stderr, "shmprobe: mmap: %s\n", strerror(errno));
		return 1;
	}
	s->version = NXDS_VERSION;
	atomic_thread_fence(memory_order_release);
	s->magic = NXDS_MAGIC; // last: nextui checks it on attach
	printf("shmprobe: created %s (%zu bytes), waiting for a frame\n", shm_name, sizeof(NXDSShared));
	fflush(stdout);

	double end = now() + timeout;
	uint64_t seq = 0;
	while ((seq = atomic_load_explicit(&s->frame_seq, memory_order_acquire)) == 0) {
		if (now() >= end) {
			fprintf(stderr, "shmprobe: no frame within %.1f s\n", timeout);
			return 1;
		}
		usleep(10000);
	}
	// let the first frames settle, then take the latest one
	usleep(500000);
	if (write_ppm(s, out))
		return 1;

	for (int i = 0; i < nkeys; i++) {
		NXDSInputEvent down = {keys[i], 1}, up = {keys[i], 0};
		while (!NXDS_pushInput(s, down) && now() < end)
			usleep(1000);
		usleep(100000); // a press nextui's 60 Hz loop sees as held for a few frames
		while (!NXDS_pushInput(s, up) && now() < end)
			usleep(1000);
		usleep(100000);
	}
	if (nkeys) {
		while (atomic_load(&s->in_tail) != atomic_load(&s->in_head) && now() < end)
			usleep(10000);
		uint32_t left = atomic_load(&s->in_head) - atomic_load(&s->in_tail);
		printf("shmprobe: pushed %d key events, %u not taken\n", nkeys * 2, left);
		if (left)
			return 1;
	}
	if (after) {
		usleep(500000); // the frames the keys led to
		if (write_ppm(s, after))
			return 1;
	}
	return 0;
}
