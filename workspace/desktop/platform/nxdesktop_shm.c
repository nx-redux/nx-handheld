// Desktop build: the frame and input-ring helpers on NXDSShared (see nxdesktop_shm.h).
// No SDL here, so the tests and shmprobe link it on its own.
#include "nxdesktop_shm.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

// the fields are shared between processes: they must not need a lock
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "32-bit atomics must be lock-free");
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2, "64-bit atomics must be lock-free");

bool NXDS_frameFits(int w, int h) {
	return w > 0 && h > 0 && w <= NXDS_MAX_W && (long)w * h <= (long)NXDS_MAX_W * NXDS_MAX_H;
}

void NXDS_publishFrame(NXDSShared* s, int w, int h) {
	if (!s || !NXDS_frameFits(w, h))
		return;
	atomic_store_explicit(&s->width, (uint32_t)w, memory_order_relaxed);
	atomic_store_explicit(&s->height, (uint32_t)h, memory_order_relaxed);
	atomic_fetch_add_explicit(&s->frame_seq, 1, memory_order_release);
}

void NXDS_writeFrame(NXDSShared* s, const uint32_t* px, int w, int h, int pitch) {
	if (!s || !px || !NXDS_frameFits(w, h) || pitch < w * 4)
		return;
	size_t row = (size_t)w * 4;
	if ((size_t)pitch == row) {
		memcpy(s->pixels, px, row * h);
	} else {
		const uint8_t* src = (const uint8_t*)px;
		for (int y = 0; y < h; y++)
			memcpy(s->pixels + (size_t)y * w, src + (size_t)y * pitch, row);
	}
	NXDS_publishFrame(s, w, h);
}

bool NXDS_popInput(NXDSShared* s, NXDSInputEvent* out) {
	uint32_t tail = atomic_load_explicit(&s->in_tail, memory_order_relaxed); // ours
	uint32_t head = atomic_load_explicit(&s->in_head, memory_order_acquire);
	if (head == tail)
		return false;
	*out = s->in_ring[tail % NXDS_RING];
	atomic_store_explicit(&s->in_tail, tail + 1, memory_order_release); // slot free again
	return true;
}

bool NXDS_pushInput(NXDSShared* s, NXDSInputEvent ev) {
	uint32_t head = atomic_load_explicit(&s->in_head, memory_order_relaxed); // ours
	uint32_t tail = atomic_load_explicit(&s->in_tail, memory_order_acquire);
	if (head - tail >= NXDS_RING)
		return false;
	s->in_ring[head % NXDS_RING] = ev;
	atomic_store_explicit(&s->in_head, head + 1, memory_order_release);
	return true;
}

size_t NXDS_sharedSize(void) {
	return sizeof(NXDSShared);
}

void NXDS_init(NXDSShared* s) {
	if (!s)
		return;
	memset(s, 0, sizeof(*s));
	s->magic = NXDS_MAGIC;
	s->version = NXDS_VERSION;
	atomic_thread_fence(memory_order_release);
}

NXDSShared* NXDS_create(const char* name) {
	if (!name || !*name) {
		errno = EINVAL;
		return NULL;
	}
	shm_unlink(name); // a stale object of a crashed app; macOS allows one ftruncate per object
	int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd < 0)
		return NULL;
	if (ftruncate(fd, (off_t)sizeof(NXDSShared)) != 0) {
		int e = errno;
		close(fd);
		shm_unlink(name);
		errno = e;
		return NULL;
	}
	void* p = mmap(NULL, sizeof(NXDSShared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	int e = errno;
	close(fd); // the mapping stays
	if (p == MAP_FAILED) {
		shm_unlink(name);
		errno = e;
		return NULL;
	}
	NXDS_init(p);
	return p;
}

void NXDS_destroy(NXDSShared* s, const char* name) {
	if (s)
		munmap(s, sizeof(NXDSShared));
	if (name && *name)
		shm_unlink(name);
}

bool NXDS_exists(const char* name) {
	int fd = shm_open(name, O_RDONLY, 0);
	if (fd < 0)
		return false;
	close(fd);
	return true;
}

uint64_t NXDS_loadFrame(const NXDSShared* s, uint32_t* w, uint32_t* h) {
	NXDSShared* m = (NXDSShared*)s; // atomic loads take non-const pointers on some libcs
	uint64_t seq = atomic_load_explicit(&m->frame_seq, memory_order_acquire);
	if (w)
		*w = atomic_load_explicit(&m->width, memory_order_relaxed);
	if (h)
		*h = atomic_load_explicit(&m->height, memory_order_relaxed);
	return seq;
}

uint64_t NXDS_copyFrame(const NXDSShared* s, uint32_t* dst, size_t dst_pixels, uint32_t* w, uint32_t* h) {
	NXDSShared* m = (NXDSShared*)s;
	uint32_t fw = 0, fh = 0;
	uint64_t seq = 0;
	for (int tries = 0; tries < 3; tries++) {
		seq = NXDS_loadFrame(s, &fw, &fh);
		if (seq == 0 || !NXDS_frameFits((int)fw, (int)fh) || (size_t)fw * fh > dst_pixels)
			return 0;
		memcpy(dst, m->pixels, (size_t)fw * fh * 4);
		atomic_thread_fence(memory_order_acquire);
		if (atomic_load_explicit(&m->frame_seq, memory_order_relaxed) == seq)
			break;
	}
	if (w)
		*w = fw;
	if (h)
		*h = fh;
	return seq;
}

int32_t NXDS_nextuiPid(const NXDSShared* s) {
	return atomic_load_explicit(&((NXDSShared*)s)->nextui_pid, memory_order_relaxed);
}

void NXDS_dropPendingInput(NXDSShared* s) {
	uint32_t head = atomic_load_explicit(&s->in_head, memory_order_relaxed);
	atomic_store_explicit(&s->in_tail, head, memory_order_release);
}
