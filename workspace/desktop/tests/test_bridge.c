// make -C workspace/desktop test
// The shm frame/input helpers (nxdesktop_shm.c) on a calloc'd NXDSShared.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "nxdesktop_shm.h"

static uint32_t* make_frame(int w, int h, uint32_t first) {
	uint32_t* px = malloc((size_t)w * h * 4);
	for (int i = 0; i < w * h; i++)
		px[i] = 0xFF000000u | (uint32_t)i;
	px[0] = first;
	return px;
}

int main(void) {
	NXDSShared* s = calloc(1, sizeof(NXDSShared));
	assert(s);

	// 1024x768 (Brick)
	uint32_t* a = make_frame(1024, 768, 0xFF112233u);
	NXDS_writeFrame(s, a, 1024, 768, 1024 * 4);
	assert(atomic_load(&s->width) == 1024);
	assert(atomic_load(&s->height) == 768);
	assert(atomic_load(&s->frame_seq) == 1);
	assert(s->pixels[0] == 0xFF112233u);
	assert(s->pixels[1024 * 768 - 1] == a[1024 * 768 - 1]);

	// 1280x720 (Smart Pro S)
	uint32_t* b = make_frame(1280, 720, 0xFF445566u);
	NXDS_writeFrame(s, b, 1280, 720, 1280 * 4);
	assert(atomic_load(&s->width) == 1280);
	assert(atomic_load(&s->height) == 720);
	assert(atomic_load(&s->frame_seq) == 2);
	assert(s->pixels[0] == 0xFF445566u);
	assert(s->pixels[1280 * 720 - 1] == b[1280 * 720 - 1]);

	// a source pitch wider than the row: rows are packed to width*4 in the shm
	uint32_t* c = make_frame(8, 2, 0xFFABCDEFu); // read as 4x2 with an 8-pixel pitch
	NXDS_writeFrame(s, c, 4, 2, 8 * 4);
	assert(atomic_load(&s->width) == 4 && atomic_load(&s->frame_seq) == 3);
	assert(s->pixels[0] == 0xFFABCDEFu && s->pixels[4] == c[8]);

	// too wide: rejected, nothing published
	uint32_t* d = make_frame(1281, 1, 0xFF000001u);
	NXDS_writeFrame(s, d, 1281, 1, 1281 * 4);
	assert(atomic_load(&s->frame_seq) == 3);
	assert(atomic_load(&s->width) == 4);
	// more pixels than the buffer holds (1280x768), and empty frames: rejected too
	NXDS_writeFrame(s, b, 1280, 768, 1280 * 4);
	NXDS_writeFrame(s, b, 0, 720, 0);
	NXDS_writeFrame(s, NULL, 4, 4, 16);
	assert(atomic_load(&s->frame_seq) == 3);

	// input ring: FIFO, then empty
	NXDSInputEvent ev, out;
	for (uint32_t i = 0; i < 3; i++) {
		ev.scancode = 40 + i;
		ev.down = i & 1;
		assert(NXDS_pushInput(s, ev));
	}
	for (uint32_t i = 0; i < 3; i++) {
		assert(NXDS_popInput(s, &out));
		assert(out.scancode == 40 + i && out.down == (i & 1));
	}
	assert(!NXDS_popInput(s, &out));

	// full after NXDS_RING pushes; one pop frees one slot
	for (uint32_t i = 0; i < NXDS_RING; i++) {
		ev.scancode = i;
		ev.down = 1;
		assert(NXDS_pushInput(s, ev));
	}
	ev.scancode = 999;
	assert(!NXDS_pushInput(s, ev));
	assert(NXDS_popInput(s, &out) && out.scancode == 0);
	assert(NXDS_pushInput(s, ev));
	for (uint32_t i = 1; i < NXDS_RING; i++)
		assert(NXDS_popInput(s, &out) && out.scancode == i);
	assert(NXDS_popInput(s, &out) && out.scancode == 999);
	assert(!NXDS_popInput(s, &out));

	// head/tail wrap past UINT32_MAX
	atomic_store(&s->in_head, UINT32_MAX - 1);
	atomic_store(&s->in_tail, UINT32_MAX - 1);
	for (uint32_t i = 0; i < 4; i++) {
		ev.scancode = 7 + i;
		assert(NXDS_pushInput(s, ev));
	}
	for (uint32_t i = 0; i < 4; i++)
		assert(NXDS_popInput(s, &out) && out.scancode == 7 + i);
	assert(!NXDS_popInput(s, &out));

	// the app's accessors (Swift side)
	assert(NXDS_sharedSize() == sizeof(NXDSShared));
	NXDS_init(s);
	assert(s->magic == NXDS_MAGIC && s->version == NXDS_VERSION);
	uint32_t lw = 1, lh = 1;
	assert(NXDS_loadFrame(s, &lw, &lh) == 0 && lw == 0 && lh == 0);
	assert(NXDS_nextuiPid(s) == 0);
	NXDS_writeFrame(s, a, 1024, 768, 1024 * 4);
	assert(NXDS_loadFrame(s, &lw, &lh) == 1 && lw == 1024 && lh == 768);
	uint32_t* copy = malloc(1280 * 720 * 4);
	assert(NXDS_copyFrame(s, copy, 1024 * 768 - 1, &lw, &lh) == 0); // too small
	assert(NXDS_copyFrame(s, copy, 1280 * 720, &lw, &lh) == 1 && lw == 1024 && lh == 768);
	assert(memcmp(copy, a, 1024 * 768 * 4) == 0);
	ev.scancode = 5;
	assert(NXDS_pushInput(s, ev) && NXDS_pushInput(s, ev));
	NXDS_dropPendingInput(s);
	assert(!NXDS_popInput(s, &out));
	free(copy);

	// NXDS_create: fresh object even when a stale one of that name exists
	char name[32];
	snprintf(name, sizeof name, "/nxds-tb-%d", (int)getpid());
	NXDSShared* c1 = NXDS_create(name);
	assert(c1 && c1->magic == NXDS_MAGIC);
	NXDS_writeFrame(c1, b, 1280, 720, 1280 * 4);
	munmap(c1, sizeof(NXDSShared)); // "crash": the object stays
	NXDSShared* c2 = NXDS_create(name);
	assert(c2 && c2->magic == NXDS_MAGIC && NXDS_loadFrame(c2, &lw, &lh) == 0);
	int fd = shm_open(name, O_RDWR, 0);
	assert(fd >= 0 && NXDS_exists(name));
	close(fd);
	NXDS_destroy(c2, name);
	assert(shm_open(name, O_RDWR, 0) < 0 && !NXDS_exists(name));
	assert(NXDS_create("") == NULL);

	free(a);
	free(b);
	free(c);
	free(d);
	free(s);
	printf("test_bridge: ok\n");
	return 0;
}
