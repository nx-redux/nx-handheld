#ifndef __BROWSER_H__
#define __BROWSER_H__

#include <stdbool.h>
#include <stdint.h>
#include "player.h" // For AudioFormat

// File entry structure
typedef struct {
	char name[256];
	char path[512];
	bool is_dir;
	bool is_play_all; // Special "Play All" entry for folders with only subfolders
	AudioFormat format;
} FileEntry;

// Browser context structure (selection/scroll live in the browser's
// ListView — see MusicBrowser_view() in ui_music.h)
typedef struct {
	char current_path[512];
	FileEntry* entries;
	int entry_count;
	bool has_audio;				   // audio files were found under current_path (Browser_hasAudio)
	uint32_t has_audio_checked_at; // SDL_GetTicks() of last negative scan (0 = unchecked)
} BrowserContext;

// Free browser entries
void Browser_freeEntries(BrowserContext* ctx);

// Load directory contents
void Browser_loadDirectory(BrowserContext* ctx, const char* path, const char* music_root);

// Get display name for file (without extension)
void Browser_getDisplayName(const char* filename, char* out, int max_len);

// Count audio files in browser
int Browser_countAudioFiles(const BrowserContext* ctx);

// Get current track number (1-based) for the entry at `selected`
int Browser_getCurrentTrackNumber(const BrowserContext* ctx, int selected);

// Check if file is a supported audio format
bool Browser_isAudioFile(const char* filename);

// Check if browser has a parent entry (..) — i.e., not at root
bool Browser_hasParent(const BrowserContext* ctx);

// Check if any audio files exist under the loaded directory, subfolders included
bool Browser_hasAudio(BrowserContext* ctx);

#endif
