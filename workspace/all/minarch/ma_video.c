#include "ma_internal.h"
#include "ma_video.h"
#include "ma_debug_hud.h"
#include "ma_pixel_conv.h"
#include "ma_hwrender.h"
#include "hwr_plat.h"
#include "ma_emutime.h"
#include "netplay_helper.h" // Multiplayer_isActive
#include "ma_present.h"
#include "ma_core_progress.h"
#include "ma_menu.h"
#include "ma_ffshow.h"

void selectScaler(int src_w, int src_h, int src_p) {
	int src_x, src_y, dst_x, dst_y, dst_w, dst_h, dst_p, scale;
	double aspect;

	src_x = 0;
	src_y = 0;
	dst_x = 0;
	dst_y = 0;

	// unmodified by crop
	renderer.true_w = src_w;
	renderer.true_h = src_h;

	int scaling = screen_scaling;

	if (scaling == SCALE_NATIVE) {
		// this is the same whether fit or oversized
		scale = MIN(DEVICE_WIDTH / src_w, DEVICE_HEIGHT / src_h);
		if (!scale) {
			dst_w = DEVICE_WIDTH;
			dst_h = DEVICE_HEIGHT;
			dst_p = DEVICE_PITCH;

			int ox = (DEVICE_WIDTH - src_w) / 2;  // may be negative
			int oy = (DEVICE_HEIGHT - src_h) / 2; // may be negative

			if (ox < 0)
				src_x = -ox;
			else
				dst_x = ox;

			if (oy < 0)
				src_y = -oy;
			else
				dst_y = oy;
		} else {
			int scaled_w = src_w * scale;
			int scaled_h = src_h * scale;
			dst_w = DEVICE_WIDTH;
			dst_h = DEVICE_HEIGHT;
			dst_p = DEVICE_PITCH;
			dst_x = (DEVICE_WIDTH - scaled_w) / 2;	// should always be positive
			dst_y = (DEVICE_HEIGHT - scaled_h) / 2; // should always be positive
		}
	} else {
		int scale_x = CEIL_DIV(DEVICE_WIDTH, src_w);
		int scale_y = CEIL_DIV(DEVICE_HEIGHT, src_h);

		// odd resolutions (eg. PS1 Rayman: 320x239) is throwing this off, need to snap to eights
		int r = (DEVICE_HEIGHT - src_h) % 8;
		if (r)
			scale_y -= 1;

		scale = MAX(scale_x, scale_y);

		int scaled_w = src_w * scale;
		int scaled_h = src_h * scale;

		if (scaling == SCALE_FULLSCREEN) {
			dst_w = scaled_w;
			dst_h = scaled_h;
			dst_p = dst_w * FIXED_BPP;
		} else if (scaling == SCALE_ASPECT_SCREEN) {
			int scale_x = DEVICE_WIDTH / src_w;
			int scale_y = DEVICE_HEIGHT / src_h;

			// Use the smaller scale to ensure it fits on screen
			scale = MIN(scale_x, scale_y);
			// sources larger than the screen floor to 0 above; clamp to 1x
			// (no integer prescale, the GPU downscales to fit via aspect) —
			// scale 0 would produce a 0-size dst and dst_p==0, which forces
			// a selectScaler re-init every frame
			if (scale < 1)
				scale = 1;
			aspect = (double)src_w / src_h;

			int scaled_w = src_w * scale;
			int scaled_h = src_h * scale;

			// Center the image on screen
			dst_w = scaled_w;
			dst_h = scaled_h;
			dst_x = (DEVICE_WIDTH - dst_w) / 2;
			dst_y = (DEVICE_HEIGHT - dst_h) / 2;

			dst_p = dst_w * FIXED_BPP;
		} else {
			double src_aspect_ratio = ((double)src_w) / src_h;
			double fixed_aspect_ratio = ((double)DEVICE_WIDTH) / DEVICE_HEIGHT;
			int core_aspect = core.aspect_ratio * 1000;
			int fixed_aspect = fixed_aspect_ratio * 1000;

			// transform the src size to the core's aspect, then to the screen's

			if (core_aspect > fixed_aspect) {
				// letterbox
				int aspect_h = DEVICE_WIDTH / core.aspect_ratio;
				double aspect_hr = ((double)aspect_h) / DEVICE_HEIGHT;
				dst_w = scaled_w;
				dst_h = scaled_h / aspect_hr;

				dst_y = (dst_h - scaled_h) / 2;
			} else if (core_aspect < fixed_aspect) {
				// pillarbox
				int aspect_w = DEVICE_HEIGHT * core.aspect_ratio;
				double aspect_wr = ((double)aspect_w) / DEVICE_WIDTH;
				dst_w = scaled_w / aspect_wr;
				dst_h = scaled_h;

				dst_w = (dst_w / 8) * 8;
				dst_x = (dst_w - scaled_w) / 2;
			} else {
				// perfect match
				dst_w = scaled_w;
				dst_h = scaled_h;
			}
			dst_p = dst_w * FIXED_BPP;
		}
	}

	renderer.src_x = src_x;
	renderer.src_y = src_y;
	renderer.src_w = src_w;
	renderer.src_h = src_h;
	renderer.src_p = src_p;

	renderer.dst_x = dst_x;
	renderer.dst_y = dst_y;
	renderer.dst_w = dst_w;
	renderer.dst_h = dst_h;
	renderer.dst_p = dst_p;

	renderer.scale = scale;
	renderer.aspect = (scaling == SCALE_ASPECT_SCREEN) ? aspect : (scaling == SCALE_NATIVE) ? 0
																							: (scaling == SCALE_FULLSCREEN ? -1 : core.aspect_ratio);
	PLAT_setEffectScale(renderer.scale);
}
static void screen_flip(SDL_Surface* screen) {
	if (sync_ref == SYNC_SRC_EMULATED && HWR_active() && !Multiplayer_isActive()) {
		if (fast_forward) {
			// fast-forward keeps its usual pacing; buffered audio must not
			// turn into a sleep once it ends
			EmuTime_reset();
			GFX_flip_fixed_rate(screen, core.fps);
		} else {
			// a GPU core can cover several vblanks per retro_run (flycast: a
			// 30 fps game covers two); present after the emulated time it covered
			GFX_flip_scheduled(screen, EmuTime_takeSlot(core.sample_rate, core.fps), core.fps);
		}
	} else if (use_core_fps) {
		GFX_flip_fixed_rate(screen, core.fps);
	} else {
		GFX_GL_Swap();
	}
}

