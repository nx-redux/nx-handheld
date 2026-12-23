// The debug HUD: a bitmap font drawn into the frame, or for a GPU core into a buffer shown over it.

#include "ma_internal.h"
#include "ma_debug_hud.h"
#include "ma_emutime.h"
#include "hwr_plat.h"
#include <math.h>

static const char* bitmap_font[] = {
	['0'] =
		" 111 "
		"1   1"
		"1   1"
		"1  11"
		"1 1 1"
		"11  1"
		"1   1"
		"1   1"
		" 111 ",
	['1'] =
		"   1 "
		" 111 "
		"   1 "
		"   1 "
		"   1 "
		"   1 "
		"   1 "
		"   1 "
		"   1 ",
	['2'] =
		" 111 "
		"1   1"
		"    1"
		"   1 "
		"  1  "
		" 1   "
		"1    "
		"1    "
		"11111",
	['3'] =
		" 111 "
		"1   1"
		"    1"
		"    1"
		" 111 "
		"    1"
		"    1"
		"1   1"
		" 111 ",
	['4'] =
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"11111"
		"    1"
		"    1",
	['5'] =
		"11111"
		"1    "
		"1    "
		"1111 "
		"    1"
		"    1"
		"    1"
		"1   1"
		" 111 ",
	['6'] =
		" 111 "
		"1    "
		"1    "
		"1111 "
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		" 111 ",
	['7'] =
		"11111"
		"    1"
		"    1"
		"   1 "
		"  1  "
		"  1  "
		"  1  "
		"  1  "
		"  1  ",
	['8'] =
		" 111 "
		"1   1"
		"1   1"
		"1   1"
		" 111 "
		"1   1"
		"1   1"
		"1   1"
		" 111 ",
	['9'] =
		" 111 "
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		" 1111"
		"    1"
		"    1"
		" 111 ",
	['.'] =
		"     "
		"     "
		"     "
		"     "
		"     "
		"     "
		"     "
		" 11  "
		" 11  ",
	[','] =
		"     "
		"     "
		"     "
		"     "
		"     "
		"     "
		"  1  "
		"  1  "
		" 1   ",
	[' '] =
		"     "
		"     "
		"     "
		"     "
		"     "
		"     "
		"     "
		"     "
		"     ",
	['('] =
		"   1 "
		"  1  "
		" 1   "
		" 1   "
		" 1   "
		" 1   "
		" 1   "
		"  1  "
		"   1 ",
	[')'] =
		" 1   "
		"  1  "
		"   1 "
		"   1 "
		"   1 "
		"   1 "
		"   1 "
		"  1  "
		" 1   ",
	['/'] =
		"   1 "
		"   1 "
		"   1 "
		"  1  "
		"  1  "
		"  1  "
		" 1   "
		" 1   "
		" 1   ",
	['x'] =
		"     "
		"     "
		"1   1"
		"1   1"
		" 1 1 "
		"  1  "
		" 1 1 "
		"1   1"
		"1   1",
	['%'] =
		" 1   "
		"1 1  "
		"1 1 1"
		" 1 1 "
		"  1  "
		" 1 1 "
		"1 1 1"
		"  1 1"
		"   1 ",
	['-'] =
		"     "
		"     "
		"     "
		"     "
		" 111 "
		"     "
		"     "
		"     "
		"     ",
	['c'] =
		"     "
		"     "
		" 111 "
		"1   1"
		"1    "
		"1    "
		"1    "
		"1   1"
		" 111 ",
	['m'] =
		"     "
		"     "
		"11 11"
		"1 1 1"
		"1 1 1"
		"1   1"
		"1   1"
		"1   1"
		"1   1",
	['z'] =
		"     "
		"     "
		"     "
		"11111"
		"   1 "
		"  1  "
		" 1   "
		"1    "
		"11111",
	['h'] =
		"     "
		"1    "
		"1    "
		"1    "
		"1111 "
		"1   1"
		"1   1"
		"1   1"
		"1   1",
	['D'] =
		"1111 "
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1111 ",
	['J'] =
		"  111"
		"    1"
		"    1"
		"    1"
		"    1"
		"1   1"
		"1   1"
		"1   1"
		" 111 ",
	['A'] =
		"  1  "
		" 1 1 "
		"1   1"
		"1   1"
		"11111"
		"1   1"
		"1   1"
		"1   1"
		"1   1",
	['M'] =
		"1   1"
		"11 11"
		"1 1 1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1   1",
	[':'] =
		"     "
		"     "
		"  1  "
		"     "
		"     "
		"     "
		"  1  "
		"     "
		"     ",
	['B'] =
		"1111 "
		"1   1"
		"1   1"
		"1111 "
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"1111 ",
	['C'] =
		" 111 "
		"1   1"
		"1    "
		"1    "
		"1    "
		"1    "
		"1    "
		"1   1"
		" 111 ",
	['N'] =
		"1   1"
		"1   1"
		"11  1"
		"1   1"
		"1 1 1"
		"1   1"
		"1  11"
		"1   1"
		"1   1",
	['H'] =
		"1   1"
		"1   1"
		"1   1"
		"1   1"
		"11111"
		"1   1"
		"1   1"
		"1   1"
		"1   1",
};

