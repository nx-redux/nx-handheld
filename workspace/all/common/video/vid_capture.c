/////////////////////////////////////////////////////////////////////////////////////////
// File: common/video/vid_capture.c
// GPU framebuffer capture mirror for screenshot/screenrecorder (tg5050) and
// GL screen readback (PLAT_GL_screenCapture / PLAT_GL_screenCaptureClean).
/////////////////////////////////////////////////////////////////////////////////////////

#include "vid_internal.h"
#include "capture_defs.h"
#include "pidfile.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

bool vid_clean_capture = false;
unsigned char* vid_clean_pixels = NULL;
int vid_clean_w = 0;
int vid_clean_h = 0;

// Screen capture for tg5050 (GPU doesn't write to legacy framebuffer)
// GPU readback via glReadPixels on render thread; file write offloaded to worker.
// Data is raw bottom-to-top RGBA; ffmpeg handles vflip + format at encode time.

static int capture_shm_fd = -1;
static uint8_t* capture_shm_ptr = NULL;
static uint8_t* capture_buf_a = NULL; // double-buffer A (render thread fills)
static uint8_t* capture_buf_b = NULL; // double-buffer B (worker processes)
static size_t capture_frame_size = 0;
static uint32_t capture_check_ms = 0;
static uint32_t capture_flip_ms = 0;
static uint32_t capture_last_ms = 0;
static bool capture_active = false;
static bool capture_lock_held = false;

// Worker thread state (all fields protected by capture_worker_mutex)
static pthread_t capture_worker_thread;
static pthread_mutex_t capture_worker_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t capture_worker_cond = PTHREAD_COND_INITIALIZER;
static bool capture_worker_running = false;
static bool capture_worker_has_frame = false;
static bool capture_worker_quit = false;

static uint32_t capture_mono_ms(void);

// By name, not by the file alone: a tool that was killed hard leaves its PID file.
static bool capture_tool_running(void) {
	return pidfile_read_live("/tmp/screenshot.pid", "screenshot.elf") > 0 ||
		   pidfile_read_live("/tmp/screenrecorder.pid", "screenrecorder.elf") > 0;
}

// Worker thread: copies each frame to the shared mirror on the efficiency core
static void* capture_worker_func(void* arg) {
	(void)arg;
	PLAT_pinToCores(CPU_CORE_EFFICIENCY);

	pthread_mutex_lock(&capture_worker_mutex);
	while (!capture_worker_quit) {
		while (!capture_worker_has_frame && !capture_worker_quit)
			pthread_cond_wait(&capture_worker_cond, &capture_worker_mutex);
		if (capture_worker_quit)
			break;

		size_t frame_size = capture_frame_size;
		capture_worker_has_frame = false;
		pthread_mutex_unlock(&capture_worker_mutex);

		// Raw bottom-to-top RGBA from glReadPixels — write as-is,
		// ffmpeg handles vflip + format conversion at encode time
		if (capture_shm_ptr)
			memcpy(capture_shm_ptr, capture_buf_b, frame_size);

		pthread_mutex_lock(&capture_worker_mutex);
	}
	pthread_mutex_unlock(&capture_worker_mutex);
	return NULL;
}

