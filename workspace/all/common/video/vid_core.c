/////////////////////////////////////////////////////////////////////////////////////////
// File: common/video/vid_core.c
// Video window, renderer, GL context lifecycle, resize, clear/flip, and aspect rect.
/////////////////////////////////////////////////////////////////////////////////////////

#include "vid_internal.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#ifndef NX_DESKTOP // the desktop (macOS) build has no framebuffer
#include <linux/fb.h>
#include <sys/ioctl.h>
#endif

#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define NEXTUI_TSAN 1
#endif
#endif
#if defined(__SANITIZE_THREAD__)
#define NEXTUI_TSAN 1
#endif

VID_Context vid = {0};
int vid_device_width = 0;
int vid_device_height = 0;
int vid_device_pitch = 0;
bool vid_hold_frames = false;
static uint32_t SDL_transparentBlack = 0;

static void sdl_log_stdout(
	void* userdata,
	int category,
	SDL_LogPriority priority,
	const char* message) {
	(void)userdata;
	(void)category;
	(void)priority;

	LOG_info("[SDL] %s\n", message);
}

// Shown by PLAT_clearAll's flips instead of black while set (minarch: the
// resume state's screenshot, so the screen goes from the menu to the paused
// game to the running game without a black frame).
static SDL_Surface* clear_image = NULL;
void PLAT_setClearImage(SDL_Surface* image) {
	clear_image = image;
}
// While set, PLAT_GL_Swap shows nothing new: the clear image stays up over a
// core's frames (minarch: a resume mupen64plus-next only takes once its
// emulation runs, whose first frames are the game booting from scratch)
void PLAT_holdFrames(bool hold) {
	vid_hold_frames = hold;
}
void PLAT_drawClearImage(SDL_Surface* screen) {
	if (clear_image)
		SDL_BlitScaled(clear_image, NULL, screen, NULL);
}

#if !defined(SDL_VIDEO_DRIVER_KMSDRM) && !defined(NX_DESKTOP)
// fbdev (tg5040), where the framebuffer is what the panel shows: creating the
// window clears both pages EGL flips between (a band sweeping over the picture
// for a frame), and the renderer takes another ~130 ms before anything can be
// presented. Writes the clear image into the framebuffer's last page, which
// EGL never uses, and pans the display there; the first present pans back to
// EGL's own pages. False when nothing was done. On DRM (tg5050) fb0 is not
// scanned out: not built there.
static bool fbShowClearImage(void) {
	int fd = open("/dev/fb0", O_RDWR);
	if (fd < 0)
		return false;
	struct fb_var_screeninfo vi;
	struct fb_fix_screeninfo fi;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) || ioctl(fd, FBIOGET_FSCREENINFO, &fi) || vi.bits_per_pixel != 32 || !vi.yres) {
		close(fd);
		return false;
	}
	size_t len = (size_t)vi.yres * fi.line_length;
	int page = (int)(fi.smem_len / len) - 1; // past the two EGL flips between
	size_t off = (size_t)page * len;
	if (page < 2 || (unsigned)((page + 1) * vi.yres) > vi.yres_virtual || off % sysconf(_SC_PAGESIZE)) {
		close(fd);
		return false;
	}
	void* fb = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off);
	if (fb == MAP_FAILED) {
		close(fd);
		return false;
	}
	Uint32 rmask = ((1u << vi.red.length) - 1) << vi.red.offset;
	Uint32 gmask = ((1u << vi.green.length) - 1) << vi.green.offset;
	Uint32 bmask = ((1u << vi.blue.length) - 1) << vi.blue.offset;
	Uint32 amask = vi.transp.length ? ((1u << vi.transp.length) - 1) << vi.transp.offset : 0;
	SDL_Surface* dst = SDL_CreateRGBSurfaceFrom(fb, vi.xres, vi.yres, 32, fi.line_length, rmask, gmask, bmask, amask);
	if (dst) {
		SDL_BlitScaled(clear_image, NULL, dst, NULL);
		SDL_FreeSurface(dst);
	}
	munmap(fb, len);
	vi.yoffset = page * vi.yres;
	bool panned = ioctl(fd, FBIOPAN_DISPLAY, &vi) == 0;
	close(fd);
	return panned;
}
#endif

static unsigned video_generation = 0;

unsigned PLAT_videoGeneration(void) {
	return video_generation;
}

