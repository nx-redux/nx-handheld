// Desktop build of the Media Player (UI only): the FfplayEngine_* API (ffplay_engine.h)
// without ffplay. The device's ffplay_engine.c forks SDCARD/.system/shared/bin/ffplay, a
// patched FFmpeg 6.1 ffplay (include/ffplay/ffplay.c) that takes over the display, plays
// the file and draws its own OSD. The desktop build drops ffplay_engine.c (Makefile
// mediaplayer_DROP) and links this file instead: the "player" runs in-process on the
// tool's own screen, with
//   - no decoding and no audio: a placeholder picture (the title, "no video on the
//     desktop") where the video would be, black around it;
//   - ffplay's OSD, drawn the way its osd_draw() does (same pixel sizes, the same 5x7
//     bitmap digits, colours and alpha): the title bar on top, the time "0:12 / 1:35",
//     "PAUSED" and the progress bar with its playhead at the bottom; shown at the start
//     and on every control, hidden after 4 s unless paused;
//   - a clock that runs in real time from the start position (resume), stops while
//     paused, and ends playback at the duration (-autoexit). The duration comes from
//     the container header (desktop_media_probe.c: MP4/MOV, Matroska/WebM, AVI); without
//     one (TS, FLV, a stream) the time runs alone and B ends it;
//   - ffplay's controls (its SDL_JOYBUTTONDOWN / SDL_JOYHATMOTION map), read through
//     PAD: B quit, A pause, X OSD on/off, Y aspect AUTO / 16:9 / 4:3 (the label for 2 s
//     and the placeholder's shape), L1/R1 -60/+60 s, LEFT/RIGHT -10/+10 s with ffplay's
//     hold repeat (400 ms, then every 150 ms), UP (audio track) and DOWN (subtitle)
//     logged only, as there are no tracks.
// The last position is kept in memory for FfplayEngine_getLastPosition (the device reads
// /tmp/ffplay.pos), so module_player's resume works as on the device.
// Idle cost: the loop runs at GFX_sync's frame pace and redraws only when the second,
// the OSD or a control changes (about once a second while the OSD shows, never once it
// hides).
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "ffplay_engine.h"
#include "desktop_media_probe.h"

// SDL's dummy audio driver: mediaplayer.c's tg5050 codec warm-up opens and closes an SDL
// audio device at start; on the desktop nothing should reach CoreAudio
__attribute__((constructor)) static void desktop_ffplay_audio(void) {
	setenv("SDL_AUDIODRIVER", "dummy", 1);
	setenv("SDL_AUDIO_DRIVER", "dummy", 1); // the SDL3 / sdl2-compat name
}

static volatile sig_atomic_t stop_requested = 0; // sticky (FfplayEngine_signalStop)
static bool last_failed = false;
static bool have_last_pos = false;
static int last_pos_sec = 0, last_dur_sec = 0;

// ffplay.c's OSD geometry (device pixels)
#define OSD_TIMEOUT_US 4000000
#define ASPECT_OSD_DURATION_US 2000000
#define OSD_BAR_HEIGHT 8
#define OSD_MARGIN 24
#define OSD_BG_HEIGHT 96
#define OSD_TEXT_Y_OFFSET 16
#define OSD_TITLE_HEIGHT 68
#define HAT_REPEAT_DELAY_US 400000
#define HAT_REPEAT_INTERVAL_US 150000

