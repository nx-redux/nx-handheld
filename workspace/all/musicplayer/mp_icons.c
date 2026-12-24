#include <stdio.h>
#include <stdlib.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include "defines.h"
#include "mp_icons.h"
#include "ui_icons.h"

// The icon table: the folder, the generic audio icon, Play All, one per format that has its own art, then the
// podcast badges
enum {
	MP_ICON_FOLDER,
	MP_ICON_AUDIO,
	MP_ICON_PLAY_ALL,
	MP_ICON_MP3,
	MP_ICON_FLAC,
	MP_ICON_OGG,
	MP_ICON_WAV,
	MP_ICON_M4A,
	MP_ICON_AAC,
	MP_ICON_OPUS,
	MP_ICON_COMPLETE,
	MP_ICON_DOWNLOAD,
	MP_ICON_COUNT
};

static const char* const icon_paths[MP_ICON_COUNT] = {
	[MP_ICON_FOLDER] = RES_PATH "/icon-folder.png",
	[MP_ICON_AUDIO] = RES_PATH "/icon-audio.png",
	[MP_ICON_PLAY_ALL] = RES_PATH "/icon-play-all.png",
	[MP_ICON_MP3] = RES_PATH "/icon-mp3.png",
	[MP_ICON_FLAC] = RES_PATH "/icon-flac.png",
	[MP_ICON_OGG] = RES_PATH "/icon-ogg.png",
	[MP_ICON_WAV] = RES_PATH "/icon-wav.png",
	[MP_ICON_M4A] = RES_PATH "/icon-m4a.png",
	[MP_ICON_AAC] = RES_PATH "/icon-aac.png",
	[MP_ICON_OPUS] = RES_PATH "/icon-ops.png",
	[MP_ICON_COMPLETE] = RES_PATH "/icon-complete.png",
	[MP_ICON_DOWNLOAD] = RES_PATH "/icon-download.png",
};

// Each icon as the original (black) and its inverted (white) twin
static UIIconPair icons[MP_ICON_COUNT];
static bool icons_loaded = false;

void Icons_init(void) {
	if (icons_loaded)
		return;

	for (int i = 0; i < MP_ICON_COUNT; i++)
		UI_iconPairLoad(&icons[i], icon_paths[i]);
	UI_initEmptyIcon();

	// Consider loaded if at least folder icon exists
	icons_loaded = (icons[MP_ICON_FOLDER].icon != NULL);
}

void Icons_quit(void) {
	for (int i = 0; i < MP_ICON_COUNT; i++)
		UI_iconPairFree(&icons[i]);
	UI_quitEmptyIcon();
	icons_loaded = false;
}

bool Icons_isLoaded(void) {
	return icons_loaded;
}

// selected=false -> white icon (inverted, for the black page); selected=true -> black icon (for the light pill)
static SDL_Surface* icon_get(int idx, bool selected) {
	if (!icons_loaded)
		return NULL;
	return UI_iconPairGet(&icons[idx], NULL, selected);
}

SDL_Surface* Icons_getFolder(bool selected) {
	return icon_get(MP_ICON_FOLDER, selected);
}

SDL_Surface* Icons_getPlayAll(bool selected) {
	return icon_get(MP_ICON_PLAY_ALL, selected);
}

// The icon for an audio format; a format without its own art, or whose art did not load, gets the generic audio icon.
SDL_Surface* Icons_getForFormat(AudioFormat format, bool selected) {
	if (!icons_loaded)
		return NULL;

	int idx = MP_ICON_AUDIO;
	switch (format) {
	case AUDIO_FORMAT_MP3:
		idx = MP_ICON_MP3;
		break;
	case AUDIO_FORMAT_FLAC:
		idx = MP_ICON_FLAC;
		break;
	case AUDIO_FORMAT_OGG:
		idx = MP_ICON_OGG;
		break;
	case AUDIO_FORMAT_WAV:
		idx = MP_ICON_WAV;
		break;
	case AUDIO_FORMAT_M4A:
		idx = MP_ICON_M4A;
		break;
	case AUDIO_FORMAT_AAC:
		idx = MP_ICON_AAC;
		break;
	case AUDIO_FORMAT_OPUS:
		idx = MP_ICON_OPUS;
		break;
	default:
		break;
	}
	return UI_iconPairGet(&icons[idx], &icons[MP_ICON_AUDIO], selected);
}

// Podcast badge icons
SDL_Surface* Icons_getComplete(bool selected) {
	return icon_get(MP_ICON_COMPLETE, selected);
}

SDL_Surface* Icons_getDownload(bool selected) {
	return icon_get(MP_ICON_DOWNLOAD, selected);
}
