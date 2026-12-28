// ma_present.c - see ma_present.h.
#include "ma_present.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "gbalink.h"
#include "hwr_plat.h"
#include "ma_hwrender.h"
#include "ma_internal.h"

typedef struct {
	GFX_Renderer r;
	void* buf;
	size_t cap;
} Slot;

typedef struct {
	int slot;
	int sync_fd;
	unsigned gl_tex;
	unsigned w, h;
	GFX_Renderer r;
} VkPresentItem;

enum {
	PRESENT_MODE_SW = 0,
	PRESENT_MODE_VULKAN = 1,
};

static pthread_t thread;
static bool running;
static int present_mode = PRESENT_MODE_SW;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static pthread_mutex_t frame_mu = PTHREAD_MUTEX_INITIALIZER; // held around PLAT_GL_Swap
static Slot slots[2];
static int pending = -1;	// SW slot waiting to be presented
static int presenting = -1; // SW slot the thread is drawing

// Vulkan mode state (protected by mu)
static VkPresentItem vk_pending_item = {.slot = -1, .sync_fd = -1};
static VkPresentItem vk_active_item = {.slot = -1, .sync_fd = -1};
static int vk_pending_slot = -1;
static int vk_presenting_slot = -1;
static unsigned vk_present_count = 0;
static uint32_t* vk_hud_buf = NULL;
static size_t vk_hud_cap = 0;
static int vk_hud_w = 0, vk_hud_h = 0;
static int vk_hud_dirty = 0;

static bool stop_req;
static uint64_t last_submit_us;
static uint64_t vk_next_pace_us;

static uint64_t mono_us(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static void* present_main(void* arg) {
	(void)arg;
	PWR_pinHelperThread(); // minarch_cpu_affinity=big -> SLOW set (no-op otherwise)
	for (;;) {
		if (present_mode == PRESENT_MODE_VULKAN) {
			int do_hud = 0;
			pthread_mutex_lock(&mu);
			while (!stop_req && vk_pending_slot < 0)
				pthread_cond_wait(&cv, &mu);
			if (stop_req) {
				pthread_mutex_unlock(&mu);
				break;
			}
			vk_active_item = vk_pending_item;
			vk_pending_item.sync_fd = -1;
			vk_presenting_slot = vk_pending_slot;
			vk_pending_slot = -1;
			do_hud = vk_hud_dirty;
			vk_hud_dirty = 0;
			pthread_mutex_unlock(&mu);

			// When no GPU sync_fd is available (e.g. PowerVR), wait on the Vulkan copy
			// fence off the emulation thread before taking frame_mu.
			if (vk_active_item.sync_fd < 0)
				HWR_vulkanWaitSlot(vk_active_item.slot);

			pthread_mutex_lock(&frame_mu);
			PLAT_HWR_makeCurrent();
			if (vk_active_item.sync_fd >= 0) {
				// True GPU-to-GPU wait via EGL_ANDROID_native_fence_sync (Mali-G57).
				// PLAT_HWR_waitNativeFence takes ownership of vk_active_item.sync_fd; fall back
				// to CPU fence wait only if EGL failed to queue the sync.
				if (!PLAT_HWR_waitNativeFence(vk_active_item.sync_fd))
					HWR_vulkanWaitSlot(vk_active_item.slot);
				vk_active_item.sync_fd = -1;
			}
			if (do_hud) {
				pthread_mutex_lock(&mu); // size and buffer together: a dupe frame can store a new HUD meanwhile
				PLAT_HWR_setHud((vk_hud_w > 0 && vk_hud_h > 0) ? vk_hud_buf : NULL, vk_hud_w, vk_hud_h);
				pthread_mutex_unlock(&mu);
			}
			PLAT_HWR_setExternalFrame(vk_active_item.gl_tex, vk_active_item.w, vk_active_item.h, 0);
			vk_present_count++;
			if (ambient_mode && !fast_forward && (vk_present_count % 8) == 0) {
				static uint32_t vk_avg[32 * 32];
				if (PLAT_HWR_readAverage(vk_avg, 32, 32))
					GFX_setAmbientColor(vk_avg, 32, 32, 32 * sizeof(uint32_t), ambient_mode);
			}
			// vk_active_item is static so vid.blit stays valid after Present_stop()
			// when menu / save-state / quit captures call PLAT_GL_Swap().
			GFX_blitRenderer(&vk_active_item.r);
			PLAT_GL_Swap();
			pthread_mutex_unlock(&frame_mu);

			pthread_mutex_lock(&mu);
			vk_presenting_slot = -1;
			pthread_mutex_unlock(&mu);
			continue;
		}

		pthread_mutex_lock(&mu);
		while (!stop_req && pending < 0)
			pthread_cond_wait(&cv, &mu);
		if (stop_req) {
			pthread_mutex_unlock(&mu);
			break;
		}
		presenting = pending;
		pending = -1;
		pthread_mutex_unlock(&mu);

		pthread_mutex_lock(&frame_mu);
		GFX_blitRenderer(&slots[presenting].r);
		PLAT_GL_Swap();
		pthread_mutex_unlock(&frame_mu);

		pthread_mutex_lock(&mu);
		presenting = -1;
		pthread_mutex_unlock(&mu);
	}
	PLAT_GL_releaseCurrent(); // the main thread takes the context back
	return NULL;
}

static bool wanted_sw(void) {
	// Software video on the vsync-paced path only: GPU cores, core-fps and
	// emulated pacing, and fast-forward keep their own presenting.
	return !HWR_active() && !use_core_fps && !fast_forward && GBALink_lockstepFollowerBusy();
}

static bool wanted_vk(void) {
	return HWR_isVulkan() && HWR_vulkanThreadEnabled() && !fast_forward;
}

static void start_mode(int mode) {
	pending = presenting = -1;
	vk_pending_slot = vk_presenting_slot = -1;
	vk_pending_item.sync_fd = -1;
	vk_present_count = 0;
	stop_req = false;
	last_submit_us = 0;
	vk_next_pace_us = 0;
	present_mode = mode;
	PLAT_GL_releaseCurrent();
	if (pthread_create(&thread, NULL, present_main, NULL) != 0) {
		LOG_error("present: thread start failed\n");
		return;
	}
	running = true;
	LOG_info("present: started (%s)\n", mode == PRESENT_MODE_VULKAN ? "vulkan" : "follower link");
}

void Present_stop(void) {
	if (!running)
		return;
	pthread_mutex_lock(&mu);
	if (vk_pending_slot >= 0 && vk_pending_item.sync_fd >= 0) {
		close(vk_pending_item.sync_fd);
		vk_pending_item.sync_fd = -1;
	}
	stop_req = true;
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&mu);
	pthread_join(thread, NULL);
	running = false;
	vk_pending_slot = vk_presenting_slot = -1;
	vk_next_pace_us = 0;
	LOG_info("present: back on the main thread\n");
}

