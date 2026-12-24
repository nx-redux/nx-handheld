/////////////////////////////////////////////////////////////////////////////////////////
// File: common/video/vid_hwr.c
// libretro hardware-rendered (GPU) core FBO, EGL DMA-BUF import, native fence sync,
// direct-present shader, debug HUD overlay, and ambient LED average readback.
/////////////////////////////////////////////////////////////////////////////////////////

#include "vid_internal.h"

#include <string.h>
#include <unistd.h>

VID_HwrState vid_hwr = {0};

void PLAT_HWR_makeCurrent(void) {
	SDL_GL_MakeCurrent(vid.window, vid.gl_context);
}

void* PLAT_HWR_getProcAddress(const char* sym) {
	return SDL_GL_GetProcAddress(sym);
}

int PLAT_HWR_maxTextureSize(void) {
	GLint max = 0;
	PLAT_HWR_makeCurrent();
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max);
	return max;
}

void VID_hwrDeleteCopy(void) {
	if (vid_hwr.copy_fbo)
		glDeleteFramebuffers(1, &vid_hwr.copy_fbo);
	if (vid_hwr.copy_tex)
		glDeleteTextures(1, &vid_hwr.copy_tex);
	vid_hwr.copy_fbo = vid_hwr.copy_tex = 0;
	vid_hwr.copy_w = vid_hwr.copy_h = 0;
	vid_hwr.copy_valid = 0;
}

void PLAT_HWR_destroy(void) {
	PLAT_HWR_makeCurrent();
	VID_hwrDeleteCopy();
	if (vid_hwr.hud_tex)
		glDeleteTextures(1, &vid_hwr.hud_tex);
	if (vid_hwr.avg_fbo)
		glDeleteFramebuffers(1, &vid_hwr.avg_fbo);
	if (vid_hwr.avg_tex)
		glDeleteTextures(1, &vid_hwr.avg_tex);
	if (vid_hwr.depth_rb)
		glDeleteRenderbuffers(1, &vid_hwr.depth_rb);
	if (vid_hwr.fbo)
		glDeleteFramebuffers(1, &vid_hwr.fbo);
	if (vid_hwr.color_tex)
		glDeleteTextures(1, &vid_hwr.color_tex);
	if (vid_hwr.present_program)
		glDeleteProgram(vid_hwr.present_program);
	memset(&vid_hwr, 0, sizeof(vid_hwr));
}

unsigned PLAT_HWR_create(unsigned w, unsigned h, int depth, int stencil) {
	if (!vid.gl_context)
		return 0;
	PLAT_HWR_makeCurrent();
	glGenTextures(1, &vid_hwr.color_tex);
	glBindTexture(GL_TEXTURE_2D, vid_hwr.color_tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glGenFramebuffers(1, &vid_hwr.fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, vid_hwr.fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, vid_hwr.color_tex, 0);
	if (depth || stencil) {
		glGenRenderbuffers(1, &vid_hwr.depth_rb);
		glBindRenderbuffer(GL_RENDERBUFFER, vid_hwr.depth_rb);
		glRenderbufferStorage(GL_RENDERBUFFER, stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24, w, h);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
								  GL_RENDERBUFFER, vid_hwr.depth_rb);
		glBindRenderbuffer(GL_RENDERBUFFER, 0);
	}
	GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if (status != GL_FRAMEBUFFER_COMPLETE) {
		LOG_error("HWR: FBO %ux%u incomplete: 0x%X\n", w, h, status);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		PLAT_HWR_destroy();
		return 0;
	}
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D, 0);
	vid_hwr.w = w;
	vid_hwr.h = h;
	return vid_hwr.fbo;
}

int PLAT_HWR_resize(unsigned w, unsigned h) {
	if (!vid_hwr.fbo)
		return 0;
	// Called from the core's environment callback inside retro_run: leave the
	// core's texture, renderbuffer and framebuffer bindings as they were.
	GLint prev_tex = 0, prev_rb = 0, prev_fb = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
	glGetIntegerv(GL_RENDERBUFFER_BINDING, &prev_rb);
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fb);
	glBindTexture(GL_TEXTURE_2D, vid_hwr.color_tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	GLint depth_format = 0;
	if (vid_hwr.depth_rb) {
		glBindRenderbuffer(GL_RENDERBUFFER, vid_hwr.depth_rb);
		glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &depth_format);
		glRenderbufferStorage(GL_RENDERBUFFER, depth_format, w, h);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, vid_hwr.fbo);
	GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindTexture(GL_TEXTURE_2D, prev_tex);
	glBindRenderbuffer(GL_RENDERBUFFER, prev_rb);
	glBindFramebuffer(GL_FRAMEBUFFER, prev_fb);
	if (status != GL_FRAMEBUFFER_COMPLETE) {
		LOG_error("HWR: FBO resize to %ux%u incomplete: 0x%X\n", w, h, status);
		return 0;
	}
	vid_hwr.w = w;
	vid_hwr.h = h;
	return 1;
}

