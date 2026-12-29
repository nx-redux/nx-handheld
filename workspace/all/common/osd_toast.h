#ifndef OSD_TOAST_H
#define OSD_TOAST_H

// Toast rendered by trimui_osdd, for the capture tools that have no UI of
// their own. Header-only, no SDL.

#include <stdio.h>

#define OSD_TOAST_PATH "/tmp/trimui_osd/osd_toast_msg"

// Toast size:1 draws the 400px-wide bg_msg_w2.png background
#define TOAST_BG_WIDTH 400

static inline int osd_screen_width(void) {
	int w = 1280;
	FILE* f = fopen("/sys/class/graphics/fb0/virtual_size", "r");
	if (f) {
		int fw = 0;
		if (fscanf(f, "%d", &fw) == 1 && fw > 0)
			w = fw;
		fclose(f);
	}
	return w;
}

// Ignored silently if the daemon isn't running
static inline void osd_toast(const char* msg, int duration_ms) {
	FILE* f = fopen(OSD_TOAST_PATH, "w");
	if (!f)
		return;
	fprintf(f,
			"{\n"
			"    \"type\":\"default\",\n"
			"    \"id\":\"com.trimui.osd.msg.default\",\n"
			"    \"duration\":%d,\n"
			"    \"size\":1,\n"
			"    \"x\":%d,\n"
			"    \"y\":500,\n"
			"    \"w\":300,\n"
			"    \"h\":80,\n"
			"    \"message\":\"%s\",\n"
			"    \"font\":\"\",\n"
			"    \"bg\":\"\",\n"
			"    \"icon\":\"\",\n"
			"    \"fontsize\":24,\n"
			"    \"fontcolor\":\"FFFFFFFF\"\n"
			"}\n",
			duration_ms, (osd_screen_width() - TOAST_BG_WIDTH) / 2, msg);
	fclose(f);
}

#endif // OSD_TOAST_H