// lazily sized to the actual frame instead of a permanent 8MB BSS array;
// freed in Video_cleanup at shutdown
static uint32_t* fade_buffer = NULL;
static size_t fade_buffer_len = 0;
#define FADE_IN_FRAMES 8
static int fade_in_frame = 0;

void Video_skipFadeIn(void) {
	fade_in_frame = FADE_IN_FRAMES;
}

static void applyFadeIn(uint32_t** data, size_t pitch, unsigned width, unsigned height, int* frame_counter, int max_frames) {
	size_t pixels_per_row = pitch / sizeof(uint32_t);

	if (*frame_counter >= max_frames) {
		return;
	}

	size_t needed = (size_t)height * pixels_per_row;
	if (needed == 0)
		return;
	if (fade_buffer_len < needed) {
		uint32_t* tmp = realloc(fade_buffer, needed * sizeof(uint32_t));
		if (!tmp)
			return; // out of memory — skip the fade rather than overflow
		fade_buffer = tmp;
		fade_buffer_len = needed;
	}
	uint32_t* temp_buffer = fade_buffer;

	float progress = (float)(*frame_counter) / (float)max_frames;
	float eased = progress * progress * (3 - 2 * progress);

	float fade_alpha = eased;

	for (unsigned y = 0; y < height; ++y) {
		for (unsigned x = 0; x < width; ++x) {
			size_t idx = y * pixels_per_row + x;

			uint32_t color = (*data)[idx];

			uint8_t a = (color >> 24) & 0xFF;
			uint8_t b = (color >> 16) & 0xFF;
			uint8_t g = (color >> 8) & 0xFF;
			uint8_t r = (color >> 0) & 0xFF;

			r = (uint8_t)(r * fade_alpha);
			g = (uint8_t)(g * fade_alpha);
			b = (uint8_t)(b * fade_alpha);
			a = (uint8_t)(a * fade_alpha);

			temp_buffer[idx] = ((uint32_t)r) | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
		}
	}

	(*frame_counter)++;
	*data = temp_buffer;
}

// last displayed-frame time; shared with video_refresh_callback so the
// fast-forward throttle can drop frames *before* the pixel conversion
static uint32_t last_flip_time = 0;

// Whether the next fast-forward frame would be shown (ma_ffshow.h). The frames
// in between are dropped, so cores that honor GET_AUDIO_VIDEO_ENABLE are told
// not to draw them.
int Video_ffFrameDue(void) {
	return FF_showFrame(max_ff_speed, ff_last_of_pass, SDL_GetTicks() - last_flip_time);
}