SDL_Surface* PLAT_initVideo(void) {
	video_generation++;
#if NEXTUI_TSAN
	/*
	 * Mesa's llvmpipe spawns worker threads that race during teardown under TSAN.
	 * Softpipe keeps rendering single-threaded, avoiding the contested mutex/cond
	 * destruction without affecting release builds.
	 */
	setenv("GALLIUM_DRIVER", "softpipe", 0);
	setenv("LP_NUM_THREADS", "1", 1);
#endif
	SDL_LogSetOutputFunction(sdl_log_stdout, NULL);
	SDL_InitSubSystem(SDL_INIT_VIDEO);
	SDL_ShowCursor(0);

	int w = FIXED_WIDTH;
	int h = FIXED_HEIGHT;
	int p = FIXED_PITCH;

	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
#ifdef NX_DESKTOP
	// desktop (macOS): no GLES, SDL picks the renderer (software when offscreen).
	// macOS SDL gives a window without a graphics flag OpenGL by default, which the
	// offscreen driver can only get through EGL (absent); this hint opts out of that.
	SDL_SetHint(SDL_HINT_VIDEO_EXTERNAL_CONTEXT, "1");
	SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "1");
	// hidden: the app draws the frames it reads from the shm (desktop_bridge.c)
	vid.window = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, SDL_WINDOW_HIDDEN);
#else
	SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");
	SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "1");

#ifndef SDL_VIDEO_DRIVER_KMSDRM
	if (clear_image)
		fbShowClearImage(); // on a page the window does not clear, see there
#endif
	vid.window = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
#endif
	if (vid.window) {
		vid.renderer = SDL_CreateRenderer(vid.window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	}
	if (!vid.renderer) {
		// Say why, then bring the UI up on a plain
		// window + software renderer, so a broken GL stack is a logged fact
		// rather than a silent crash: the menu and the non-shader game path
		// still work.
		LOG_error("%s failed: %s -- falling back to software rendering\n", vid.window ? "SDL_CreateRenderer" : "SDL_CreateWindow", SDL_GetError());
		if (vid.window) {
			SDL_DestroyWindow(vid.window);
		}
		// OVERRIDE priority so this beats a stray SDL_RENDER_DRIVER in the
		// environment; FRAMEBUFFER_ACCELERATION off keeps SDL from retrying the
		// (already failed) GL renderers for the software renderer's surface.
		SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE);
		SDL_SetHintWithPriority(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0", SDL_HINT_OVERRIDE);
#ifdef NX_DESKTOP
		vid.window = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, SDL_WINDOW_HIDDEN);
#else
		vid.window = SDL_CreateWindow("", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, w, h, SDL_WINDOW_SHOWN);
#endif
		vid.renderer = vid.window ? SDL_CreateRenderer(vid.window, -1, SDL_RENDERER_SOFTWARE) : NULL;
		if (!vid.renderer) {
			LOG_error("software fallback failed too: %s\n", SDL_GetError());
			exit(EXIT_FAILURE);
		}
	}
	SDL_SetRenderDrawBlendMode(vid.renderer, SDL_BLENDMODE_BLEND);
	SDL_RendererInfo info;
	SDL_GetRendererInfo(vid.renderer, &info);
	vid.software = (info.flags & SDL_RENDERER_SOFTWARE) != 0;
	LOG_info("Current render driver: %s\n", info.name);
	// print texture formats
	LOG_info("Supported texture formats:\n");
	for (Uint32 i = 0; i < info.num_texture_formats; i++) {
		LOG_info("- %s\n", SDL_GetPixelFormatName(info.texture_formats[i]));
	}