void PLAT_HWR_setFrame(unsigned w, unsigned h, int flip) {
	if (!vid_hwr.fbo)
		return;
	// No GL work here: PLAT_GL_Swap samples the FBO itself, or copies it only
	// when shader passes need a frame-sized, upright texture.
	vid_hwr.ext_tex = 0;
	vid_hwr.frame_w = w;
	vid_hwr.frame_h = h;
	vid_hwr.frame_flip = flip;
	vid_hwr.frame_ready = 1;
	vid_hwr.copy_valid = 0;
}

void PLAT_HWR_setExternalFrame(unsigned tex, unsigned w, unsigned h, int flip) {
	vid_hwr.ext_tex = tex;
	if (!tex || w == 0 || h == 0) {
		vid_hwr.frame_ready = 0;
		vid_hwr.copy_valid = 0;
		return;
	}
	vid_hwr.w = w;
	vid_hwr.h = h;
	vid_hwr.frame_w = w;
	vid_hwr.frame_h = h;
	vid_hwr.frame_flip = flip;
	vid_hwr.frame_ready = 1;
	vid_hwr.copy_valid = 0;
}

#ifndef NX_DESKTOP
#include <dlfcn.h>
#define HWR_EGL_NO_DISPLAY ((void*)0)
#define HWR_EGL_NO_CONTEXT ((void*)0)
#define HWR_EGL_NO_IMAGE ((void*)0)
#define HWR_EGL_NO_SYNC ((void*)0)
#define HWR_EGL_NONE 0x3038
#define HWR_EGL_EXTENSIONS 0x3055
#define HWR_EGL_WIDTH 0x3057
#define HWR_EGL_HEIGHT 0x3056
#define HWR_EGL_SYNC_NATIVE_FENCE_ANDROID 0x3144
#define HWR_EGL_SYNC_NATIVE_FENCE_FD_ANDROID 0x3145
#define HWR_EGL_LINUX_DMA_BUF_EXT 0x3270
#define HWR_EGL_LINUX_DRM_FOURCC_EXT 0x3271
#define HWR_EGL_DMA_BUF_PLANE0_FD_EXT 0x3272
#define HWR_EGL_DMA_BUF_PLANE0_OFFSET_EXT 0x3273
#define HWR_EGL_DMA_BUF_PLANE0_PITCH_EXT 0x3274

typedef void* (*hwr_eglGetCurrentDisplay_t)(void);
typedef const char* (*hwr_eglQueryString_t)(void*, int);
typedef void* (*hwr_eglGetProcAddress_t)(const char*);
typedef void* (*hwr_eglCreateImageKHR_t)(void*, void*, unsigned, void*, const int*);
typedef unsigned (*hwr_eglDestroyImageKHR_t)(void*, void*);
typedef void* (*hwr_eglCreateSyncKHR_t)(void*, unsigned, const int*);
typedef int (*hwr_eglWaitSyncKHR_t)(void*, void*, int);
typedef unsigned (*hwr_eglDestroySyncKHR_t)(void*, void*);
typedef void (*hwr_glEGLImageTargetTexture2DOES_t)(GLenum, void*);

static struct {
	int loaded;
	hwr_eglGetCurrentDisplay_t getCurrentDisplay;
	hwr_eglQueryString_t queryString;
	hwr_eglCreateImageKHR_t createImage;
	hwr_eglDestroyImageKHR_t destroyImage;
	hwr_eglCreateSyncKHR_t createSync;
	hwr_eglWaitSyncKHR_t waitSync;
	hwr_eglDestroySyncKHR_t destroySync;
	hwr_glEGLImageTargetTexture2DOES_t imageTargetTex2D;
} hwr_egl;

static int hwr_egl_has_ext(const char* exts, const char* name) {
	if (!exts || !name)
		return 0;
	size_t nlen = strlen(name);
	const char* p = exts;
	while ((p = strstr(p, name)) != NULL) {
		if ((p == exts || p[-1] == ' ') && (p[nlen] == '\0' || p[nlen] == ' '))
			return 1;
		p += nlen;
	}
	return 0;
}