static void drawRect(int x, int y, int w, int h, uint32_t c, uint32_t* data, int stride, int buf_w, int buf_h) {
	if (w <= 0 || h <= 0 || buf_w <= 0 || buf_h <= 0)
		return;
	int y0 = y;
	int y1 = y + h - 1;
	int x0 = x;
	int x1 = x + w - 1;
	int cx0 = x0 < 0 ? 0 : x0;
	int cx1 = x1 >= buf_w ? buf_w - 1 : x1;
	for (int _x = cx0; _x <= cx1; _x++) {
		if (y0 >= 0 && y0 < buf_h)
			data[_x + y0 * stride] = c;
		if (y1 >= 0 && y1 < buf_h)
			data[_x + y1 * stride] = c;
	}
	int cy0 = y0 < 0 ? 0 : y0;
	int cy1 = y1 >= buf_h ? buf_h - 1 : y1;
	for (int _y = cy0; _y <= cy1; _y++) {
		if (x0 >= 0 && x0 < buf_w)
			data[x0 + _y * stride] = c;
		if (x1 >= 0 && x1 < buf_w)
			data[x1 + _y * stride] = c;
	}
}

static void fillRect(int x, int y, int w, int h, uint32_t c, uint32_t* data, int stride, int buf_w, int buf_h) {
	if (w <= 0 || h <= 0 || buf_w <= 0 || buf_h <= 0)
		return;
	int x0 = x < 0 ? 0 : x;
	int y0 = y < 0 ? 0 : y;
	int x1 = (x + w > buf_w) ? buf_w : x + w;
	int y1 = (y + h > buf_h) ? buf_h : y + h;
	for (int _y = y0; _y < y1; _y++) {
		for (int _x = x0; _x < x1; _x++) {
			data[_x + _y * stride] = c;
		}
	}
}

static void blitBitmapText(char* text, int ox, int oy, uint32_t* data, int stride, int width, int height) {
#define DEBUG_CHAR_WIDTH 5
#define DEBUG_CHAR_HEIGHT 9
#define LETTERSPACING 1

	int len = strlen(text);
	int w = ((DEBUG_CHAR_WIDTH + LETTERSPACING) * len) - 1;
	int h = DEBUG_CHAR_HEIGHT;

	if (ox < 0)
		ox = width - w + ox;
	if (oy < 0)
		oy = height - h + oy;

	if (ox < 0)
		ox = 0;
	if (oy < 0)
		oy = 0;

	if (ox + w > width)
		w = width - ox;
	if (oy + h > height)
		h = height - oy;

	if (w <= 0 || h <= 0)
		return;

	fillRect(ox, oy, w, h, 0xFF000000, data, stride, width, height);

	data += oy * stride + ox;

	for (int y = 0; y < h; y++) {
		int current_x = 0;
		for (int i = 0; i < len; i++) {
			const char* c = bitmap_font[(unsigned char)text[i]];
			if (!c)
				c = bitmap_font[' '];
			for (int x = 0; x < DEBUG_CHAR_WIDTH; x++) {
				if (current_x >= w)
					break;

				if (c[y * DEBUG_CHAR_WIDTH + x] == '1') {
					data[y * stride + current_x] = 0xFFFFFFFF; // white
				}
				current_x++;
			}
			if (current_x >= w)
				break;
			current_x += LETTERSPACING;
		}
	}
}

