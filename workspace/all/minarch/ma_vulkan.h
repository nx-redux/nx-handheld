#ifndef MA_VULKAN_H
#define MA_VULKAN_H
// Zero-copy Vulkan -> GLES bridge for libretro Vulkan cores (opt-in via NX_HWR_VULKAN=1).
// Exports a 3-slot ring of LINEAR DMA-BUF VkImages and imports them into the
// frontend's EGL/GLES context as GL_TEXTURE_2D via EGL_EXT_image_dma_buf_import.
#include <stdbool.h>

bool VKBridge_enabled(void);
bool VKBridge_threadEnabled(void);
void VKBridge_setNegotiation(const void* iface);
const void* VKBridge_getInterface(void);
bool VKBridge_init(void);
void VKBridge_destroyResources(void); // call before core.unload_game() (keeps VkDevice/VkInstance alive)
void VKBridge_shutdown(void);		  // call after core.deinit() (destroys VkDevice/VkInstance)
bool VKBridge_needsResize(unsigned w, unsigned h);
bool VKBridge_submitFrame(unsigned w, unsigned h);
bool VKBridge_submitAsync(unsigned w, unsigned h, int busy_slot, int pending_slot,
						  int* out_slot, unsigned* out_gl_tex, int* out_sync_fd);
void VKBridge_waitSlot(int slot);
unsigned VKBridge_failedCopies(void); // copies of a frame into a shared buffer that failed in a row
void VKBridge_reset(void);
#endif
