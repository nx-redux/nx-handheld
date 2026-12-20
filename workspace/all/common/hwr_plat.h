#ifndef HWR_PLAT_H
#define HWR_PLAT_H
// Platform side of minarch's libretro GPU-render path (generic_video.c).
// Plain C types only so the libretro-side module stays host-testable.
unsigned PLAT_HWR_create(unsigned w, unsigned h, int depth, int stencil);
void PLAT_HWR_destroy(void);
int PLAT_HWR_resize(unsigned w, unsigned h); // in place, same FBO name; 1 when complete
void PLAT_HWR_makeCurrent(void);
void PLAT_HWR_setFrame(unsigned w, unsigned h, int flip);
void PLAT_HWR_restoreFrontendState(void);
// Right before each core frame: leave the default vertex array and no array
// buffer bound, the state a core expects to start from.
void PLAT_HWR_prepareCoreFrame(void);
void* PLAT_HWR_getProcAddress(const char* sym);
int PLAT_HWR_maxTextureSize(void);
// Debug HUD over GPU frames: an RGBA buffer the size of the frame, drawn over
// the game with alpha; NULL hides it.
void PLAT_HWR_setHud(const void* rgba, int w, int h);
// Average colour source for ambient LEDs: the frame downsampled on the GPU to
// w x h RGBA (w*h*4 bytes). Returns 0 when there is no frame yet.
int PLAT_HWR_readAverage(void* rgba, int w, int h);
// Zero-copy DMA-BUF texture import (Vulkan -> GLES bridge).
// Imports a Linux dma_buf fd as an EGLImage bound to a GL_TEXTURE_2D.
// Returns the GL texture name (0 on failure) and stores the EGLImage in *out_egl_image.
unsigned PLAT_HWR_importDmaBuf(int fd, unsigned w, unsigned h, unsigned drm_fourcc,
							   unsigned offset, unsigned pitch, void** out_egl_image);
void PLAT_HWR_destroyDmaBuf(unsigned tex, void* egl_image);
// Present an externally-owned GL_TEXTURE_2D (e.g. imported DMA-BUF) in place of the GL FBO.
void PLAT_HWR_setExternalFrame(unsigned tex, unsigned w, unsigned h, int flip);
// GPU-to-GPU sync via EGL_ANDROID_native_fence_sync + EGL_KHR_wait_sync.
// PLAT_HWR_hasNativeFenceSync() probes extension support on the current EGL display.
// PLAT_HWR_waitNativeFence(fd) queues a GPU-side wait on a Linux sync_file fd
// (takes ownership of fd: EGL owns it on success, closed here on failure).
// Returns 1 if the GPU wait was queued, 0 if caller should fall back to CPU fence wait.
int PLAT_HWR_hasNativeFenceSync(void);
int PLAT_HWR_waitNativeFence(int fd);
#endif