bool Present_update(void) {
	bool want = wanted_sw();
	if (want && (!running || present_mode != PRESENT_MODE_SW)) {
		if (running)
			Present_stop();
		start_mode(PRESENT_MODE_SW);
	} else if (!want && running && present_mode == PRESENT_MODE_SW) {
		Present_stop();
	}
	return running && present_mode == PRESENT_MODE_SW;
}

bool Present_updateVulkan(void) {
	bool want = wanted_vk();
	if (want && (!running || present_mode != PRESENT_MODE_VULKAN)) {
		if (running)
			Present_stop();
		start_mode(PRESENT_MODE_VULKAN);
	} else if (!want && running && present_mode == PRESENT_MODE_VULKAN) {
		Present_stop();
	}
	return running && present_mode == PRESENT_MODE_VULKAN;
}

void Present_getVulkanBusySlots(int* presenting_slot, int* pending_slot) {
	if (!running || present_mode != PRESENT_MODE_VULKAN) {
		if (presenting_slot)
			*presenting_slot = -1;
		if (pending_slot)
			*pending_slot = -1;
		return;
	}
	pthread_mutex_lock(&mu);
	if (presenting_slot)
		*presenting_slot = vk_presenting_slot;
	if (pending_slot)
		*pending_slot = vk_pending_slot;
	pthread_mutex_unlock(&mu);
}

