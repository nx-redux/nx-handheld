#ifndef MA_HWRENDER_H
#define MA_HWRENDER_H
// libretro hardware-render (GPU core) support: the libretro side. GL work goes
// through PLAT_HWR_* (hwr_plat.h, implemented in video/vid_hwr.c).
#include <stdbool.h>
#include <stddef.h>
#include "libretro.h"

bool HWR_isSupportedContext(enum retro_hw_context_type type);
bool HWR_vulkanEnabled(void);
bool HWR_isVulkan(void);
bool HWR_vulkanThreadEnabled(void);
bool HWR_vulkanNeedsResize(unsigned w, unsigned h);
void HWR_setVulkanNegotiation(const void* iface);
const void* HWR_getVulkanInterface(void);
bool HWR_setCallback(struct retro_hw_render_callback* cb);
bool HWR_active(void);
bool HWR_hasFrame(void);
bool HWR_contextFailed(void);		// a GPU core was accepted but its context could not be started
bool HWR_contextFailedVulkan(void); // ...and the context that did not start was the Vulkan bridge
// The Vulkan bridge started but has shown no frame, and this many copies of a
// frame into its shared buffers have failed in a row. The buffers are made at
// the first frame, so a device that cannot make them fails here, not at start.
#define HWR_VULKAN_STALL_COPIES 30
bool HWR_vulkanStalled(void);
void HWR_makeCurrent(void); // before any core entry point that may touch GL
void HWR_contextReset(unsigned max_w, unsigned max_h);
void HWR_contextDestroy(void);
void HWR_shutdown(void); // after core.deinit(): release Vulkan device/instance
void HWR_beforeRun(void);
bool HWR_submitFrame(const void* data, unsigned w, unsigned h);
bool HWR_submitFrameAsync(const void* data, unsigned w, unsigned h,
						  int busy_slot, int pending_slot,
						  int* out_slot, unsigned* out_gl_tex, int* out_sync_fd);
void HWR_vulkanWaitSlot(int slot);
void HWR_clampFrame(unsigned* w, unsigned* h);
bool HWR_growFramebuffer(unsigned max_w, unsigned max_h); // grow-only; true when resized
int HWR_frameFlip(void);
void HWR_reset(void);
#endif