static void drawGauge(int x, int y, float percent, int width, int height, uint32_t* data, int stride, int buf_w, int buf_h) {
	// Clamp percent to 0.0 - 1.0
	if (percent < 0.0f)
		percent = 0.0f;
	if (percent > 1.0f)
		percent = 1.0f;

	uint8_t red = (uint8_t)(percent * 255.0f);
	uint8_t green = (uint8_t)((1.0f - percent) * 255.0f);

	// 0xAABBGGRR
	uint32_t fillColor = 0xFF000000u | ((uint32_t)green << 8) | red;
	uint32_t borderColor = 0xFFFFFFFF; // white
	uint32_t bgColor = 0xFF000000;	   // black

	fillRect(x, y, width, height, bgColor, data, stride, buf_w, buf_h);

	int filledWidth = (int)(percent * width);
	fillRect(x, y, filledWidth, height, fillColor, data, stride, buf_w, buf_h);

	drawRect(x, y, width, height, borderColor, data, stride, buf_w, buf_h);
}

void drawDebugHud(const void* data, unsigned width, unsigned height, size_t pitch, enum retro_pixel_format fmt) {
	if (show_debug && !isnan(perf.ratio) && !isnan(perf.fps) && !isnan(perf.req_fps) && !isnan(perf.buffer_ms) &&
		perf.buffer_size >= 0 && perf.buffer_free >= 0 && SDL_GetTicks() > 5000) {
		int x = 2 + renderer.src_x;
		int y = 2 + renderer.src_y;
		char debug_text[250];
		int scale = renderer.scale;
		if (scale == -1)
			scale = 1; // nearest neighbor flag

		sprintf(debug_text, "%ix%i %ix %i/%i", renderer.src_w, renderer.src_h, scale, perf.samplerate_in, perf.samplerate_out);
		blitBitmapText(debug_text, x, y, (uint32_t*)data, pitch / 4, width, height);

		sprintf(debug_text, "%.03f/%i/%.0f/%i/%i/%i", perf.ratio,
				perf.buffer_size, perf.buffer_ms, perf.buffer_free, perf.buffer_target, perf.avg_buffer_free);
		blitBitmapText(debug_text, x, y + 14, (uint32_t*)data, pitch / 4, width,
					   height);

		sprintf(debug_text, "%i,%i %ix%i", renderer.dst_x, renderer.dst_y, renderer.src_w * scale, renderer.src_h * scale);
		blitBitmapText(debug_text, -x, y, (uint32_t*)data, pitch / 4, width, height);

		sprintf(debug_text, "%ix%i,%i", renderer.dst_w, renderer.dst_h, fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 8888 : 565);
		blitBitmapText(debug_text, -x, -y, (uint32_t*)data, pitch / 4, width, height);

		// Frame timing stats
		sprintf(debug_text, "%.1f/%.1f A:%.1f M:%.1f D:%d", perf.fps, perf.req_fps, perf.avg_frame_ms, perf.max_frame_ms, perf.frame_drops);
		blitBitmapText(debug_text, x, -y, (uint32_t*)data, pitch / 4, width, height);

		// CPU stats
		PLAT_getCPUSpeed();
		PLAT_getCPUTemp();
		sprintf(debug_text, "%.0f%%/%ihz/%ic", perf.cpu_usage, perf.cpu_speed, perf.cpu_temp);
		blitBitmapText(debug_text, x, -y - 14, (uint32_t*)data, pitch / 4, width, height);

		// GPU stats
		PLAT_getGPUUsage();
		PLAT_getGPUSpeed();
		PLAT_getGPUTemp();
		sprintf(debug_text, "%.0f%%/%ihz/%ic", perf.gpu_usage, perf.gpu_speed, perf.gpu_temp);
		blitBitmapText(debug_text, x, -y - 28, (uint32_t*)data, pitch / 4, width, height);

		if (currentshaderpass > 0) {
			sprintf(debug_text, "%i/%ix%i/%ix%i/%ix%i", currentshaderpass, currentshadersrcw, currentshadersrch, currentshadertexw, currentshadertexh, currentshaderdstw, currentshaderdsth);
			blitBitmapText(debug_text, x, -y - 42, (uint32_t*)data, pitch / 4, width, height);
		}

		if (perf.buffer_size > 0) {
			double buffer_fill = (double)(perf.buffer_size - perf.buffer_free) / (double)perf.buffer_size;
			drawGauge(x, y + 30, buffer_fill, width / 2, 8, (uint32_t*)data, pitch / 4, width, height);
		}
	}
}

