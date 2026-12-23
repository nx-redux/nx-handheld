#include <stdio.h>
#include <stdlib.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include "vp_defines.h"
#include "vp_icons.h"
#include "ui_icons.h"

// The icon table: the folder, the generic video icon, then one per format that has its own art
enum {
	VP_ICON_FOLDER,
	VP_ICON_VIDEO,
	VP_ICON_MP4,
	VP_ICON_MKV,
	VP_ICON_AVI,
	VP_ICON_MOV,
	VP_ICON_FLV,
	VP_ICON_M4V,
	VP_ICON_WMV,
	VP_ICON_MPG,
	VP_ICON_MPEG,
	VP_ICON_3GP,
	VP_ICON_COUNT
};

static const char* const icon_paths[VP_ICON_COUNT] = {
	[VP_ICON_FOLDER] = RES_PATH "/icon-folder.png",
	[VP_ICON_VIDEO] = RES_PATH "/icon-video.png",
	[VP_ICON_MP4] = RES_PATH "/icon-mp4.png",
	[VP_ICON_MKV] = RES_PATH "/icon-mkv.png",
	[VP_ICON_AVI] = RES_PATH "/icon-avi.png",
	[VP_ICON_MOV] = RES_PATH "/icon-mov.png",
	[VP_ICON_FLV] = RES_PATH "/icon-flv.png",
	[VP_ICON_M4V] = RES_PATH "/icon-m4v.png",
	[VP_ICON_WMV] = RES_PATH "/icon-wmv.png",
	[VP_ICON_MPG] = RES_PATH "/icon-mpg.png",
	[VP_ICON_MPEG] = RES_PATH "/icon-mpeg.png",
	[VP_ICON_3GP] = RES_PATH "/icon-3gp.png",
};

// Each icon as the original (black) and its inverted (white) twin
static UIIconPair icons[VP_ICON_COUNT];
static bool icons_loaded = false;

void Icons_init(void) {
	if (icons_loaded)
		return;

	for (int i = 0; i < VP_ICON_COUNT; i++)
		UI_iconPairLoad(&icons[i], icon_paths[i]);
	UI_initEmptyIcon();

	// Consider loaded if at least folder icon exists
	icons_loaded = (icons[VP_ICON_FOLDER].icon != NULL);
}

void Icons_quit(void) {
	for (int i = 0; i < VP_ICON_COUNT; i++)
		UI_iconPairFree(&icons[i]);
	UI_quitEmptyIcon();
	icons_loaded = false;
}

bool Icons_isLoaded(void) {
	return icons_loaded;
}

SDL_Surface* Icons_getFolder(bool selected) {
	if (!icons_loaded)
		return NULL;
	return UI_iconPairGet(&icons[VP_ICON_FOLDER], NULL, selected);
}

// The icon for a video format; a format without its own art (WEBM, TS, unknown), or whose art did not load, gets the
// generic video icon.
SDL_Surface* Icons_getForFormat(VideoFormat format, bool selected) {
	if (!icons_loaded)
		return NULL;

	int idx = VP_ICON_VIDEO;
	switch (format) {
	case VIDEO_FORMAT_MP4:
		idx = VP_ICON_MP4;
		break;
	case VIDEO_FORMAT_MKV:
		idx = VP_ICON_MKV;
		break;
	case VIDEO_FORMAT_AVI:
		idx = VP_ICON_AVI;
		break;
	case VIDEO_FORMAT_MOV:
		idx = VP_ICON_MOV;
		break;
	case VIDEO_FORMAT_FLV:
		idx = VP_ICON_FLV;
		break;
	case VIDEO_FORMAT_M4V:
		idx = VP_ICON_M4V;
		break;
	case VIDEO_FORMAT_WMV:
		idx = VP_ICON_WMV;
		break;
	case VIDEO_FORMAT_MPG:
		idx = VP_ICON_MPG;
		break;
	case VIDEO_FORMAT_3GP:
		idx = VP_ICON_3GP;
		break;
	default:
		break;
	}
	return UI_iconPairGet(&icons[idx], &icons[VP_ICON_VIDEO], selected);
}