static int hwr_egl_load(void) {
	if (hwr_egl.loaded)
		return hwr_egl.createImage != NULL && hwr_egl.imageTargetTex2D != NULL;
	hwr_egl.loaded = 1;
	hwr_eglGetProcAddress_t gpa = NULL;
	const char* libs[] = {"libEGL.so.1", "libEGL.so", "libmali.so.0", "libmali.so", NULL};
	for (int i = 0; libs[i]; i++) {
		void* lib = dlopen(libs[i], RTLD_LAZY);
		if (!lib)
			continue;
		hwr_egl.getCurrentDisplay = (hwr_eglGetCurrentDisplay_t)dlsym(lib, "eglGetCurrentDisplay");
		hwr_egl.queryString = (hwr_eglQueryString_t)dlsym(lib, "eglQueryString");
		gpa = (hwr_eglGetProcAddress_t)dlsym(lib, "eglGetProcAddress");
		if (hwr_egl.getCurrentDisplay && gpa)
			break;
		dlclose(lib);
	}
	if (!hwr_egl.getCurrentDisplay || !gpa)
		return 0;
	hwr_egl.createImage = (hwr_eglCreateImageKHR_t)gpa("eglCreateImageKHR");
	hwr_egl.destroyImage = (hwr_eglDestroyImageKHR_t)gpa("eglDestroyImageKHR");
	hwr_egl.createSync = (hwr_eglCreateSyncKHR_t)gpa("eglCreateSyncKHR");
	hwr_egl.waitSync = (hwr_eglWaitSyncKHR_t)gpa("eglWaitSyncKHR");
	hwr_egl.destroySync = (hwr_eglDestroySyncKHR_t)gpa("eglDestroySyncKHR");
	hwr_egl.imageTargetTex2D = (hwr_glEGLImageTargetTexture2DOES_t)gpa("glEGLImageTargetTexture2DOES");
	return hwr_egl.createImage != NULL && hwr_egl.imageTargetTex2D != NULL;
}
#endif

int PLAT_HWR_hasNativeFenceSync(void) {
#ifdef NX_DESKTOP
	return 0;
#else
	if (!vid.gl_context || !hwr_egl_load())
		return 0;
	if (!hwr_egl.queryString || !hwr_egl.createSync || !hwr_egl.waitSync || !hwr_egl.destroySync)
		return 0;
	PLAT_HWR_makeCurrent();
	void* dpy = hwr_egl.getCurrentDisplay();
	if (dpy == HWR_EGL_NO_DISPLAY)
		return 0;
	const char* exts = hwr_egl.queryString(dpy, HWR_EGL_EXTENSIONS);
	return hwr_egl_has_ext(exts, "EGL_ANDROID_native_fence_sync") &&
		   hwr_egl_has_ext(exts, "EGL_KHR_wait_sync");
#endif
}

int PLAT_HWR_waitNativeFence(int fd) {
#ifdef NX_DESKTOP
	if (fd >= 0)
		close(fd);
	return 0;
#else
	if (fd < 0)
		return 0;
	if (!vid.gl_context || !hwr_egl_load() || !hwr_egl.createSync || !hwr_egl.waitSync || !hwr_egl.destroySync) {
		close(fd);
		return 0;
	}
	void* dpy = hwr_egl.getCurrentDisplay();
	if (dpy == HWR_EGL_NO_DISPLAY) {
		close(fd);
		return 0;
	}
	int attrs[] = {
		HWR_EGL_SYNC_NATIVE_FENCE_FD_ANDROID,
		fd,
		HWR_EGL_NONE,
	};
	void* sync = hwr_egl.createSync(dpy, HWR_EGL_SYNC_NATIVE_FENCE_ANDROID, attrs);
	if (sync == HWR_EGL_NO_SYNC) {
		close(fd);
		return 0;
	}
	// EGL owns `fd` from here; queue server-side GPU wait then release the handle.
	int ok = hwr_egl.waitSync(dpy, sync, 0) != 0;
	hwr_egl.destroySync(dpy, sync);
	return ok;
#endif
}

