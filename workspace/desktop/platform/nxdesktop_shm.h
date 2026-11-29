// Desktop build: the shared memory between nextui and the NX Redux desktop app.
// Plain C (the Swift app imports it through -import-objc-header).
//
// The app creates the object (shm_open O_CREAT, ftruncate sizeof(NXDSShared), sets
// magic/version) and passes its name to nextui in NXDESKTOP_SHM. nextui attaches to
// it (desktop_bridge.c), writes each composed frame into pixels and reads the app's
// button events from in_ring.
//
// Frames: the writer stores the pixels, then width/height, then bumps frame_seq with
// release order; a reader that loads frame_seq with acquire order sees that frame's
// width/height/pixels. (One buffer: a reader copying while the next frame is written
// can see a torn frame, which the next frame_seq replaces.)
// Input: single producer (the app, in_head) and single consumer (nextui, in_tail).
// head/tail count events and wrap at 2^32; slot = index % NXDS_RING; full when
// head - tail == NXDS_RING.
#ifndef NXDESKTOP_SHM_H
#define NXDESKTOP_SHM_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NXDS_NAME "/nxdesktop" // default; runtime name = getenv("NXDESKTOP_SHM") ?: NXDS_NAME
#define NXDS_MAGIC 0x4E584453u
#define NXDS_VERSION 1
#define NXDS_MAX_W 1280
#define NXDS_MAX_H 720
#define NXDS_RING 256
typedef struct {
	uint32_t scancode;
	uint32_t down;
} NXDSInputEvent;
typedef struct {
	uint32_t magic, version;
	_Atomic uint32_t width, height; // of the last frame
	_Atomic uint64_t frame_seq;		// bumped after the pixels are written
	_Atomic int32_t nextui_pid;
	_Atomic uint32_t in_head; // written by app
	_Atomic uint32_t in_tail; // written by nextui
	NXDSInputEvent in_ring[NXDS_RING];
	uint32_t pixels[NXDS_MAX_W * NXDS_MAX_H]; // ARGB8888, row pitch = width*4
} NXDSShared;

// A frame fits when width <= NXDS_MAX_W and width*height <= NXDS_MAX_W*NXDS_MAX_H
// (so 1024x768 fits: its height is over NXDS_MAX_H, its pixel count is not).
bool NXDS_frameFits(int w, int h);
// Copy a w x h ARGB8888 frame (source row pitch in bytes) into s->pixels and publish
// it. A frame that does not fit, or a NULL px, is dropped (frame_seq unchanged).
void NXDS_writeFrame(NXDSShared* s, const uint32_t* px, int w, int h, int pitch);
// Publish a frame already written into s->pixels: width/height, then frame_seq.
void NXDS_publishFrame(NXDSShared* s, int w, int h);
// nextui's side: the oldest pending event; false when the ring is empty.
bool NXDS_popInput(NXDSShared* s, NXDSInputEvent* out);
// The app's side: false when the ring is full.
bool NXDS_pushInput(NXDSShared* s, NXDSInputEvent ev);

// ---- The app's side (Swift imports these: it cannot use the _Atomic fields, and
// shm_open is variadic) ----
size_t NXDS_sharedSize(void); // sizeof(NXDSShared)
// Zero *s and set magic/version (a fresh object, before nextui attaches).
void NXDS_init(NXDSShared* s);
// Create the named object for nextui to attach to: shm_unlink any stale object of
// that name, shm_open O_CREAT|O_EXCL 0600, ftruncate once to sizeof(NXDSShared),
// mmap, NXDS_init. NULL (errno set) on failure. NXDS_destroy unmaps and shm_unlinks.
NXDSShared* NXDS_create(const char* name);
void NXDS_destroy(NXDSShared* s, const char* name);
// Whether a shm object of that name exists (shm_open O_RDONLY succeeds).
bool NXDS_exists(const char* name);
// The last published frame's sequence number (acquire) and size; 0 = none yet.
uint64_t NXDS_loadFrame(const NXDSShared* s, uint32_t* w, uint32_t* h);
// Copy the last frame into dst (capacity dst_pixels), retrying (up to 3 times) when
// frame_seq moves during the copy. Returns its frame_seq (0 = none, or dst too
// small) and sets *w/*h.
uint64_t NXDS_copyFrame(const NXDSShared* s, uint32_t* dst, size_t dst_pixels, uint32_t* w, uint32_t* h);
int32_t NXDS_nextuiPid(const NXDSShared* s);
// Forget the pending input events (tail = head). Only while no nextui is attached.
void NXDS_dropPendingInput(NXDSShared* s);

#endif
