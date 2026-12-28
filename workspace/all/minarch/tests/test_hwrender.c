#include <stdio.h>
#include <string.h>
#include "ma_hwrender.h"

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

// --- PLAT_HWR_* stubs ---
static unsigned stub_fbo = 7, stub_create_w, stub_create_h, stub_setframe_w, stub_setframe_h;
static int stub_create_calls, stub_destroy_calls, stub_current_calls, stub_restore_calls, stub_setframe_flip = -1;
unsigned PLAT_HWR_create(unsigned w, unsigned h, int depth, int stencil) {
	(void)depth;
	(void)stencil;
	stub_create_calls++;
	stub_create_w = w;
	stub_create_h = h;
	return stub_fbo;
}
void PLAT_HWR_destroy(void) {
	stub_destroy_calls++;
}
void PLAT_HWR_makeCurrent(void) {
	stub_current_calls++;
}
void PLAT_HWR_setFrame(unsigned w, unsigned h, int flip) {
	stub_setframe_w = w;
	stub_setframe_h = h;
	stub_setframe_flip = flip;
}
void PLAT_HWR_restoreFrontendState(void) {
	stub_restore_calls++;
}
static int stub_prepare_calls;
void PLAT_HWR_prepareCoreFrame(void) {
	stub_prepare_calls++;
}
void* PLAT_HWR_getProcAddress(const char* sym) {
	(void)sym;
	return (void*)0x1234;
}
int PLAT_HWR_maxTextureSize(void) {
	return 4096;
}
static unsigned stub_resize_w, stub_resize_h;
static int stub_resize_calls, stub_resize_ok = 1;
int PLAT_HWR_resize(unsigned w, unsigned h) {
	stub_resize_calls++;
	stub_resize_w = w;
	stub_resize_h = h;
	return stub_resize_ok;
}

#ifdef NX_VULKAN_BRIDGE
// --- VKBridge_* stubs: the second build of this test (run_tests.sh) compiles
// ma_hwrender.c the way the devices do, with the Vulkan bridge ---
#include "ma_vulkan.h"
static bool stub_vk_enabled, stub_vk_init_ok = true, stub_vk_submit_ok = true;
static int stub_vk_init_calls;
static unsigned stub_vk_failed_copies;
bool VKBridge_enabled(void) {
	return stub_vk_enabled;
}
bool VKBridge_threadEnabled(void) {
	return false;
}
void VKBridge_setNegotiation(const void* iface) {
	(void)iface;
}
const void* VKBridge_getInterface(void) {
	return NULL;
}
bool VKBridge_init(void) {
	stub_vk_init_calls++;
	return stub_vk_init_ok;
}
void VKBridge_destroyResources(void) {
}
void VKBridge_shutdown(void) {
}
bool VKBridge_needsResize(unsigned w, unsigned h) {
	(void)w;
	(void)h;
	return false;
}
bool VKBridge_submitFrame(unsigned w, unsigned h) {
	(void)w;
	(void)h;
	return stub_vk_submit_ok;
}
unsigned VKBridge_failedCopies(void) {
	return stub_vk_failed_copies;
}
bool VKBridge_submitAsync(unsigned w, unsigned h, int busy_slot, int pending_slot,
						  int* out_slot, unsigned* out_gl_tex, int* out_sync_fd) {
	(void)w;
	(void)h;
	(void)busy_slot;
	(void)pending_slot;
	(void)out_slot;
	(void)out_gl_tex;
	(void)out_sync_fd;
	return stub_vk_submit_ok;
}
void VKBridge_waitSlot(int slot) {
	(void)slot;
}
void VKBridge_reset(void) {
}
#endif

// --- fake core callbacks ---
static int core_reset_calls, core_destroy_calls;
static void core_reset(void) {
	core_reset_calls++;
}
static void core_destroy(void) {
	core_destroy_calls++;
}

static struct retro_hw_render_callback make_cb(enum retro_hw_context_type t) {
	struct retro_hw_render_callback cb;
	memset(&cb, 0, sizeof(cb));
	cb.context_type = t;
	cb.context_reset = core_reset;
	cb.context_destroy = core_destroy;
	cb.depth = true;
	cb.stencil = true;
	cb.bottom_left_origin = true;
	return cb;
}