#ifndef NX_DESKTOP // no GLES 3.2 on macOS: the context below fails, shaders unavailable
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#endif

	vid.gl_context = SDL_GL_CreateContext(vid.window);
	if (!vid.gl_context) {
		// Same failure mode as above, one layer down: the menu renders fine on
		// the software renderer, only the shader (game) path needs this.
		LOG_error("SDL_GL_CreateContext failed: %s (shaders unavailable)\n", SDL_GetError());
	} else {
		SDL_GL_MakeCurrent(vid.window, vid.gl_context);
		glViewport(0, 0, w, h);
	}

	vid.stream_layer1 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	VID_bandShadowInvalidate(); // the texture no longer matches the bars' last copies
	vid.target_layer1 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
	vid.target_layer2 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
	vid.target_layer3 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
	vid.target_layer4 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
	vid.target_layer5 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
	VID_markLayersUndefined();

	vid.screen = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);

	SDL_SetSurfaceBlendMode(vid.screen, SDL_BLENDMODE_BLEND);
	// The UI surface is cleared to transparent black, and SDL's surface blend
	// leaves premultiplied colour in it (rgb*a, alpha a). Composite it with a
	// premultiplied blend so translucent pills and anti-aliased edges are not
	// multiplied by alpha a second time on the GPU. Falls back to the plain
	// blend on renderers without custom blend modes (e.g. the software one).
	SDL_BlendMode premultiplied = SDL_ComposeCustomBlendMode(
		SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD,
		SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);
	if (SDL_SetTextureBlendMode(vid.stream_layer1, premultiplied) != 0) {
		LOG_info("premultiplied UI blend unsupported (%s), using SDL_BLENDMODE_BLEND\n", SDL_GetError());
		SDL_SetTextureBlendMode(vid.stream_layer1, SDL_BLENDMODE_BLEND);
	}
	SDL_SetTextureBlendMode(vid.target_layer2, SDL_BLENDMODE_BLEND);
	SDL_SetTextureBlendMode(vid.target_layer3, SDL_BLENDMODE_BLEND);
	SDL_SetTextureBlendMode(vid.target_layer4, SDL_BLENDMODE_BLEND);
	SDL_SetTextureBlendMode(vid.target_layer5, SDL_BLENDMODE_BLEND);

	vid.width = w;
	vid.height = h;
	vid.pitch = p;

	SDL_transparentBlack = SDL_MapRGBA(vid.screen->format, 0, 0, 0, 0);

	vid_device_width = w;
	vid_device_height = h;
	vid_device_pitch = p;

	// creating the window blanked the screen: put the clear image up now,
	// not after the fonts and assets load
	if (clear_image) {
		PLAT_clearLayers(0); // new layer textures hold whatever was in that memory
		PLAT_drawClearImage(vid.screen);
		PLAT_flip(vid.screen, 0);
	}

	return vid.screen;
}

#ifdef SDL_VIDEO_DRIVER_KMSDRM
#include <SDL2/SDL_syswm.h>
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <sys/wait.h>
#include <time.h>
#endif

// On DRM (tg5050) the kernel turns the screen off when the last handle to
// the displayed framebuffer closes, so when nextui exits the screen stays
// black until minarch's first frame (~0.6 s). Instead nextui gives up display
// control and leaves a child holding its DRM file, which keeps this frame on
// screen until another framebuffer replaces it (minarch's first present) or
// HOLD_DISPLAY_MAX_MS passes. Only async-signal-safe calls after the fork.
// False (nothing done) without KMSDRM; the caller then quits as usual.
#define HOLD_DISPLAY_MAX_MS 8000
bool PLAT_holdDisplayOnExit(void) {
#ifdef SDL_VIDEO_DRIVER_KMSDRM
	SDL_SysWMinfo info;
	SDL_VERSION(&info.version);
	if (!vid.window || !SDL_GetWindowWMInfo(vid.window, &info) || info.subsystem != SDL_SYSWM_KMSDRM)
		return false;
	int fd = info.info.kmsdrm.drm_fd;
	if (fd < 0)
		return false;

	// the CRTC showing this frame, and the framebuffer it shows
	uint32_t crtc_ids[8] = {0};
	struct drm_mode_card_res res;
	memset(&res, 0, sizeof(res));
	if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0)
		return false;
	res.count_fbs = res.count_connectors = res.count_encoders = 0;
	if (res.count_crtcs > 8)
		res.count_crtcs = 8;
	res.crtc_id_ptr = (uintptr_t)crtc_ids;
	if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0)
		return false;
	uint32_t crtc = 0, fb = 0;
	for (unsigned i = 0; i < res.count_crtcs && !fb; i++) {
		struct drm_mode_crtc cr;
		memset(&cr, 0, sizeof(cr));
		cr.crtc_id = crtc_ids[i];
		if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &cr) == 0 && cr.mode_valid && cr.fb_id)
			crtc = cr.crtc_id, fb = cr.fb_id;
	}
	if (!fb)
		return false;

	// the next app becomes master when it opens the device
	if (ioctl(fd, DRM_IOCTL_DROP_MASTER, 0) != 0)
		return false;

	pid_t pid = fork();
	if (pid < 0)
		return false;
	if (pid > 0)
		return true;

	// child: keep only the DRM file, wait for another framebuffer on the CRTC
	setsid();
	for (int i = 0; i < 1024; i++)
		if (i != fd)
			close(i);
	struct timespec tick = {0, 5 * 1000 * 1000};
	for (int waited = 0; waited < HOLD_DISPLAY_MAX_MS; waited += 5) {
		struct drm_mode_crtc cr;
		memset(&cr, 0, sizeof(cr));
		cr.crtc_id = crtc;
		if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &cr) != 0 || cr.fb_id != fb)
			break;
		nanosleep(&tick, NULL);
	}
	_exit(0);
#else
	return false;
#endif
}