// Called with mu held. The HUD goes with the next presented frame.
static void vk_storeHud(const void* hud_rgba, int hud_w, int hud_h) {
	if (hud_rgba && hud_w > 0 && hud_h > 0) {
		size_t need = (size_t)hud_w * (size_t)hud_h;
		if (vk_hud_cap < need) {
			uint32_t* tmp = realloc(vk_hud_buf, need * sizeof(uint32_t));
			if (tmp) {
				vk_hud_buf = tmp;
				vk_hud_cap = need;
			}
		}
		if (vk_hud_buf && vk_hud_cap >= need) {
			memcpy(vk_hud_buf, hud_rgba, need * sizeof(uint32_t));
			vk_hud_w = hud_w;
			vk_hud_h = hud_h;
			vk_hud_dirty = 1;
		}
	} else {
		vk_hud_w = vk_hud_h = 0;
		vk_hud_dirty = 1;
	}
}

void Present_submitVulkan(int slot, unsigned gl_tex, unsigned w, unsigned h, int sync_fd,
						  const GFX_Renderer* r, const void* hud_rgba, int hud_w, int hud_h, int hud_dirty) {
	if (slot >= 0 && gl_tex) {
		pthread_mutex_lock(&mu);
		if (vk_pending_slot >= 0 && vk_pending_item.sync_fd >= 0) {
			close(vk_pending_item.sync_fd);
			vk_pending_item.sync_fd = -1;
		}
		if (hud_dirty)
			vk_storeHud(hud_rgba, hud_w, hud_h);
		vk_pending_item.slot = slot;
		vk_pending_item.sync_fd = sync_fd;
		vk_pending_item.gl_tex = gl_tex;
		vk_pending_item.w = w;
		vk_pending_item.h = h;
		vk_pending_item.r = *r;
		vk_pending_slot = slot;
		pthread_cond_signal(&cv);
		pthread_mutex_unlock(&mu);
	} else {
		if (sync_fd >= 0)
			close(sync_fd);
		// a dupe frame: keep the HUD change (a one-shot clear is never re-sent)
		if (hud_dirty) {
			pthread_mutex_lock(&mu);
			vk_storeHud(hud_rgba, hud_w, hud_h);
			pthread_mutex_unlock(&mu);
		}
	}

	GFX_GL_noteFrame();

	// Soft-pace to core.fps so light scenes don't run uncapped, while heavy
	// frames that exceed the budget never sleep or wait on display vsync.
	double fps = core.fps > 0.0 ? core.fps : 60.0;
	uint64_t period_us = (uint64_t)(1000000.0 / fps);
	uint64_t now = mono_us();
	if (vk_next_pace_us == 0) {
		vk_next_pace_us = now + period_us;
	} else {
		if (now < vk_next_pace_us) {
			uint64_t rem = vk_next_pace_us - now;
			if (rem > 1500)
				usleep((useconds_t)(rem - 1000));
			while (mono_us() < vk_next_pace_us) {
				// short spin for sub-ms accuracy
			}
			now = mono_us();
		}
		vk_next_pace_us += period_us;
		// If behind by more than one frame, resync deadline to now so we don't burst later.
		if (now > vk_next_pace_us + period_us)
			vk_next_pace_us = now;
	}
}

void Present_submit(const GFX_Renderer* r) {
	size_t need = (size_t)r->src_p * (size_t)r->true_h;
	pthread_mutex_lock(&mu);
	int w = presenting == 0 ? 1 : presenting == 1 ? 0
							  : pending >= 0	  ? pending
												  : 0;
	Slot* s = &slots[w];
	if (s->cap < need) {
		void* b = realloc(s->buf, need);
		if (!b) {
			pthread_mutex_unlock(&mu);
			return; // frame dropped
		}
		s->buf = b;
		s->cap = need;
	}
	memcpy(s->buf, r->src, need);
	s->r = *r;
	s->r.src = s->buf;
	pending = w;
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&mu);

	GFX_GL_noteFrame(); // current_fps (audio ratio) follows the emulated rate

	// Runaway guard: the lockstep bound paces a busy follower; if the leader
	// goes quiet the follower would otherwise run unthrottled until the busy
	// window closes.
	uint64_t now = mono_us();
	uint64_t min_us = (uint64_t)(1000000.0 / ((core.fps > 0 ? core.fps : 60.0) * 1.25));
	if (last_submit_us && now - last_submit_us < min_us) {
		usleep((useconds_t)(min_us - (now - last_submit_us)));
		now = mono_us();
	}
	last_submit_us = now;
}

bool Present_lockFrameState(void) {
	if (!running)
		return true;
	return pthread_mutex_trylock(&frame_mu) == 0;
}

void Present_unlockFrameState(void) {
	if (running)
		pthread_mutex_unlock(&frame_mu);
}