unsigned PLAT_HWR_importDmaBuf(int fd, unsigned w, unsigned h, unsigned drm_fourcc,
							   unsigned offset, unsigned pitch, void** out_egl_image) {
#ifdef NX_DESKTOP
	(void)fd;
	(void)w;
	(void)h;
	(void)drm_fourcc;
	(void)offset;
	(void)pitch;
	if (out_egl_image)
		*out_egl_image = NULL;
	return 0;
#else
	if (out_egl_image)
		*out_egl_image = NULL;
	if (!vid.gl_context || fd < 0 || !hwr_egl_load())
		return 0;
	PLAT_HWR_makeCurrent();
	void* dpy = hwr_egl.getCurrentDisplay();
	if (dpy == HWR_EGL_NO_DISPLAY)
		return 0;
	int attrs[] = {
		HWR_EGL_WIDTH,
		(int)w,
		HWR_EGL_HEIGHT,
		(int)h,
		HWR_EGL_LINUX_DRM_FOURCC_EXT,
		(int)drm_fourcc,
		HWR_EGL_DMA_BUF_PLANE0_FD_EXT,
		fd,
		HWR_EGL_DMA_BUF_PLANE0_OFFSET_EXT,
		(int)offset,
		HWR_EGL_DMA_BUF_PLANE0_PITCH_EXT,
		(int)pitch,
		HWR_EGL_NONE,
	};
	void* eimg = hwr_egl.createImage(dpy, HWR_EGL_NO_CONTEXT, HWR_EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
	if (eimg == HWR_EGL_NO_IMAGE)
		return 0;
	// Drain any stale GL error from earlier frontend passes so glGetError() below
	// only checks the EGLImage texture binding itself.
	while (glGetError() != GL_NO_ERROR) {
	}
	GLuint tex = 0;
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	hwr_egl.imageTargetTex2D(GL_TEXTURE_2D, eimg);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (glGetError() != GL_NO_ERROR) {
		glDeleteTextures(1, &tex);
		if (hwr_egl.destroyImage)
			hwr_egl.destroyImage(dpy, eimg);
		return 0;
	}
	if (out_egl_image)
		*out_egl_image = eimg;
	return tex;
#endif
}

void PLAT_HWR_destroyDmaBuf(unsigned tex, void* egl_image) {
#ifdef NX_DESKTOP
	(void)tex;
	(void)egl_image;
#else
	if (!vid.gl_context)
		return;
	PLAT_HWR_makeCurrent();
	// Ensure GLES has finished sampling the imported DMA-BUF before deleting the
	// texture/EGLImage and letting Vulkan free its backing VkDeviceMemory.
	glFinish();
	if (tex) {
		GLuint t = tex;
		glDeleteTextures(1, &t);
	}
	if (egl_image && hwr_egl.getCurrentDisplay && hwr_egl.destroyImage) {
		void* dpy = hwr_egl.getCurrentDisplay();
		if (dpy != HWR_EGL_NO_DISPLAY)
			hwr_egl.destroyImage(dpy, egl_image);
	}
#endif
}

// Blit the frame into copy_tex (upright, opaque) for the shader passes.
void VID_hwrUpdateCopy(void) {
	unsigned w = vid_hwr.frame_w, h = vid_hwr.frame_h;
	if (vid_hwr.copy_valid)
		return;
	if (vid_hwr.copy_w != w || vid_hwr.copy_h != h) {
		VID_hwrDeleteCopy();
		glGenTextures(1, &vid_hwr.copy_tex);
		glBindTexture(GL_TEXTURE_2D, vid_hwr.copy_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &vid_hwr.copy_fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, vid_hwr.copy_fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, vid_hwr.copy_tex, 0);
		vid_hwr.copy_w = w;
		vid_hwr.copy_h = h;
	}
	glBindFramebuffer(GL_READ_FRAMEBUFFER, vid_hwr.fbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, vid_hwr.copy_fbo);
	glDisable(GL_SCISSOR_TEST);
	// The pipeline expects texture row 0 = image top (the CPU-upload layout);
	// a bottom-left-origin GL frame is flipped here, exactly once.
	if (vid_hwr.frame_flip)
		glBlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	else
		glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
	// Opaque, like CPU frames: the core's alpha channel is not coverage (PPSSPP
	// leaves 0 on 2D screens) and the Brick's display layer composites the window
	// with per-pixel alpha, so alpha-0 pixels would come out black.
	glBindFramebuffer(GL_FRAMEBUFFER, vid_hwr.copy_fbo);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f); // restoreFrontendState's value
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	vid_hwr.copy_valid = 1;
}