// PLAT_keepScreenOnQuit: the app that comes next draws over this frame itself
static bool keep_screen_on_quit = false;
void PLAT_keepScreenOnQuit(void) {
	keep_screen_on_quit = true;
}

static void clearVideo(void) {
	SDL_FillRect(vid.screen, NULL, SDL_transparentBlack);
	SDL_UpdateTexture(vid.stream_layer1, NULL, vid.screen->pixels, vid.screen->pitch);
	VID_bandShadowInvalidate(); // the texture no longer matches the bars' last copies
	SDL_SetRenderTarget(vid.renderer, NULL);
	SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 255);
	for (int i = 0; i < 3; i++) {
		SDL_RenderClear(vid.renderer);
		SDL_RenderCopy(vid.renderer, vid.stream_layer1, NULL, NULL);
		SDL_RenderPresent(vid.renderer);
	}
}

void PLAT_quitVideo(void) {
	VID_captureQuit();

	if (!keep_screen_on_quit)
		clearVideo();

	// Make sure the GL context is current before tearing down textures/renderer
	SDL_GL_MakeCurrent(vid.window, vid.gl_context);

	// Destroy textures while renderer is valid
	PLAT_forgetScrollText(NULL);
	if (vid.target_layer3)
		SDL_DestroyTexture(vid.target_layer3);
	if (vid.target_layer1)
		SDL_DestroyTexture(vid.target_layer1);
	if (vid.target_layer2)
		SDL_DestroyTexture(vid.target_layer2);
	if (vid.target_layer4)
		SDL_DestroyTexture(vid.target_layer4);
	if (vid.target_layer5)
		SDL_DestroyTexture(vid.target_layer5);
	if (vid.stream_layer1)
		SDL_DestroyTexture(vid.stream_layer1);

	// Ensure all pending GL operations complete before destroying renderer/context
	SDL_RenderFlush(vid.renderer);
#ifdef NX_DESKTOP
	// no GL context on the desktop (software/offscreen or metal renderer): glFinish
	// would call into a NULL context and crash
	if (vid.gl_context)
		glFinish();
#else
	glFinish();
#endif

	// Destroy renderer BEFORE GL context - this stops rendering threads
	SDL_DestroyRenderer(vid.renderer);
	vid.renderer = NULL;

	// Drop current context and delete
	SDL_GL_MakeCurrent(vid.window, vid.gl_context);
	SDL_GL_MakeCurrent(NULL, NULL);
	SDL_GL_DeleteContext(vid.gl_context);
	vid.gl_context = NULL;
	SDL_FreeSurface(vid.screen);

	// Cleanup and shutdown
	SDL_DestroyWindow(vid.window);
	VID_freeOverlayPath();

	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void PLAT_clearVideo(SDL_Surface* screen) {
	SDL_FillRect(screen, NULL, SDL_transparentBlack);
}
void PLAT_clearAll(void) {
	// the flips bring the GL context back to SDL's renderer before the clear
	PLAT_clearLayers(0);
	PLAT_drawClearImage(vid.screen);
	PLAT_flip(vid.screen, 0);
	PLAT_clearLayers(0);
	PLAT_flip(vid.screen, 0);

	PLAT_clearVideo(vid.screen);
	SDL_SetRenderDrawColor(vid.renderer, 0, 0, 0, 0);
	SDL_RenderClear(vid.renderer);
}

void PLAT_setVsync(int vsync) {
	// No effect on Ge8300
}

void VID_resizeVideo(int w, int h, int p) {
	if (w == vid.width && h == vid.height && p == vid.pitch)
		return;

	SDL_DestroyTexture(vid.stream_layer1);

	vid.stream_layer1 = SDL_CreateTexture(vid.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	VID_bandShadowInvalidate(); // the texture no longer matches the bars' last copies
	SDL_SetTextureBlendMode(vid.stream_layer1, SDL_BLENDMODE_BLEND);

	vid.width = w;
	vid.height = h;
	vid.pitch = p;

	vid_reload_shader_textures = 1;
}

SDL_Surface* PLAT_resizeVideo(int w, int h, int p) {
	VID_resizeVideo(w, h, p);
	return vid.screen;
}


static int screenx = 0;
static int screeny = 0;
void PLAT_setOffsetX(int x) {
	if (x < 0 || x > 128)
		return;
	screenx = x - 64;
	LOG_info("screenx: %i %i\n", screenx, x);
}
void PLAT_setOffsetY(int y) {
	if (y < 0 || y > 128)
		return;
	screeny = y - 64;
	LOG_info("screeny: %i %i\n", screeny, y);
}

void PLAT_vsync(int remaining) {
	if (remaining > 0)
		SDL_Delay(remaining);
}


void VID_setRectToAspectRatio(SDL_Rect* dst_rect) {
	int w = vid.blit->src_w;
	int h = vid.blit->src_h;

	if (vid.blit->aspect == 0) {
		w = vid.blit->src_w * vid.blit->scale;
		h = vid.blit->src_h * vid.blit->scale;
		dst_rect->x = (vid_device_width - w) / 2 + screenx;
		dst_rect->y = (vid_device_height - h) / 2 + screeny;
		dst_rect->w = w;
		dst_rect->h = h;
	} else if (vid.blit->aspect > 0) {
		if (should_rotate) {
			h = vid_device_width;
			w = h * vid.blit->aspect;
			if (w > vid_device_height) {
				w = vid_device_height;
				h = w / vid.blit->aspect;
			}
		} else {
			h = vid_device_height;
			w = h * vid.blit->aspect;
			if (w > vid_device_width) {
				w = vid_device_width;
				h = w / vid.blit->aspect;
			}
		}
		dst_rect->x = (vid_device_width - w) / 2 + screenx;
		dst_rect->y = (vid_device_height - h) / 2 + screeny;
		dst_rect->w = w;
		dst_rect->h = h;
	} else {
		dst_rect->x = screenx;
		dst_rect->y = screeny;
		dst_rect->w = should_rotate ? vid_device_height : vid_device_width;
		dst_rect->h = should_rotate ? vid_device_width : vid_device_height;
	}
}

// Leave no GL context current on the calling thread, so another thread can
// make vid.gl_context (or the SDL renderer's) current (minarch present thread).
void PLAT_GL_releaseCurrent(void) {
	SDL_GL_MakeCurrent(vid.window, NULL);
}

void PLAT_blitRenderer(GFX_Renderer* renderer) {
	vid.blit = renderer;
	SDL_RenderClear(vid.renderer);
	VID_resizeVideo(vid.blit->true_w, vid.blit->true_h, vid.blit->src_p);
}

void PLAT_clearShaders() {
	vid.blit = NULL;
}

void PLAT_flipHidden() {
	SDL_RenderClear(vid.renderer);
	VID_resizeVideo(vid_device_width, vid_device_height, FIXED_PITCH);
	SDL_UpdateTexture(vid.stream_layer1, NULL, vid.screen->pixels, vid.screen->pitch);
	VID_bandShadowInvalidate(); // the texture no longer matches the bars' last copies
	VID_compositeLayers();
	// no SDL_RenderPresent: a hidden flip
}


void PLAT_flip(SDL_Surface* IGNORED, int ignored) {
	VID_captureCheck();
	if (!vid.blit) {
		int kept_w = vid.width, kept_h = vid.height;
		VID_resizeVideo(vid_device_width, vid_device_height, FIXED_PITCH);
		VID_uploadScreen(kept_w == vid.width && kept_h == vid.height);
		VID_compositeLayers();
		VID_captureWrite();
		SDL_RenderPresent(vid.renderer);
		return;
	}

	// Safety check: ensure texture dimensions match blit buffer dimensions
	if (vid.width != vid.blit->true_w || vid.height != vid.blit->true_h) {
		// Texture size doesn't match buffer, clear blit and use screen buffer instead
		vid.blit = NULL;
		VID_resetUploadBands();
		VID_resizeVideo(vid_device_width, vid_device_height, FIXED_PITCH);
		SDL_UpdateTexture(vid.stream_layer1, NULL, vid.screen->pixels, vid.screen->pitch);
		VID_bandShadowInvalidate(); // the texture no longer matches the bars' last copies
		VID_compositeLayers();
		VID_captureWrite();
		SDL_RenderPresent(vid.renderer);
		return;
	}

	VID_resetUploadBands(); // a core's frame: always whole
	SDL_UpdateTexture(vid.stream_layer1, NULL, vid.blit->src, vid.blit->src_p);
	VID_bandShadowInvalidate(); // the texture no longer matches the bars' last copies

	int x = vid.blit->src_x;
	int y = vid.blit->src_y;
	int w = vid.blit->src_w;
	int h = vid.blit->src_h;

	SDL_Rect* src_rect = &(SDL_Rect){x, y, w, h};
	SDL_Rect* dst_rect = &(SDL_Rect){0, 0, vid_device_width, vid_device_height};

	VID_setRectToAspectRatio(dst_rect);

	SDL_RenderCopy(vid.renderer, vid.stream_layer1, src_rect, dst_rect);

	VID_captureWrite();
	SDL_RenderPresent(vid.renderer);
	vid.blit = NULL;
}