void VID_captureCheck(void) {
	if (strcmp(PLATFORM, "tg5050") != 0)
		return;
	// Time-gated, not every N frames: dirty-flag apps like nextui
	// only flip on activity, so a frame-count gate could take many separate
	// interactions to notice a PID file from the OSD toggles.
	uint32_t check_now = capture_mono_ms();
	capture_flip_ms = check_now; // PLAT_pokeCapture only steps in when flips stop
	if (check_now - capture_check_ms < 250)
		return;
	capture_check_ms = check_now;

	// screenrecorder.elf reads the same mirror and pipes it to ffmpeg in real time
	bool needed = capture_tool_running();

	if (needed && !capture_active) {
		capture_frame_size = vid_device_width * vid_device_height * 4;
		if (!capture_buf_a)
			capture_buf_a = malloc(capture_frame_size);
		if (!capture_buf_b)
			capture_buf_b = malloc(capture_frame_size);
		// Open+mmap shared file for screenshots
		if (capture_shm_fd < 0) {
			capture_shm_fd = open(FB_MIRROR_PATH, O_CREAT | O_RDWR | O_TRUNC, 0666);
			if (capture_shm_fd >= 0) {
				// Advisory lock marks the mirror as live: the screenshot daemon
				// treats an unlocked mirror as a leftover from a dead process.
				// The kernel releases it on any exit, including SIGKILL.
				capture_lock_held = (flock(capture_shm_fd, LOCK_EX | LOCK_NB) == 0);
				if (ftruncate(capture_shm_fd, capture_frame_size) == 0) {
					capture_shm_ptr = mmap(NULL, capture_frame_size,
										   PROT_READ | PROT_WRITE, MAP_SHARED,
										   capture_shm_fd, 0);
					if (capture_shm_ptr == MAP_FAILED)
						capture_shm_ptr = NULL;
				}
				if (capture_shm_ptr) {
					FILE* inf = fopen(FB_MIRROR_INFO_PATH, "w");
					if (inf) {
						fprintf(inf, "%dx%d\n", vid_device_width, vid_device_height);
						fclose(inf);
					}
				}
			}
		}
		// Start worker thread
		if (!capture_worker_running && capture_buf_a && capture_buf_b) {
			capture_worker_quit = false;
			capture_worker_has_frame = false;
			if (pthread_create(&capture_worker_thread, NULL, capture_worker_func, NULL) == 0)
				capture_worker_running = true;
		}
		if (capture_buf_a && capture_buf_b)
			capture_active = true;
	} else if (!needed && capture_active) {
		// Stop worker thread
		if (capture_worker_running) {
			pthread_mutex_lock(&capture_worker_mutex);
			capture_worker_quit = true;
			pthread_cond_signal(&capture_worker_cond);
			pthread_mutex_unlock(&capture_worker_mutex);
			pthread_join(capture_worker_thread, NULL);
			capture_worker_running = false;
		}
		if (capture_shm_ptr) {
			munmap(capture_shm_ptr, capture_frame_size);
			capture_shm_ptr = NULL;
		}
		if (capture_shm_fd >= 0) {
			close(capture_shm_fd);
			capture_shm_fd = -1;
			capture_lock_held = false;
		}
		if (capture_buf_a) {
			free(capture_buf_a);
			capture_buf_a = NULL;
		}
		if (capture_buf_b) {
			free(capture_buf_b);
			capture_buf_b = NULL;
		}
		unlink(FB_MIRROR_PATH);
		unlink(FB_MIRROR_INFO_PATH);
		capture_active = false;
	}
}

static uint32_t capture_mono_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

// Called from the shared input poll (PAD_poll): lets an idle dirty-flag app
// notice the OSD screenshot/recorder toggles without waiting for a
// user-driven redraw. Re-presents the current layer stack once so
// VID_captureCheck()/VID_captureWrite() run and publish a frame even when nothing
// else would flip.
void PLAT_pokeCapture(void) {
	if (strcmp(PLATFORM, "tg5050") != 0)
		return;
	if (capture_active || !vid.renderer)
		return;
	static uint32_t poke_last_ms = 0;
	uint32_t now_ms = capture_mono_ms();
	if (now_ms - poke_last_ms < 500)
		return;
	// An app that is flipping on its own will activate capture through the
	// normal flip path; only step in when the screen has genuinely gone idle,
	// so we never inject an out-of-band present mid-render.
	if (capture_flip_ms && now_ms - capture_flip_ms < 1000)
		return;
	poke_last_ms = now_ms;
	if (capture_tool_running())
		PLAT_GPU_Flip();
}

void VID_captureWrite(void) {
	if (!capture_active || !capture_buf_a)
		return;

	// The activation-time flock can lose a race against the daemon's brief
	// liveness probe; retry until held so the mirror reads as live.
	if (!capture_lock_held && capture_shm_fd >= 0)
		capture_lock_held = (flock(capture_shm_fd, LOCK_EX | LOCK_NB) == 0);

	// Time-based rate limiting at ~30fps
	uint32_t now_ms = capture_mono_ms();
	if (now_ms - capture_last_ms < 33)
		return;

	// Skip expensive GPU readback if worker is still busy with previous frame.
	// This avoids unnecessary GPU pipeline stalls during gameplay.
	if (capture_worker_has_frame)
		return;

	capture_last_ms = now_ms;

	int w = vid_device_width;
	int h = vid_device_height;

	// GPU readback into buf_a (must happen on render thread).
	// Always use glReadPixels — works for both SDL renderer and raw GL paths.
	// Returns bottom-to-top RGBA consistently; ffmpeg handles vflip at encode time.
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, capture_buf_a);

	// Hand off to worker: swap buffers and signal
	pthread_mutex_lock(&capture_worker_mutex);
	if (!capture_worker_has_frame) {
		uint8_t* tmp = capture_buf_a;
		capture_buf_a = capture_buf_b;
		capture_buf_b = tmp;
		capture_worker_has_frame = true;
		pthread_cond_signal(&capture_worker_cond);
	}
	pthread_mutex_unlock(&capture_worker_mutex);
}