static void reset_all(void) {
	HWR_reset();
	stub_fbo = 7;
	stub_create_calls = stub_destroy_calls = stub_current_calls = stub_restore_calls = stub_prepare_calls = 0;
	stub_setframe_flip = -1;
	core_reset_calls = core_destroy_calls = 0;
#ifdef NX_VULKAN_BRIDGE
	stub_vk_enabled = false; // NX_HWR_VULKAN unset, as in a pak that does not export it
	stub_vk_init_ok = true;
	stub_vk_submit_ok = true;
	stub_vk_init_calls = 0;
	stub_vk_failed_copies = 0;
#endif
}

int main(void) {
	// 1. context acceptance
	CHECK(HWR_isSupportedContext(RETRO_HW_CONTEXT_OPENGLES2), "GLES2 accepted");
	CHECK(HWR_isSupportedContext(RETRO_HW_CONTEXT_OPENGLES3), "GLES3 accepted");
	CHECK(HWR_isSupportedContext(RETRO_HW_CONTEXT_OPENGLES_VERSION), "GLES_VERSION accepted");
	CHECK(!HWR_isSupportedContext(RETRO_HW_CONTEXT_VULKAN), "Vulkan refused");
	CHECK(!HWR_isSupportedContext(RETRO_HW_CONTEXT_OPENGL_CORE), "GL core refused");
	CHECK(!HWR_isSupportedContext(RETRO_HW_CONTEXT_OPENGL), "GL compat refused");
	CHECK(!HWR_isSupportedContext(RETRO_HW_CONTEXT_NONE), "NONE refused");

	// 2. Vulkan request is refused and leaves the path inactive
	reset_all();
	{
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		CHECK(!HWR_setCallback(&cb), "setCallback(Vulkan) returns false");
		HWR_contextReset(640, 480);
		CHECK(!HWR_active(), "Vulkan: inactive after reset");
		CHECK(core_reset_calls == 0, "Vulkan: core context_reset never called");
		CHECK(!HWR_contextFailed(), "Vulkan refused: not a failure (software path)");
	}

	// 3. GLES3 request fills frontend hooks; reset creates FBO then calls core
	reset_all();
	{
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		CHECK(HWR_setCallback(&cb), "setCallback(GLES3) returns true");
		CHECK(cb.get_current_framebuffer != NULL, "get_current_framebuffer filled");
		CHECK(cb.get_proc_address != NULL, "get_proc_address filled");
		CHECK(!HWR_active(), "not active before context reset");
		HWR_contextReset(640, 480);
		CHECK(HWR_active(), "active after context reset");
		CHECK(!HWR_contextFailed(), "success: not failed");
		CHECK(stub_create_calls == 1 && stub_create_w == 640 && stub_create_h == 480, "FBO created at max geometry");
		CHECK(core_reset_calls == 1, "core context_reset called once");
		CHECK(cb.get_current_framebuffer() == 7, "get_current_framebuffer returns FBO");
		CHECK(cb.get_proc_address("glDrawArrays") == (retro_proc_address_t)0x1234, "get_proc_address forwards");
	}

	// 4. FBO creation failure: core never told the context is ready
	reset_all();
	{
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		HWR_setCallback(&cb);
		stub_fbo = 0;
		HWR_contextReset(640, 480);
		CHECK(!HWR_active(), "FBO failure: inactive");
		CHECK(core_reset_calls == 0, "FBO failure: core context_reset not called");
		CHECK(HWR_contextFailed(), "FBO failure: reported as failed");
		CHECK(!HWR_contextFailedVulkan(), "FBO failure: not a Vulkan failure");
	}

	// 5. zero / oversized geometry
	reset_all();
	{
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		HWR_setCallback(&cb);
		HWR_contextReset(0, 0);
		CHECK(stub_create_w == 640 && stub_create_h == 480, "zero geometry falls back to 640x480");
		HWR_contextDestroy();
		HWR_setCallback(&cb);
		HWR_contextReset(8000, 3000);
		CHECK(stub_create_w == 4096 && stub_create_h == 3000, "geometry clamped to max texture size");
	}

	// 6. frame submit: valid FB blits with flip + restores state; NULL dupes; inactive ignores
	reset_all();
	{
		CHECK(!HWR_submitFrame(RETRO_HW_FRAME_BUFFER_VALID, 640, 480), "inactive: submit returns false");
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		CHECK(!HWR_submitFrame(NULL, 640, 480), "dupe before any frame: nothing to present");
		CHECK(HWR_submitFrame(RETRO_HW_FRAME_BUFFER_VALID, 320, 240), "valid frame presented");
		CHECK(stub_setframe_w == 320 && stub_setframe_h == 240 && stub_setframe_flip == 1, "blit 320x240 flipped");
		CHECK(stub_restore_calls == 1, "frontend state restored after blit");
		CHECK(HWR_submitFrame(NULL, 320, 240), "dupe after a frame re-presents");
		CHECK(stub_restore_calls == 2, "dupe also restores frontend state (core ran this frame)");
	}

	// 7. clamp + flip flag
	reset_all();
	{
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		cb.bottom_left_origin = false;
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		unsigned w = 1280, h = 960;
		HWR_clampFrame(&w, &h);
		CHECK(w == 640 && h == 480, "oversized frame clamped to FBO");
		CHECK(HWR_frameFlip() == 0, "top-left origin: no flip");
	}

	// 8. beforeRun makes the game context current only when active; destroy order
	reset_all();
	{
		HWR_beforeRun();
		HWR_makeCurrent();
		CHECK(stub_current_calls == 0, "inactive: beforeRun/makeCurrent are no-ops");
		CHECK(stub_prepare_calls == 0, "inactive: beforeRun leaves GL state alone");
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		HWR_beforeRun();
		CHECK(stub_current_calls >= 1, "active: beforeRun makes context current");
		CHECK(stub_prepare_calls == 1, "active: beforeRun hands the core a clean vertex state");
		int before = stub_current_calls;
		HWR_makeCurrent();
		CHECK(stub_current_calls == before + 1, "active: makeCurrent makes context current");
		HWR_contextDestroy();
		CHECK(core_destroy_calls == 1 && stub_destroy_calls == 1, "destroy: core then platform, once");
		CHECK(!HWR_active(), "inactive after destroy");
		HWR_contextDestroy();
		CHECK(core_destroy_calls == 1 && stub_destroy_calls == 1, "second destroy is a no-op");
	}

	// 9. grow-only FBO resize, clamped, failure keeps the old size
	reset_all();
	stub_resize_calls = 0;
	stub_resize_ok = 1;
	{
		CHECK(!HWR_growFramebuffer(854, 480), "inactive: no grow");
		CHECK(stub_resize_calls == 0, "inactive: resize never called");
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		CHECK(HWR_growFramebuffer(854, 480), "854x480 grows a 640x480 FBO");
		CHECK(stub_resize_w == 854 && stub_resize_h == 480, "resized to 854x480");
		unsigned w = 854, h = 480;
		HWR_clampFrame(&w, &h);
		CHECK(w == 854 && h == 480, "854x480 frame no longer clamped");
		int calls = stub_resize_calls;
		CHECK(!HWR_growFramebuffer(320, 240), "smaller request: no shrink");
		CHECK(!HWR_growFramebuffer(854, 480), "same size: no resize");
		CHECK(stub_resize_calls == calls, "no resize call for fit/shrink");
		CHECK(HWR_growFramebuffer(8000, 480), "oversized request grows");
		CHECK(stub_resize_w == 4096 && stub_resize_h == 480, "clamped to max texture size");
		stub_resize_ok = 0;
		CHECK(!HWR_growFramebuffer(4096, 2000), "resize failure returns false");
		w = 4096;
		h = 2000;
		HWR_clampFrame(&w, &h);
		CHECK(w == 4096 && h == 480, "failure keeps the old FBO size");
		stub_resize_ok = 1;
	}

#ifdef NX_VULKAN_BRIDGE
	// 10. Vulkan enabled (the pak exports NX_HWR_VULKAN=1) and the bridge cannot
	// start: failed, and the failure is Vulkan's, so the player is told to pick OpenGL
	reset_all();
	{
		stub_vk_enabled = true;
		stub_vk_init_ok = false;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		CHECK(HWR_setCallback(&cb), "Vulkan enabled: setCallback(Vulkan) returns true");
		HWR_contextReset(640, 480);
		CHECK(stub_vk_init_calls == 1, "bridge failure: the bridge was tried once");
		CHECK(!HWR_active(), "bridge failure: inactive");
		CHECK(core_reset_calls == 0, "bridge failure: core context_reset not called");
		CHECK(HWR_contextFailed(), "bridge failure: reported as failed");
		CHECK(HWR_contextFailedVulkan(), "bridge failure: reported as a Vulkan failure");
	}

	// 11. Vulkan enabled and the bridge starts
	reset_all();
	{
		stub_vk_enabled = true;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		CHECK(HWR_active() && HWR_isVulkan(), "bridge started: active on Vulkan");
		CHECK(core_reset_calls == 1, "bridge started: core context_reset called once");
		CHECK(!HWR_contextFailed() && !HWR_contextFailedVulkan(), "bridge started: no failure");
	}

	// 12. Vulkan enabled, but the core asks for OpenGL (the player picked OpenGL
	// in the emulator options): the GL path runs and the bridge is never started
	reset_all();
	{
		stub_vk_enabled = true;
		stub_vk_init_ok = false; // would fail if it were tried
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		CHECK(HWR_setCallback(&cb), "Vulkan enabled: setCallback(GLES3) still returns true");
		HWR_contextReset(640, 480);
		CHECK(stub_vk_init_calls == 0, "OpenGL picked: the bridge is not started");
		CHECK(HWR_active() && !HWR_isVulkan(), "OpenGL picked: active on GL");
		CHECK(stub_create_calls == 1 && core_reset_calls == 1, "OpenGL picked: FBO created, core told");
		CHECK(!HWR_contextFailed(), "OpenGL picked: no failure");
	}

	// 13. The bridge started but its copy of every frame fails and no frame was
	// ever shown (the shared buffers are made at the first frame): stalled once
	// enough copies in a row have failed, not before
	reset_all();
	{
		stub_vk_enabled = true;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		stub_vk_submit_ok = false;
		CHECK(!HWR_submitFrame(RETRO_HW_FRAME_BUFFER_VALID, 640, 480), "failed copy: nothing to present");
		stub_vk_failed_copies = HWR_VULKAN_STALL_COPIES - 1;
		CHECK(!HWR_vulkanStalled(), "one short of the limit: not stalled yet");
		stub_vk_failed_copies = HWR_VULKAN_STALL_COPIES;
		CHECK(HWR_vulkanStalled(), "limit reached with no frame ever shown: stalled");
	}

	// 14. A bridge that has shown a frame is never reported as stalled, however
	// many copies fail later (a mid-game hiccup must not end the game)
	reset_all();
	{
		stub_vk_enabled = true;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		CHECK(HWR_submitFrame(RETRO_HW_FRAME_BUFFER_VALID, 640, 480), "first frame shown");
		stub_vk_submit_ok = false;
		stub_vk_failed_copies = HWR_VULKAN_STALL_COPIES * 10;
		CHECK(!HWR_vulkanStalled(), "after a shown frame: failures do not stall");
	}

	// 15. The same when the first frame went through the present-thread route,
	// the one the devices use outside fast-forward
	reset_all();
	{
		stub_vk_enabled = true;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		int slot = -1, sync_fd = -1;
		unsigned gl_tex = 0;
		CHECK(HWR_submitFrameAsync(RETRO_HW_FRAME_BUFFER_VALID, 640, 480, -1, -1, &slot, &gl_tex, &sync_fd),
			  "first frame shown through the present-thread route");
		stub_vk_submit_ok = false;
		stub_vk_failed_copies = HWR_VULKAN_STALL_COPIES * 10;
		CHECK(!HWR_vulkanStalled(), "after a frame on that route: failures do not stall");
	}

	// 16. OpenGL picked while Vulkan is enabled: the bridge's counter is not looked at
	reset_all();
	{
		stub_vk_enabled = true;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_OPENGLES3);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		stub_vk_failed_copies = HWR_VULKAN_STALL_COPIES;
		CHECK(!HWR_vulkanStalled(), "OpenGL picked: never stalled");
	}

	// 17. Not started at all (the start failure has its own report)
	reset_all();
	{
		stub_vk_enabled = true;
		stub_vk_init_ok = false;
		struct retro_hw_render_callback cb = make_cb(RETRO_HW_CONTEXT_VULKAN);
		HWR_setCallback(&cb);
		HWR_contextReset(640, 480);
		stub_vk_failed_copies = HWR_VULKAN_STALL_COPIES;
		CHECK(!HWR_vulkanStalled(), "bridge never started: not reported as stalled");
	}
#endif

	printf("%s (%d failures)\n", fails ? "FAILED" : "ALL PASS", fails);
	return fails ? 1 : 0;
}