static int64_t now_us(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

// ffplay.c's 5x7 bitmap font (digits, ':', '/', ' ', '-', and P A U S E D T O)
static const unsigned char font_5x7[][7] = {
	{0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
	{0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
	{0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F},
	{0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E},
	{0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
	{0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
	{0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
	{0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
	{0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
	{0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
	{0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00},
	{0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10},
	{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
	{0x00, 0x00, 0x00, 0x0E, 0x00, 0x00, 0x00},
	{0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
	{0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
	{0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
	{0x0E, 0x11, 0x10, 0x0E, 0x01, 0x11, 0x0E},
	{0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
	{0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
	{0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
	{0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
};

static int font_char_index(char c) {
	if (c >= '0' && c <= '9')
		return c - '0';
	const char* sym = ":/ -PAUSEDTO";
	const char* p = strchr(sym, c);
	return (c && p) ? 10 + (int)(p - sym) : 12;
}

// a filled rectangle blended over dst (the screen has no alpha channel to fill with)
static void fill_rgba(SDL_Surface* dst, SDL_Rect r, int cr, int cg, int cb, int a) {
	if (r.w <= 0 || r.h <= 0)
		return;
	if (a >= 255) {
		SDL_FillRect(dst, &r, SDL_MapRGB(dst->format, cr, cg, cb));
		return;
	}
	SDL_Surface* tmp = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (!tmp)
		return;
	SDL_FillRect(tmp, NULL, SDL_MapRGBA(tmp->format, cr, cg, cb, a));
	SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_BLEND);
	SDL_BlitSurface(tmp, NULL, dst, &r);
	SDL_FreeSurface(tmp);
}

// ffplay's osd_draw_text: each lit font pixel a scale x scale square. The device draws
// them at alpha 230 over its bars; here at full alpha over the same bars.
static void osd_draw_text(SDL_Surface* dst, int x, int y, const char* text, int scale, int r, int g, int b) {
	Uint32 c = SDL_MapRGB(dst->format, r, g, b);
	for (; *text; text++, x += 6 * scale) {
		const unsigned char* glyph = font_5x7[font_char_index(*text)];
		for (int row = 0; row < 7; row++)
			for (int col = 0; col < 5; col++)
				if (glyph[row] & (0x10 >> col))
					SDL_FillRect(dst, &(SDL_Rect){x + col * scale, y + row * scale, scale, scale}, c);
	}
}

static void format_time(char* buf, size_t n, double secs) {
	int total = secs < 0 ? 0 : (int)secs;
	int h = total / 3600, m = (total % 3600) / 60, s = total % 60;
	if (h > 0)
		snprintf(buf, n, "%d:%02d:%02d", h, m, s);
	else
		snprintf(buf, n, "%d:%02d", m, s);
}

// a text line blitted centred at cy, clipped to max_w
static void blit_text(SDL_Surface* dst, TTF_Font* f, const char* text, SDL_Color color, int x, int cy, int max_w, bool center) {
	if (!f || !text || !text[0])
		return;
	SDL_Surface* s = GFX_renderText(f, text, color);
	if (!s)
		return;
	SDL_Rect src = {0, 0, s->w < max_w ? s->w : max_w, s->h};
	SDL_Rect at = {center ? x - src.w / 2 : x, cy - s->h / 2, 0, 0};
	SDL_BlitSurface(s, &src, dst, &at);
	SDL_FreeSurface(s);
}

typedef struct {
	const FfplayConfig* cfg;
	char title[256];
	double dur;		 // 0 = unknown
	double base_pos; // position at base_time
	int64_t base_time;
	bool paused;
	bool osd_visible;
	int64_t osd_last_activity;
	int aspect_mode; // 0 AUTO, 1 16:9, 2 4:3
	int64_t aspect_osd_until;
} Player;

static double player_pos(const Player* p) {
	if (p->paused)
		return p->base_pos;
	return p->base_pos + (double)(now_us() - p->base_time) / 1e6;
}

static void osd_show(Player* p) {
	p->osd_visible = true;
	p->osd_last_activity = now_us();
}

static void player_seek(Player* p, double incr) {
	double pos = player_pos(p) + incr;
	if (pos < 0)
		pos = 0;
	p->base_pos = pos; // (past the end: the next tick ends playback, as ffplay's EOF does)
	p->base_time = now_us();
	LOG_info("[desktop] media: seek %+.0f s -> %.0f s\n", incr, pos);
}

static void player_draw(SDL_Surface* screen, const Player* p, double pos) {
	int w = screen->w, h = screen->h;
	SDL_FillRect(screen, NULL, SDL_MapRGB(screen->format, 0, 0, 0));

	// the picture area: the whole screen for AUTO (fit, as the device scales the
	// video), else the forced aspect letterboxed
	SDL_Rect pic = {0, 0, w, h};
	if (p->aspect_mode) {
		double ar = p->aspect_mode == 1 ? 16.0 / 9.0 : 4.0 / 3.0;
		int pw = w, ph = (int)(w / ar);
		if (ph > h) {
			ph = h;
			pw = (int)(h * ar);
		}
		pic = (SDL_Rect){(w - pw) / 2, (h - ph) / 2, pw, ph};
	}
	SDL_FillRect(screen, &pic, SDL_MapRGB(screen->format, 28, 30, 36));
	// in the upper part of the picture, clear of the centred aspect label
	int cy = pic.y + pic.h * 3 / 8;
	blit_text(screen, font.large, p->title, (SDL_Color){230, 230, 230, 255}, w / 2, cy - SCALE1(14), pic.w - 2 * OSD_MARGIN, true);
	blit_text(screen, font.small,
			  p->cfg->is_stream ? "Live stream: no video or audio in the desktop app" : "No video or audio in the desktop app",
			  (SDL_Color){150, 150, 150, 255}, w / 2, cy + SCALE1(10), pic.w - 2 * OSD_MARGIN, true);

	int64_t t = now_us();
	bool osd = p->paused || (p->osd_visible && t - p->osd_last_activity <= OSD_TIMEOUT_US);
	if (osd) {
		// title bar (top)
		fill_rgba(screen, (SDL_Rect){0, 0, w, OSD_TITLE_HEIGHT}, 0, 0, 0, 180);
		blit_text(screen, font.large, p->title, (SDL_Color){255, 255, 255, 255}, OSD_MARGIN, OSD_TITLE_HEIGHT / 2,
				  w - 2 * OSD_MARGIN, false);
		// bottom bar: time, PAUSED, progress
		fill_rgba(screen, (SDL_Rect){0, h - OSD_BG_HEIGHT, w, OSD_BG_HEIGHT}, 0, 0, 0, 180);
		char cur[32], total[32], line[80];
		format_time(cur, sizeof(cur), pos);
		if (p->dur > 0) {
			format_time(total, sizeof(total), p->dur);
			snprintf(line, sizeof(line), "%s / %s", cur, total);
		} else {
			snprintf(line, sizeof(line), "%s", cur);
		}
		int ts = 4;
		osd_draw_text(screen, OSD_MARGIN, h - OSD_BG_HEIGHT + OSD_TEXT_Y_OFFSET, line, ts, 255, 255, 255);
		if (p->paused)
			osd_draw_text(screen, w - OSD_MARGIN - 6 * 6 * ts, h - OSD_BG_HEIGHT + OSD_TEXT_Y_OFFSET, "PAUSED", ts, 255, 200, 0);
		int bar_x = OSD_MARGIN, bar_w = w - 2 * OSD_MARGIN, bar_y = h - OSD_MARGIN / 2 - OSD_BAR_HEIGHT;
		fill_rgba(screen, (SDL_Rect){bar_x, bar_y, bar_w, OSD_BAR_HEIGHT}, 80, 80, 80, 200);
		if (p->dur > 0) {
			double frac = pos / p->dur;
			frac = frac < 0 ? 0 : frac > 1 ? 1
										   : frac;
			int fill_w = (int)(bar_w * frac);
			SDL_FillRect(screen, &(SDL_Rect){bar_x, bar_y, fill_w, OSD_BAR_HEIGHT}, SDL_MapRGB(screen->format, 255, 255, 255));
			int dot = OSD_BAR_HEIGHT + 6;
			SDL_FillRect(screen, &(SDL_Rect){bar_x + fill_w - dot / 2, bar_y - (dot - OSD_BAR_HEIGHT) / 2, dot, dot},
						 SDL_MapRGB(screen->format, 255, 255, 255));
		}
	}

	if (p->aspect_osd_until > t) {
		const char* label = p->aspect_mode == 1 ? "16:9" : p->aspect_mode == 2 ? "4:3"
																			   : "AUTO";
		int scale = 4, lw = (int)strlen(label) * 6 * scale, lh = 7 * scale;
		int lx = (w - lw) / 2, ly = (h - lh) / 2;
		fill_rgba(screen, (SDL_Rect){lx - 12, ly - 8, lw + 24, lh + 16}, 0, 0, 0, 180);
		osd_draw_text(screen, lx, ly, label, scale, 255, 255, 255);
	}
}

// What the screen shows: changes when the second, the OSD or the aspect label does
static int64_t view_key(const Player* p, double pos) {
	int64_t t = now_us();
	bool osd = p->paused || (p->osd_visible && t - p->osd_last_activity <= OSD_TIMEOUT_US);
	bool label = p->aspect_osd_until > t;
	// the second is only visible while the OSD is
	int64_t sec = osd ? (int64_t)floor(pos) : -1;
	return (sec + 2) * 8 + (osd ? 4 : 0) + (label ? 2 : 0) + (p->paused ? 1 : 0);
}

int FfplayEngine_play(FfplayConfig* config) {
	if (!config || config->path[0] == '\0')
		return -1;
	LOG_info("[desktop] media: playing %s (UI only: no decoding, no audio)\n", config->path);
	// stop_requested is never cleared: a quit signal is final, as the device's
	// ffplay_stop is (one before this call ends it at once)
	last_failed = false;
	have_last_pos = false;

	SDL_Surface* screen = GFX_getScreen();
	if (!screen)
		return -1;
	GFX_clearLayers(LAYER_SCROLLTEXT);

	Player p = {0};
	p.cfg = config;
	if (config->title[0]) {
		snprintf(p.title, sizeof(p.title), "%s", config->title);
	} else { // ffplay's osd_get_title: the file name without its extension
		const char* slash = strrchr(config->path, '/');
		snprintf(p.title, sizeof(p.title), "%s", slash ? slash + 1 : config->path);
		char* dot = strrchr(p.title, '.');
		if (dot && dot != p.title)
			*dot = '\0';
	}
	p.dur = config->is_stream ? 0 : DesktopMedia_probeDuration(config->path);
	p.base_pos = config->start_position_sec > 0 ? config->start_position_sec : 0;
	p.base_time = now_us();
	osd_show(&p); // ffplay shows the OSD briefly at playback start
	// (subtitle_path alone is the video itself, for embedded subtitles if it has any)
	if (config->subtitle_count > 0)
		LOG_info("[desktop] media: %d external subtitle file(s) (not drawn on the desktop)\n", config->subtitle_count);

	int hat_dir = 0; // -1 LEFT, +1 RIGHT while held
	bool hat_repeating = false;
	int64_t hat_last_seek = 0;
	int64_t shown = -1;
	bool force = true;
	double pos = p.base_pos;

	while (!stop_requested) {
		GFX_startFrame();
		PAD_poll();

		if (PAD_justPressed(BTN_B))
			break;
		if (PAD_justPressed(BTN_A)) {
			pos = player_pos(&p);
			p.paused = !p.paused;
			p.base_pos = pos;
			p.base_time = now_us();
			osd_show(&p);
			force = true;
		}
		if (PAD_justPressed(BTN_X)) {
			if (p.osd_visible && now_us() - p.osd_last_activity <= OSD_TIMEOUT_US)
				p.osd_visible = false;
			else
				osd_show(&p);
			force = true;
		}
		if (PAD_justPressed(BTN_Y)) {
			p.aspect_mode = (p.aspect_mode + 1) % 3;
			p.aspect_osd_until = now_us() + ASPECT_OSD_DURATION_US;
			force = true;
		}
		if (PAD_justPressed(BTN_L1) || PAD_justPressed(BTN_R1)) {
			osd_show(&p);
			player_seek(&p, PAD_justPressed(BTN_L1) ? -60.0 : 60.0);
			force = true;
		}
		if (PAD_justPressed(BTN_DPAD_LEFT) || PAD_justPressed(BTN_DPAD_RIGHT)) {
			hat_dir = PAD_justPressed(BTN_DPAD_LEFT) ? -1 : 1;
			hat_repeating = false;
			hat_last_seek = now_us();
			osd_show(&p);
			player_seek(&p, hat_dir * 10.0);
			force = true;
		} else if (hat_dir && PAD_isPressed(hat_dir < 0 ? BTN_DPAD_LEFT : BTN_DPAD_RIGHT)) {
			// ffplay's hold repeat: the first repeat after 400 ms, then every 150 ms
			int64_t t = now_us();
			if (t - hat_last_seek >= (hat_repeating ? HAT_REPEAT_INTERVAL_US : HAT_REPEAT_DELAY_US)) {
				hat_repeating = true;
				hat_last_seek = t;
				osd_show(&p);
				player_seek(&p, hat_dir * 10.0);
				force = true;
			}
		} else {
			hat_dir = 0;
		}
		if (PAD_justPressed(BTN_DPAD_UP))
			LOG_info("[desktop] media: UP (next audio track): no tracks on the desktop\n");
		if (PAD_justPressed(BTN_DPAD_DOWN))
			LOG_info("[desktop] media: DOWN (next subtitle): no subtitles drawn on the desktop\n");

		// sleep / power off, as keymon does over ffplay on the device
		bool pwr_dirty = false;
		IndicatorType ind = INDICATOR_NONE;
		PWR_update(&pwr_dirty, &ind, NULL, NULL);
		if (pwr_dirty)
			force = true;

		pos = player_pos(&p);
		if (p.dur > 0 && pos >= p.dur) { // -autoexit
			pos = p.dur;
			break;
		}

		int64_t key = view_key(&p, pos);
		if (force || key != shown) {
			player_draw(screen, &p, pos);
			GFX_flip(screen);
			shown = key;
			force = false;
		} else {
			GFX_sync();
		}
	}

	if (!config->is_stream) { // the device writes -posfile for local files only
		last_pos_sec = (int)pos;
		last_dur_sec = (int)p.dur;
		have_last_pos = true;
	}
	LOG_info("[desktop] media: stopped at %d s of %d s\n", (int)pos, (int)p.dur);
	PAD_reset();
	return 0;
}

bool FfplayEngine_lastFailed(void) {
	return last_failed;
}

void FfplayEngine_signalStop(void) {
	stop_requested = 1; // async-signal-safe: the play loop checks it every frame
}

bool FfplayEngine_getLastPosition(int* pos_sec, int* dur_sec) {
	if (!have_last_pos)
		return false;
	if (pos_sec)
		*pos_sec = last_pos_sec;
	if (dur_sec)
		*dur_sec = last_dur_sec > 0 ? last_dur_sec : 0;
	return true;
}