void VID_captureQuit(void) {
	// Stop worker thread before freeing buffers
	if (capture_worker_running) {
		pthread_mutex_lock(&capture_worker_mutex);
		capture_worker_quit = true;
		pthread_cond_signal(&capture_worker_cond);
		pthread_mutex_unlock(&capture_worker_mutex);
		pthread_join(capture_worker_thread, NULL);
		capture_worker_running = false;
		capture_worker_quit = false;
		capture_worker_has_frame = false;
	}
	if (capture_buf_a) {
		free(capture_buf_a);
		capture_buf_a = NULL;
	}
	if (capture_buf_b) {
		free(capture_buf_b);
		capture_buf_b = NULL;
	}
	if (capture_shm_ptr) {
		munmap(capture_shm_ptr, capture_frame_size);
		capture_shm_ptr = NULL;
	}
	if (capture_shm_fd >= 0) {
		// This process owned the mirror: remove it so the screenshot daemon
		// can't capture a stale frame after we're gone (e.g. inside a
		// third-party pak launched from here).
		close(capture_shm_fd);
		capture_shm_fd = -1;
		capture_lock_held = false;
		unlink(FB_MIRROR_PATH);
		unlink(FB_MIRROR_INFO_PATH);
	}
	capture_active = false;
}

// The last frame without toasts or indicators on it (the in-game menu's
// background, save-state and Game Switcher pictures): redraws it once with
// the notification pass skipped. Falls back to the plain capture when there
// is no frame to redraw.
unsigned char* PLAT_GL_screenCaptureClean(int* outWidth, int* outHeight) {
	vid_clean_capture = true;
	vid_clean_pixels = NULL;
	PLAT_GL_Swap();
	vid_clean_capture = false;
	if (!vid_clean_pixels)
		return PLAT_GL_screenCapture(outWidth, outHeight);
	unsigned char* pixels = vid_clean_pixels;
	vid_clean_pixels = NULL;
	if (outWidth)
		*outWidth = vid_clean_w;
	if (outHeight)
		*outHeight = vid_clean_h;
	return pixels; // caller must free
}

// flipping image upside down
static void PLAT_pixelFlipper(uint8_t* pixels, int width, int height) {
	const int rowBytes = width * 4;
	uint8_t* rowTop;
	uint8_t* rowBottom;

	for (int y = 0; y < height / 2; ++y) {
		rowTop = pixels + y * rowBytes;
		rowBottom = pixels + (height - 1 - y) * rowBytes;

		int x = 0;
// NEON optimization for compatible ARM architectures
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
		for (; x + 15 < rowBytes; x += 16) {
			uint8x16_t top = vld1q_u8(rowTop + x);
			uint8x16_t bottom = vld1q_u8(rowBottom + x);

			vst1q_u8(rowTop + x, bottom);
			vst1q_u8(rowBottom + x, top);
		}
#endif
		for (; x < rowBytes; ++x) {
			uint8_t temp = rowTop[x];
			rowTop[x] = rowBottom[x];
			rowBottom[x] = temp;
		}
	}
}

unsigned char* PLAT_GL_screenCapture(int* outWidth, int* outHeight) {
	glViewport(0, 0, vid_device_width, vid_device_height);
	GLint viewport[4];
	glGetIntegerv(GL_VIEWPORT, viewport);

	int width = viewport[2];
	int height = viewport[3];

	if (outWidth)
		*outWidth = width;
	if (outHeight)
		*outHeight = height;

	unsigned char* pixels = malloc(width * height * 4); // RGBA
	if (!pixels)
		return NULL;

	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);

	PLAT_pixelFlipper(pixels, width, height);

	return pixels; // caller must free
}
