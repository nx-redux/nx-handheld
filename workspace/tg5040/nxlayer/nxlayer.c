/*
 * nxlayer: inspect and set the alpha mode of the Allwinner disp2 layers
 * (tg5040, /dev/disp).
 *
 *   nxlayer list            enabled layers of screen 0
 *   nxlayer alpha MODE [V]  set alpha_mode (0 pixel, 1 global, 2 global*pixel)
 *                           and optionally alpha_value on the app layer
 *
 * The app layer is the enabled layer showing /dev/fb0's buffer: the one SDL
 * and the GPU driver present to. Some ports draw with alpha 0 everywhere, and
 * with the firmware's pixel-alpha mode their frame comes out black (#364).
 */
#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* The disp2 uapi (include/video/sunxi_display2.h, linux-4.9 BSP). */
struct disp_rect {
	int x, y;
	unsigned int width, height;
};
struct disp_rectsz {
	unsigned int width, height;
};
struct disp_rect64 {
	long long x, y, width, height;
};
struct disp_fb_info {
	unsigned long long addr[3];
	struct disp_rectsz size[3];
	unsigned int align[3];
	int format;
	int color_space;
	unsigned int trd_right_addr[3];
	_Bool pre_multiply;
	struct disp_rect64 crop;
	int flags;
	int scan;
};
struct disp_layer_info {
	int mode;
	unsigned char zorder;
	unsigned char alpha_mode;
	unsigned char alpha_value;
	struct disp_rect screen_win;
	_Bool b_trd_out;
	int out_trd_mode;
	union {
		unsigned int color;
		struct disp_fb_info fb;
	};
	unsigned int id;
};
struct disp_layer_config {
	struct disp_layer_info info;
	_Bool enable;
	unsigned int channel;
	unsigned int layer_id;
};
#define DISP_LAYER_SET_CONFIG 0x47
#define DISP_LAYER_GET_CONFIG 0x48

#define CHANNELS 4
#define LAYERS 4

static int get(int fd, struct disp_layer_config* c, int ch, int ly) {
	unsigned long args[3];
	memset(c, 0, sizeof(*c));
	c->channel = ch;
	c->layer_id = ly;
	args[0] = 0; /* screen */
	args[1] = (unsigned long)c;
	args[2] = 1;
	return ioctl(fd, DISP_LAYER_GET_CONFIG, args);
}

static int set(int fd, struct disp_layer_config* c) {
	unsigned long args[3] = {0, (unsigned long)c, 1};
	return ioctl(fd, DISP_LAYER_SET_CONFIG, args);
}

/* Physical address of the buffer fb0 is showing, or 0. */
static unsigned long long fb0_addr(void) {
	struct fb_fix_screeninfo fix;
	struct fb_var_screeninfo var;
	int fd = open("/dev/fb0", O_RDONLY);
	if (fd < 0)
		return 0;
	if (ioctl(fd, FBIOGET_FSCREENINFO, &fix) || ioctl(fd, FBIOGET_VSCREENINFO, &var)) {
		close(fd);
		return 0;
	}
	close(fd);
	return fix.smem_start + (unsigned long long)var.yoffset * fix.line_length;
}

static int list(int fd) {
	unsigned long long fb = fb0_addr();
	printf("fb0 scanout 0x%llx\n", fb);
	for (int ch = 0; ch < CHANNELS; ch++)
		for (int ly = 0; ly < LAYERS; ly++) {
			struct disp_layer_config c;
			if (get(fd, &c, ch, ly) || !c.enable)
				continue;
			printf("ch %d layer %d z %u alpha_mode %u alpha_value %u mode %d fmt %d %ux%u win %d,%d %ux%u addr 0x%llx%s\n",
				   ch, ly, c.info.zorder, c.info.alpha_mode, c.info.alpha_value,
				   c.info.mode, c.info.fb.format, c.info.fb.size[0].width,
				   c.info.fb.size[0].height, c.info.screen_win.x, c.info.screen_win.y,
				   c.info.screen_win.width, c.info.screen_win.height,
				   c.info.fb.addr[0], c.info.fb.addr[0] == fb ? "  <- fb0" : "");
		}
	return 0;
}

/*
 * The app layer: the enabled layer scanning out fb0's buffer, else the
 * lowest one (the OSD daemon's layers always sit above it).
 */
static int find_app(int fd, struct disp_layer_config* out) {
	unsigned long long fb = fb0_addr();
	int found = 0;
	for (int ch = 0; ch < CHANNELS; ch++)
		for (int ly = 0; ly < LAYERS; ly++) {
			struct disp_layer_config c;
			if (get(fd, &c, ch, ly) || !c.enable)
				continue;
			if (fb && c.info.fb.addr[0] == fb) {
				*out = c;
				return 0;
			}
			if (!found || c.info.zorder < out->info.zorder) {
				*out = c;
				found = 1;
			}
		}
	return found ? 0 : -1;
}

static int alpha(int fd, int mode, int value) {
	struct disp_layer_config c;
	if (find_app(fd, &c)) {
		fprintf(stderr, "nxlayer: no enabled layer\n");
		return 1;
	}
	/* Re-read right before writing: the GPU driver flips buffers, and the
	 * config written back must carry the current one. */
	if (get(fd, &c, c.channel, c.layer_id))
		return 1;
	c.info.alpha_mode = mode;
	if (value >= 0)
		c.info.alpha_value = value;
	if (set(fd, &c)) {
		perror("DISP_LAYER_SET_CONFIG");
		return 1;
	}
	printf("ch %u layer %u alpha_mode %u alpha_value %u\n", c.channel, c.layer_id,
		   c.info.alpha_mode, c.info.alpha_value);
	return 0;
}

int main(int argc, char** argv) {
	int fd = open("/dev/disp", O_RDWR);
	if (fd < 0) {
		perror("/dev/disp");
		return 1;
	}
	if (argc >= 2 && !strcmp(argv[1], "list"))
		return list(fd);
	if (argc >= 3 && !strcmp(argv[1], "alpha")) {
		int mode = atoi(argv[2]);
		int value = argc >= 4 ? atoi(argv[3]) : -1;
		if (mode < 0 || mode > 2 || value > 255) {
			fprintf(stderr, "nxlayer: alpha MODE is 0-2, VALUE 0-255\n");
			return 2;
		}
		return alpha(fd, mode, value);
	}
	fprintf(stderr, "usage: nxlayer list | nxlayer alpha MODE [VALUE]\n");
	return 2;
}