static void video_refresh_callback_main(const void* data, unsigned width, unsigned height, size_t pitch) {
	Special_render();

	if (fast_forward && !Video_ffFrameDue())
		return;

	if (!data) {
		return;
	}

	// if source has changed size (or forced by dst_p==0)
	// eg. true src + cropped src + fixed dst + cropped dst
	if (renderer.dst_p == 0 || width != renderer.true_w || height != renderer.true_h) {
		Present_stop(); // GFX_clearAll and the shader reset need the GL context here
		selectScaler(width, height, pitch);
		GFX_clearAll();
		GFX_resetShaders();
	}

	drawDebugHud(data, width, height, pitch, fmt);

	if (fade_in_frame < FADE_IN_FRAMES) {
		applyFadeIn((uint32_t**)&data, pitch, width, height, &fade_in_frame, FADE_IN_FRAMES);
	}

	renderer.src = (void*)data;
	renderer.dst = screen->pixels;
	if (Present_update()) { // busy USB link follower: the present thread swaps
		Present_submit(&renderer);
		last_flip_time = SDL_GetTicks();
		return;
	}
	GFX_blitRenderer(&renderer);

	screen_flip(screen);
	last_flip_time = SDL_GetTicks();
}

static const void* lastframe = NULL;
static Uint32* rgbaData = NULL;
static size_t rgbaDataSize = 0;

// Ambient LEDs for a GPU core: the frame's average colour comes from a small
// GPU downsample (the software path averages its CPU frame).
#define HWR_AMBIENT_EVERY 8 // LEDs fade between colours; 7.5 updates/s is smooth and halves the readback cost
#define HWR_AMBIENT_SIZE 32
static void video_hw_ambient(unsigned present) {
	static uint32_t avg[HWR_AMBIENT_SIZE * HWR_AMBIENT_SIZE];
	if (!ambient_mode || fast_forward || present % HWR_AMBIENT_EVERY != 0)
		return;
	if (PLAT_HWR_readAverage(avg, HWR_AMBIENT_SIZE, HWR_AMBIENT_SIZE))
		GFX_setAmbientColor(avg, HWR_AMBIENT_SIZE, HWR_AMBIENT_SIZE, HWR_AMBIENT_SIZE * sizeof(uint32_t), ambient_mode);
}

static void video_refresh_hw(const void* data, unsigned width, unsigned height) {
	static unsigned present = 0;
	Special_render();

	// Zero-copy Vulkan present-thread path: offloads VkFence wait + GLES PLAT_GL_Swap
	// (and forced 60 Hz vsync wait on PowerVR) off the emulation thread.
	if (HWR_isVulkan() && HWR_vulkanThreadEnabled() && !fast_forward) {
		bool valid_dims = width > 0 && height > 0;
		bool need_main_gl = valid_dims &&
							(HWR_vulkanNeedsResize(width, height) ||
							 renderer.dst_p == 0 || width != renderer.true_w || height != renderer.true_h);
		if (need_main_gl) {
			// Return GL context to the main thread for DMA-BUF EGLImage import & scaler/shader setup.
			Present_stop();
		}
		int busy_slot = -1, pending_slot = -1;
		Present_getVulkanBusySlots(&busy_slot, &pending_slot);
		int slot = -1;
		unsigned gl_tex = 0;
		int sync_fd = -1;
		bool submitted = HWR_submitFrameAsync(data, width, height, busy_slot, pending_slot, &slot, &gl_tex, &sync_fd);
		if (!submitted && !HWR_hasFrame()) {
			if (sync_fd >= 0)
				close(sync_fd);
			return;
		}
		present++;
		if (valid_dims && (renderer.dst_p == 0 || width != renderer.true_w || height != renderer.true_h)) {
			selectScaler(width, height, width * 4);
			GFX_clearAll();
			GFX_resetShaders();
		}
		const void* hud_rgba = NULL;
		int hud_w = 0, hud_h = 0;
		int hud_dirty = valid_dims ? video_hw_hud_prepare(width, height, present, &hud_rgba, &hud_w, &hud_h) : 0;
		renderer.src = NULL;
		renderer.dst = screen->pixels;
		if (Present_updateVulkan()) {
			// Always pace & call GFX_GL_noteFrame() even on dupe/skipped vblanks (slot == -1)
			// so 30 FPS and frameskip games stay locked to 60 Hz vblanks with smooth audio.
			Present_submitVulkan(slot, gl_tex, width, height, sync_fd, &renderer, hud_rgba, hud_w, hud_h, hud_dirty);
			last_flip_time = SDL_GetTicks();
			return;
		}
		// Fallback if thread failed to start: present synchronously on main thread.
		if (submitted && slot >= 0) {
			PLAT_HWR_makeCurrent();
			if (sync_fd < 0 || !PLAT_HWR_waitNativeFence(sync_fd))
				HWR_vulkanWaitSlot(slot);
			if (hud_dirty)
				PLAT_HWR_setHud(hud_rgba, hud_w, hud_h);
			PLAT_HWR_setExternalFrame(gl_tex, width, height, 0);
			video_hw_ambient(present);
		} else if (sync_fd >= 0) {
			close(sync_fd);
		}
		GFX_blitRenderer(&renderer);
		screen_flip(screen);
		last_flip_time = SDL_GetTicks();
		return;
	}

	if (HWR_isVulkan())
		Present_stop();
	if (!HWR_submitFrame(data, width, height))
		return;
	HWR_clampFrame(&width, &height);
	present++;
	video_hw_ambient(present);
	if (renderer.dst_p == 0 || width != renderer.true_w || height != renderer.true_h) {
		selectScaler(width, height, width * 4);
		GFX_clearAll();
		GFX_resetShaders();
	}
	// after the scaler: the HUD text is placed from renderer.*
	video_hw_hud(width, height, present);
	renderer.src = NULL;
	renderer.dst = screen->pixels;
	GFX_blitRenderer(&renderer);
	screen_flip(screen);
	last_flip_time = SDL_GetTicks();
}

