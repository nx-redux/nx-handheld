// The playing cover, written to a file in the runtime directory for the clients.
#include "daemon_internal.h"
#include "radio.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char artwork_source[MUSIC_SERVICE_MAX_PATH];
char artwork_path[MUSIC_SERVICE_MAX_PATH] = {0};
static char retired_artwork_path[MUSIC_SERVICE_MAX_PATH];
static unsigned int artwork_generation;

#define OWNED_ARTWORK_DIR "/tmp/trimui_music"

void cleanup_owned_artwork(void) {
	if (artwork_path[0])
		unlink(artwork_path);
	if (retired_artwork_path[0] && strcmp(retired_artwork_path, artwork_path) != 0)
		unlink(retired_artwork_path);
}

static void retire_artwork(void) {
	if (!artwork_path[0])
		return;
	if (retired_artwork_path[0])
		unlink(retired_artwork_path);
	snprintf(retired_artwork_path, sizeof(retired_artwork_path), "%s", artwork_path);
	artwork_path[0] = '\0';
}

void update_artwork(const PlayerSnapshot* snapshot) {
	char source[sizeof(artwork_source)];
	SDL_Surface* art;
	if (active_source == MUSIC_SOURCE_RADIO) {
		const RadioMetadata* metadata = Radio_getMetadata();
		unsigned int revision = 0;
		art = Radio_getArtwork(metadata, &revision);
		snprintf(source, sizeof(source), "%s\x1f%s\x1f%s\x1f%u", Radio_getCurrentUrl(),
				 metadata->artist, metadata->title, revision);
	} else {
		if (!snapshot->current_file[0]) {
			retire_artwork();
			artwork_source[0] = '\0';
			return;
		}
		snprintf(source, sizeof(source), "%s", snapshot->current_file);
		art = Player_getAlbumArt();
	}
	if (strcmp(artwork_source, source) == 0)
		return;
	if (!art) {
		retire_artwork();
		artwork_source[0] = '\0'; // nothing is published: the same track coming back must be written again
		return;
	}

	mkdir(OWNED_ARTWORK_DIR, 493);
	unsigned int generation = ++artwork_generation;
	char temporary[MUSIC_SERVICE_MAX_PATH];
	char final_path[MUSIC_SERVICE_MAX_PATH];
	snprintf(temporary, sizeof(temporary), "%s/owner-art-%ld-%u.tmp", OWNED_ARTWORK_DIR,
			 (long)getpid(), generation);
	snprintf(final_path, sizeof(final_path), "%s/owner-art-%ld-%u.bmp", OWNED_ARTWORK_DIR,
			 (long)getpid(), generation);
	if (SDL_SaveBMP(art, temporary) == 0 && rename(temporary, final_path) == 0) {
		retire_artwork();
		snprintf(artwork_path, sizeof(artwork_path), "%s", final_path);
		snprintf(artwork_source, sizeof(artwork_source), "%s", source);
	} else {
		unlink(temporary);
	}
}
