#ifndef MUSIC_UI_PODCAST_INTERNAL_H
#define MUSIC_UI_PODCAST_INTERNAL_H

// Shared by the ui_podcast*.c files only.

#include <stdbool.h>

#include "../common/sdl.h"
#include "../common/ui/ui_scrolltext.h"

// ui_podcast.c
extern ScrollTextState podcast_title_scroll;		 // the selected row's title in the lists
extern ScrollTextState podcast_playing_title_scroll; // the playing page's episode title

// ui_podcast_art.c
extern SDL_Surface* podcast_artwork; // the playing page's artwork, NULL when none is loaded
void podcast_fetch_artwork(const char* artwork_url, const char* feed_id);
SDL_Surface* find_cached_thumbnail(const char* cache_key);
bool artwork_fetch_one(const char* itunes_id, const char* artwork_url, int size);
SDL_Surface* get_episode_header_art(const char* feed_id, int size);

// ui_podcast_episodes.c
void format_duration(char* buf, int seconds);

#endif