// Direct present: the vertex stage maps the quad's 0..1 TexCoord onto the
// frame's corner of the FBO texture (and flips a GL frame upright); the
// fragment stage keeps linear filtering off the texels outside the frame and
// forces alpha to 1 for the same reason as VID_hwrUpdateCopy.
static const char* hwr_present_vs =
	"#version 100\n"
	"attribute vec2 VertexCoord;\n"
	"attribute vec2 TexCoord;\n"
	"uniform highp vec4 UVMap;\n"
	"varying highp vec2 vTexCoord;\n"
	"void main() {\n"
	"	vTexCoord = UVMap.xy + TexCoord * UVMap.zw;\n"
	"	gl_Position = vec4(VertexCoord, 0.0, 1.0);\n"
	"}\n";
static const char* hwr_present_fs =
	"#version 100\n"
	"#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
	"precision highp float;\n"
	"#else\n"
	"precision mediump float;\n"
	"#endif\n"
	"uniform sampler2D Texture;\n"
	"uniform vec4 UVClamp;\n"
	"varying vec2 vTexCoord;\n"
	"void main() {\n"
	"	gl_FragColor = vec4(texture2D(Texture, clamp(vTexCoord, UVClamp.xy, UVClamp.zw)).rgb, 1.0);\n"
	"}\n";

static GLuint hwr_compile(GLenum type, const char* src) {
	GLuint sh = glCreateShader(type);
	glShaderSource(sh, 1, &src, NULL);
	glCompileShader(sh);
	GLint ok = 0;
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetShaderInfoLog(sh, sizeof(log), NULL, log);
		LOG_error("HWR: present shader compile failed: %s\n", log);
		glDeleteShader(sh);
		return 0;
	}
	return sh;
}

// 1 when the direct-present program is ready; on failure the copy path stays.
int VID_hwrPresentReady(void) {
	static int failed = 0;
	if (vid_hwr.present_program)
		return 1;
	if (failed)
		return 0;
	failed = 1;
	GLuint vs = hwr_compile(GL_VERTEX_SHADER, hwr_present_vs);
	GLuint fs = hwr_compile(GL_FRAGMENT_SHADER, hwr_present_fs);
	if (!vs || !fs) {
		if (vs)
			glDeleteShader(vs);
		if (fs)
			glDeleteShader(fs);
		return 0;
	}
	GLuint prog = glCreateProgram();
	VID_invalidateProgramLocations();
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
	GLint ok = 0;
	glGetProgramiv(prog, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512];
		glGetProgramInfoLog(prog, sizeof(log), NULL, log);
		LOG_error("HWR: present shader link failed: %s\n", log);
		glDeleteProgram(prog);
		return 0;
	}
	vid_hwr.present_program = prog;
	vid_hwr.present_uvmap = glGetUniformLocation(prog, "UVMap");
	vid_hwr.present_uvclamp = glGetUniformLocation(prog, "UVClamp");
	failed = 0;
	return 1;
}

void PLAT_HWR_restoreFrontendState(void) {
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUseProgram(0);
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glBindSampler(0, 0);
	glBindSampler(1, 0);
	glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
	glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
	glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	vid_hwr.state_dirty = 1;
}

void PLAT_HWR_prepareCoreFrame(void) {
	// Our present leaves its own VAO and VBO bound. mupen64plus-next's GL
	// state wrapper (glsm) assumes the default VAO and re-applies the core's
	// attribute pointers to whatever is bound, so GLideN64 drew from our VAO
	// and every frame came out black.
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	// The present samples the core's own FBO texture; left bound, the core's
	// cached state can draw with it while rendering into it (garbage in the
	// parts of the frame it does not redraw, like N64's overscan border).
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, 0);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glUseProgram(0);
	vid_hwr.state_dirty = 1;
}

