// Desktop build: frame export + input bridge (see desktop_bridge.h, nxdesktop_shm.h).
// Not force-included with nx_desktop.h, so SDL_RenderPresent/SDL_PollEvent here are
// the real SDL functions.
#include "desktop_bridge.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static NXDSShared* shared;
static int attach_tried;
static int log_input; // NXDESKTOP_BRIDGE_LOG=1: each injected key on stderr

NXDSShared* DesktopBridge_shared(void) {
	if (attach_tried)
		return shared;
	attach_tried = 1;
	const char* log = getenv("NXDESKTOP_BRIDGE_LOG");
	log_input = log && *log && *log != '0';

	const char* name = getenv("NXDESKTOP_SHM");
	if (!name || !*name)
		name = NXDS_NAME;
	int fd = shm_open(name, O_RDWR, 0);
	if (fd < 0)
		return NULL; // not under the app: plain SDL
	struct stat st;
	if (fstat(fd, &st) != 0 || st.st_size < (off_t)sizeof(NXDSShared)) {
		fprintf(stderr, "desktop bridge: shm %s is too small, not attached\n", name);
		close(fd);
		return NULL;
	}
	void* p = mmap(NULL, sizeof(NXDSShared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd); // the mapping stays
	if (p == MAP_FAILED) {
		fprintf(stderr, "desktop bridge: mmap of %s failed, not attached\n", name);
		return NULL;
	}
	NXDSShared* s = p;
	if (s->magic != NXDS_MAGIC || s->version != NXDS_VERSION) {
		fprintf(stderr, "desktop bridge: shm %s has magic %08x version %u, not attached\n", name, s->magic, s->version);
		munmap(p, sizeof(NXDSShared));
		return NULL;
	}
	atomic_store(&s->nextui_pid, (int32_t)getpid());
	fprintf(stderr, "desktop bridge: attached to %s\n", name);
	shared = s;
	return shared;
}

void DesktopBridge_present(SDL_Renderer* renderer) {
	NXDSShared* s = DesktopBridge_shared();
	int w = 0, h = 0;
	// read before the real present: the backbuffer is undefined after it
	if (s && renderer && SDL_GetRendererOutputSize(renderer, &w, &h) == 0 && NXDS_frameFits(w, h)) {
		if (SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, w * 4) == 0)
			NXDS_publishFrame(s, w, h);
	}
	SDL_RenderPresent(renderer);
	// Start the next frame from opaque black, as the device's GPU does (a Mali frame
	// does not load the last one): vid_compositor.c composites the UI texture, cleared
	// to transparent black, over whatever the backbuffer holds, and the software
	// renderer keeps the last frame there, so a UI that draws no opaque background
	// (settings and the other tools) would show every earlier frame through it.
	if (renderer && !SDL_GetRenderTarget(renderer)) {
		Uint8 r, g, b, a;
		SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
		SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
		SDL_RenderClear(renderer);
		SDL_SetRenderDrawColor(renderer, r, g, b, a);
	}
}

int DesktopBridge_pollEvent(SDL_Event* event) {
	NXDSShared* s = DesktopBridge_shared();
	if (s) {
		NXDSInputEvent in;
		while (NXDS_popInput(s, &in)) {
			SDL_Event key;
			SDL_zero(key);
			key.type = in.down ? SDL_KEYDOWN : SDL_KEYUP;
			key.key.timestamp = SDL_GetTicks();
			key.key.state = in.down ? SDL_PRESSED : SDL_RELEASED;
			key.key.repeat = 0;
			key.key.keysym.scancode = (SDL_Scancode)in.scancode;
			key.key.keysym.sym = SDL_GetKeyFromScancode((SDL_Scancode)in.scancode);
			if (log_input)
				fprintf(stderr, "desktop bridge: key scancode %u %s\n", in.scancode, in.down ? "down" : "up");
			SDL_PushEvent(&key);
		}
	}
	return SDL_PollEvent(event);
}
