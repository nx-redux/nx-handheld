// make -C workspace/desktop test
// desktop_ffplay.c's loop against fake GFX/PAD/PWR (no window, no shm):
//   1. a quit signal that arrives before FfplayEngine_play is sticky, as the device's
//      ffplay_stop is: play returns at once instead of running until B (a live stream
//      would otherwise hang the app's Stop);
//   2. without one, B ends playback and the position is reported for resume;
//   3. a stream reports no position (ffplay writes -posfile for local files only).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "api.h"
#include "ffplay_engine.h"

GFX_Fonts font;
int is_brick = 1, is_brickpro = 0; // SCALE1 reads these (platform.h)
float ui_scale = 1;
static SDL_Surface* screen;
static int frames, press_b_at = -1;

void LOG_note(int level, const char* fmt, ...) {
	(void)level;
	(void)fmt;
}
SDL_Surface* GFX_getScreen(void) {
	return screen;
}
void GFX_clearLayers(int layer) {
	(void)layer;
}
void GFX_startFrame(void) {}
void GFX_flip(SDL_Surface* s) {
	(void)s;
}
void GFX_sync(void) {}
SDL_Surface* GFX_renderText(TTF_Font* f, const char* t, SDL_Color c) {
	(void)f;
	(void)t;
	(void)c;
	return NULL;
}
void PAD_poll(void) {
	frames++;
}
void PAD_reset(void) {}
int PAD_justPressed(int btn) {
	return btn == BTN_B && frames == press_b_at;
}
int PAD_isPressed(int btn) {
	(void)btn;
	return 0;
}
void PWR_update(bool* dirty, IndicatorType* s, PWR_callback_t a, PWR_callback_t b) {
	(void)dirty;
	(void)s;
	(void)a;
	(void)b;
	// a runaway loop: fail instead of spinning forever
	assert(frames < 100000);
}

int main(void) {
	screen = SDL_CreateRGBSurfaceWithFormat(0, 64, 48, 32, SDL_PIXELFORMAT_XRGB8888);
	assert(screen);
	FfplayConfig cfg;
	memset(&cfg, 0, sizeof(cfg));
	snprintf(cfg.path, sizeof(cfg.path), "/nonexistent/clip.mp4");
	cfg.start_position_sec = 42;

	// 2. normal playback, B on the 5th frame: position = the start (well under 1 s on)
	frames = 0;
	press_b_at = 5;
	assert(FfplayEngine_play(&cfg) == 0);
	assert(frames == 5);
	int pos = -1, dur = -1;
	assert(FfplayEngine_getLastPosition(&pos, &dur));
	assert(pos == 42 && dur == 0);

	// 3. a stream: no position
	cfg.is_stream = true;
	frames = 0;
	assert(FfplayEngine_play(&cfg) == 0);
	assert(!FfplayEngine_getLastPosition(&pos, &dur));

	// 1. stop requested before play (the quit signal raced the fork on the device):
	// never enters the loop, and stays requested for the next play too
	frames = 0;
	press_b_at = -1; // B never pressed
	FfplayEngine_signalStop();
	assert(FfplayEngine_play(&cfg) == 0);
	assert(frames == 0);
	assert(FfplayEngine_play(&cfg) == 0);
	assert(frames == 0);
	assert(!FfplayEngine_lastFailed());

	SDL_FreeSurface(screen);
	printf("test_ffplay_stub: OK\n");
	return 0;
}