void PLAT_HWR_setHud(const void* rgba, int w, int h) {
	if (!rgba || w <= 0 || h <= 0) {
		if (vid_hwr.hud_tex)
			glDeleteTextures(1, &vid_hwr.hud_tex);
		vid_hwr.hud_tex = 0;
		vid_hwr.hud_w = vid_hwr.hud_h = 0;
		return;
	}
	if (!vid_hwr.hud_tex || vid_hwr.hud_w != w || vid_hwr.hud_h != h) {
		if (!vid_hwr.hud_tex)
			glGenTextures(1, &vid_hwr.hud_tex);
		glBindTexture(GL_TEXTURE_2D, vid_hwr.hud_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
		vid_hwr.hud_w = w;
		vid_hwr.hud_h = h;
	} else {
		glBindTexture(GL_TEXTURE_2D, vid_hwr.hud_tex);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	}
	glBindTexture(GL_TEXTURE_2D, 0); // leave unit 0 as restoreFrontendState did
	vid_hwr.state_dirty = 1;
}

// The frame is blitted to HWR_AVG_BASE^2, mipmapped (each level texel is a true
// box average), and the level that is w x h is read back: a smooth average of
// the whole frame for only w*h*4 bytes. w and h must be HWR_AVG_BASE >> n.
#define HWR_AVG_BASE 256
int PLAT_HWR_readAverage(void* rgba, int w, int h) {
	if ((!vid_hwr.fbo && !vid_hwr.ext_tex) || !vid_hwr.frame_ready || w <= 0 || h <= 0 || w != h || w > HWR_AVG_BASE)
		return 0;
	int level = 0;
	while ((HWR_AVG_BASE >> level) > w)
		level++;
	if ((HWR_AVG_BASE >> level) != w)
		return 0;
	if (!vid_hwr.avg_fbo) {
		glGenTextures(1, &vid_hwr.avg_tex);
		glBindTexture(GL_TEXTURE_2D, vid_hwr.avg_tex);
		// levels 0..level, allocated one glTexImage2D per mip
		for (int l = 0; l <= level; l++)
			glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA, HWR_AVG_BASE >> l, HWR_AVG_BASE >> l, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, level);
		glGenFramebuffers(1, &vid_hwr.avg_fbo);
		vid_hwr.avg_w = w;
	}
	if (vid_hwr.avg_w != w)
		return 0; // texture storage is fixed at first use
	// blit the frame (upright: row 0 = image top) into level 0, then let the
	// GPU average it down
	glBindFramebuffer(GL_FRAMEBUFFER, vid_hwr.avg_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, vid_hwr.avg_tex, 0);
	glDisable(GL_SCISSOR_TEST);
	if (vid_hwr.ext_tex) {
		if (!VID_hwrPresentReady()) {
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
			return 0;
		}
		static const GLfloat quad[] = {
			-1.0f,
			-1.0f,
			0.0f,
			0.0f,
			1.0f,
			-1.0f,
			1.0f,
			0.0f,
			-1.0f,
			1.0f,
			0.0f,
			1.0f,
			1.0f,
			1.0f,
			1.0f,
			1.0f,
		};
		glViewport(0, 0, HWR_AVG_BASE, HWR_AVG_BASE);
		glDisable(GL_BLEND);
		glBindVertexArray(0);
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glUseProgram(vid_hwr.present_program);
		glUniform4f(vid_hwr.present_uvmap, 0.0f, 0.0f, 1.0f, 1.0f);
		glUniform4f(vid_hwr.present_uvclamp, 0.0f, 0.0f, 1.0f, 1.0f);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, vid_hwr.ext_tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		GLint pos_loc = glGetAttribLocation(vid_hwr.present_program, "VertexCoord");
		GLint tex_loc = glGetAttribLocation(vid_hwr.present_program, "TexCoord");
		if (pos_loc >= 0) {
			glEnableVertexAttribArray((GLuint)pos_loc);
			glVertexAttribPointer((GLuint)pos_loc, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), quad);
		}
		if (tex_loc >= 0) {
			glEnableVertexAttribArray((GLuint)tex_loc);
			glVertexAttribPointer((GLuint)tex_loc, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), quad + 2);
		}
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		if (pos_loc >= 0)
			glDisableVertexAttribArray((GLuint)pos_loc);
		if (tex_loc >= 0)
			glDisableVertexAttribArray((GLuint)tex_loc);
	} else {
		glBindFramebuffer(GL_READ_FRAMEBUFFER, vid_hwr.fbo);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, vid_hwr.avg_fbo);
		if (vid_hwr.frame_flip)
			glBlitFramebuffer(0, 0, vid_hwr.frame_w, vid_hwr.frame_h, 0, HWR_AVG_BASE, HWR_AVG_BASE, 0, GL_COLOR_BUFFER_BIT, GL_LINEAR);
		else
			glBlitFramebuffer(0, 0, vid_hwr.frame_w, vid_hwr.frame_h, 0, 0, HWR_AVG_BASE, HWR_AVG_BASE, GL_COLOR_BUFFER_BIT, GL_LINEAR);
	}
	glBindTexture(GL_TEXTURE_2D, vid_hwr.avg_tex);
	glGenerateMipmap(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
	glBindFramebuffer(GL_FRAMEBUFFER, vid_hwr.avg_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, vid_hwr.avg_tex, level);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	vid_hwr.state_dirty = 1;
	return 1;
}