// Debug HUD for a GPU core: the same text the software path draws into its
// frame, drawn into a transparent buffer the size of the frame and shown over
// the game. Refreshed every HWR_HUD_EVERY presents (the upload is ~1 MB), with
// one extra line: emulation speed from the core's audio rate, the figure that
// shows whether a GPU core keeps up (its presents/s alone can mislead).
#define HWR_HUD_EVERY 15
uint32_t* hwr_hud = NULL;
size_t hwr_hud_len = 0;
static int hwr_hud_shown = 0;

int video_hw_hud_prepare(unsigned width, unsigned height, unsigned present,
						 const void** out_rgba, int* out_w, int* out_h) {
	static unsigned long long speed_total = 0;
	static uint32_t speed_ms = 0;
	static int speed_pct = -1;
	if (!show_debug) {
		if (hwr_hud_shown) {
			hwr_hud_shown = 0;
			*out_rgba = NULL;
			*out_w = *out_h = 0;
			return 1;
		}
		return 0;
	}
	uint32_t now = SDL_GetTicks();
	if (speed_ms == 0 || now - speed_ms >= 1000) {
		unsigned long long total = EmuTime_totalFrames();
		if (speed_ms != 0 && core.sample_rate > 0)
			speed_pct = (int)((total - speed_total) * 1000.0 / (now - speed_ms) / core.sample_rate * 100.0 + 0.5);
		speed_total = total;
		speed_ms = now;
	}
	if (hwr_hud_shown && present % HWR_HUD_EVERY != 0)
		return 0;
	size_t needed = (size_t)width * height;
	if (hwr_hud_len < needed) {
		uint32_t* tmp = realloc(hwr_hud, needed * sizeof(uint32_t));
		if (!tmp)
			return 0;
		hwr_hud = tmp;
		hwr_hud_len = needed;
	}
	memset(hwr_hud, 0, needed * sizeof(uint32_t)); // transparent outside the text
	drawDebugHud(hwr_hud, width, height, width * sizeof(uint32_t), fmt);
	if (speed_pct >= 0 && SDL_GetTicks() > 5000) {
		char text[32];
		snprintf(text, sizeof(text), "EMU %d%%", speed_pct);
		blitBitmapText(text, 2 + renderer.src_x, 2 + renderer.src_y + 44, hwr_hud, width, width, height);
	}
	hwr_hud_shown = 1;
	*out_rgba = hwr_hud;
	*out_w = (int)width;
	*out_h = (int)height;
	return 1;
}

void video_hw_hud(unsigned width, unsigned height, unsigned present) {
	const void* rgba = NULL;
	int hw = 0, hh = 0;
	if (video_hw_hud_prepare(width, height, present, &rgba, &hw, &hh))
		PLAT_HWR_setHud(rgba, hw, hh);
}