void video_refresh_callback(const void* data, unsigned width, unsigned height, size_t pitch) {
	// Early exit if quitting to avoid rendering stale frames
	if (quit)
		return;

	// Suppress output for forced option-update frames (minarch_forceCoreOptionUpdate)
	if (skip_video_output)
		return;

	// During fast-forward most frames are dropped by the throttle in
	// video_refresh_callback_main; bail out here so we skip the full-frame
	// pixel conversion and ambient scan for frames that will never be shown
	if (fast_forward && !Video_ffFrameDue())
		return;

	// A core reporting progress (a hi-res texture pack converted on first
	// launch) shows that instead of its picture; afterwards the screen goes
	// back to the game's size and the scaler is rebuilt on the next frame.
	{
		static int progress_shown = 0;
		static int restore_w, restore_h, restore_p;
		char title[128], detail[256];
		if (CoreProgress_active(title, sizeof(title), detail, sizeof(detail))) {
			if (!progress_shown) {
				progress_shown = 1;
				restore_w = screen->w;
				restore_h = screen->h;
				restore_p = screen->pitch;
			}
			Menu_notice(title, detail, 0);
			return;
		}
		if (progress_shown) {
			progress_shown = 0;
			if (screen->w != restore_w || screen->h != restore_h)
				screen = GFX_resize(restore_w, restore_h, restore_p);
			GFX_clear(screen);
			renderer.dst_p = 0;
		}
	}

	if (HWR_active()) {
		video_refresh_hw(data, width, height);
		return;
	}
	if (data == RETRO_HW_FRAME_BUFFER_VALID)
		return; // a GPU frame with no GPU path: not pixel data

	if (!rgbaData || rgbaDataSize != width * height) {
		free(rgbaData);
		lastframe = NULL; // pointed into the freed buffer
		rgbaDataSize = width * height;
		rgbaData = (Uint32*)malloc(rgbaDataSize * sizeof(Uint32));
		if (!rgbaData) {
			printf("Failed to allocate memory for RGBA data.\n");
			return;
		}
	}

	if (!data) {
		data = lastframe;
		if (!data)
			return;
	} else {
		if (fmt == RETRO_PIXEL_FORMAT_XRGB8888) {
			convert_xrgb8888_to_rgba(data, rgbaData, width, height, pitch);
		} else {
			convert_rgb565_to_rgba(data, rgbaData, width, height, pitch);
		}

		data = rgbaData;
		lastframe = data;
	}
	pitch = width * sizeof(Uint32);

	if (ambient_mode && !fast_forward) {
		GFX_setAmbientColor(data, width, height, pitch, ambient_mode);
	}

	video_refresh_callback_main(data, width, height, pitch);
}

// Free frame conversion buffers (called from minarch.c at shutdown).
void Video_cleanup(void) {
	free(rgbaData);
	rgbaData = NULL;
	rgbaDataSize = 0;
	free(hwr_hud);
	hwr_hud = NULL;
	hwr_hud_len = 0;
	free(fade_buffer);
	fade_buffer = NULL;
	fade_buffer_len = 0;
}
