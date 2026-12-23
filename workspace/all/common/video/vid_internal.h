#ifndef __VID_INTERNAL_H__
#define __VID_INTERNAL_H__

// Private cross-TU interface shared among the 5 modules decomposed from
// generic_video.c (vid_core, vid_compositor, vid_shaders, vid_hwr, vid_capture).
// Not part of the public api.h contract.

#include "defines.h"
#include "platform.h"
#include "api.h"

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct VID_Context {
	SDL_Window* window;
	SDL_Renderer* renderer;
	SDL_Texture* target_layer1;
	SDL_Texture* target_layer2;
	SDL_Texture* stream_layer1;
	SDL_Texture* target_layer3;
	SDL_Texture* target_layer4;
	SDL_Texture* target_layer5;
	SDL_Surface* screen;
	SDL_GLContext gl_context;
	bool software; // the software renderer (the desktop build's, offscreen): spriteCopy

	GFX_Renderer* blit;
	int width;
	int height;
	int pitch;
} VID_Context;

// libretro GPU-render (hardware core) state owned by vid_hwr.c.
typedef struct VID_HwrState {
	GLuint fbo, color_tex, depth_rb;
	GLuint ext_tex; // externally-owned GL_TEXTURE_2D (e.g. Vulkan DMA-BUF import)
	unsigned w, h;
	GLuint copy_fbo, copy_tex;
	unsigned copy_w, copy_h;
	unsigned frame_w, frame_h; // the core's last frame: the bottom-left w x h of fbo
	int frame_flip;			   // the frame is bottom-left origin (GL), not row 0 = top
	int frame_ready;		   // fbo holds a frame to present
	int copy_valid;			   // copy_tex holds that frame
	GLuint present_program;	   // direct-present shader (0 = not built yet)
	GLint present_uvmap, present_uvclamp;
	int state_dirty; // the core ran since our last draw: drop cached GL state
	GLuint hud_tex;	 // debug HUD drawn over the game (0 = none)
	int hud_w, hud_h;
	GLuint avg_fbo, avg_tex; // downsample target for ambient LED colour
	int avg_w;
} VID_HwrState;

// Notification overlay state for RA achievements, owned by vid_shaders.c.
typedef struct NotificationOverlay {
	SDL_Surface* surface;
	int x;
	int y;
	int dirty;
	GLuint tex;
	int tex_w, tex_h;
} NotificationOverlay;

// Shared state (every exported global has an explicit initializer in its owning TU)
extern VID_Context vid;
extern int vid_device_width;
extern int vid_device_height;
extern int vid_device_pitch;
extern bool vid_hold_frames;

extern VID_HwrState vid_hwr;

extern int vid_final_scale_filter;
extern int vid_reload_shader_textures;
extern int vid_shader_reset_requested;
extern pthread_mutex_t video_prep_mutex;
extern NotificationOverlay vid_notif;

extern bool vid_clean_capture;
extern unsigned char* vid_clean_pixels;
extern int vid_clean_w;
extern int vid_clean_h;

// vid_core.c
void VID_resizeVideo(int w, int h, int p);
void VID_setRectToAspectRatio(SDL_Rect* dst_rect);

// vid_compositor.c
void VID_markLayersUndefined(void);
void VID_bandShadowInvalidate(void);
void VID_resetUploadBands(void);
void VID_uploadScreen(bool size_kept);
void VID_compositeLayers(void);

// vid_shaders.c
void VID_invalidateProgramLocations(void);
void VID_freeOverlayPath(void);

// vid_hwr.c
void VID_hwrDeleteCopy(void);
void VID_hwrUpdateCopy(void);
int VID_hwrPresentReady(void);

// vid_capture.c
void VID_captureCheck(void);
void VID_captureWrite(void);
void VID_captureQuit(void);

#endif // __VID_INTERNAL_H__
