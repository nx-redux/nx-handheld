#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "../common/api.h"
#include "../common/dir_list.h"
#include "browser.h"
#include "music_format.h"

static uint32_t browser_now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	uint32_t ms = (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
	return ms ? ms : 1;
}

// Check if file is a supported audio format
bool Browser_isAudioFile(const char* filename) {
	AudioFormat fmt = MusicFormat_detect(filename);
	return fmt != AUDIO_FORMAT_UNKNOWN;
}

// Free browser entries
void Browser_freeEntries(BrowserContext* ctx) {
	if (ctx->entries) {
		free(ctx->entries);
		ctx->entries = NULL;
	}
	ctx->entry_count = 0;
	ctx->has_audio = false;
	ctx->has_audio_checked_at = 0;
}

// Load directory contents
void Browser_loadDirectory(BrowserContext* ctx, const char* path, const char* music_root) {
	Browser_freeEntries(ctx);

	// A reload passes ctx->current_path itself: take a copy first (snprintf from a buffer onto itself is undefined,
	// and empties it on the device's libc).
	char dir_path[sizeof(ctx->current_path)];
	snprintf(dir_path, sizeof(dir_path), "%s", path);
	path = dir_path;
	snprintf(ctx->current_path, sizeof(ctx->current_path), "%s", path);

	// Create music folder if it doesn't exist
	if (strcmp(path, music_root) == 0) {
		mkdir(path, 0755);
	}

	int raw_count = 0;
	DirListEntry* raw = DirList_load(path, music_root, Browser_isAudioFile, &raw_count);
	if (!raw) {
		LOG_error("Failed to open directory: %s\n", path);
		return;
	}

	int dir_count = 0;
	int audio_count = 0;
	for (int i = 0; i < raw_count; i++) {
		if (raw[i].is_dir) {
			if (strcmp(raw[i].name, "..") != 0)
				dir_count++;
		} else {
			audio_count++;
		}
	}

	bool add_play_all = (dir_count > 0);
	int total = raw_count + (add_play_all ? 1 : 0);
	if (total > 0) {
		ctx->entries = malloc(sizeof(FileEntry) * (size_t)total);
		if (!ctx->entries) {
			free(raw);
			return;
		}
	}

	for (int i = 0; i < raw_count; i++) {
		FileEntry* e = &ctx->entries[i];
		snprintf(e->name, sizeof(e->name), "%s", raw[i].name);
		snprintf(e->path, sizeof(e->path), "%s", raw[i].path);
		e->is_dir = raw[i].is_dir;
		e->is_play_all = false;
		e->format = raw[i].is_dir ? AUDIO_FORMAT_UNKNOWN : MusicFormat_detect(raw[i].name);
	}
	free(raw);

	int idx = raw_count;
	if (add_play_all) {
		FileEntry* e = &ctx->entries[idx++];
		snprintf(e->name, sizeof(e->name), "Play All");
		snprintf(e->path, sizeof(e->path), "%s", path);
		e->is_dir = false;
		e->is_play_all = true;
		e->format = AUDIO_FORMAT_UNKNOWN;
	}
	ctx->entry_count = idx;

	// Pre-seed has_audio from the directory listing we already performed.
	if (audio_count > 0) {
		ctx->has_audio = true;
	} else if (dir_count == 0) {
		ctx->has_audio = false;
		ctx->has_audio_checked_at = browser_now_ms();
	}
}

// Get display name for file (without extension)
void Browser_getDisplayName(const char* filename, char* out, int max_len) {
	strncpy(out, filename, max_len - 1);
	out[max_len - 1] = '\0';

	// Remove extension for audio files
	char* dot = strrchr(out, '.');
	if (dot && dot != out) {
		*dot = '\0';
	}
}

// Count audio files in browser for "X OF Y" display
int Browser_countAudioFiles(const BrowserContext* ctx) {
	int count = 0;
	for (int i = 0; i < ctx->entry_count; i++) {
		if (!ctx->entries[i].is_dir && !ctx->entries[i].is_play_all)
			count++;
	}
	return count;
}

// Get current track number (1-based) for the entry at `selected`
int Browser_getCurrentTrackNumber(const BrowserContext* ctx, int selected) {
	int num = 0;
	for (int i = 0; i <= selected && i < ctx->entry_count; i++) {
		if (!ctx->entries[i].is_dir)
			num++;
	}
	return num;
}

// Check if browser has a parent entry (..) — i.e., not at root
bool Browser_hasParent(const BrowserContext* ctx) {
	return ctx->entry_count > 0 && strcmp(ctx->entries[0].name, "..") == 0;
}

// Recursively check if any audio files exist under a directory (max 3 levels deep)
static bool has_audio_recursive(const char* path, int depth) {
	if (depth > 3)
		return false;

	DIR* dir = opendir(path);
	if (!dir)
		return false;

	struct dirent* ent;
	while ((ent = readdir(dir)) != NULL) {
		if (ent->d_name[0] == '.')
			continue;

		char full_path[1024];
		if (snprintf(full_path, sizeof(full_path), "%s/%s", path, ent->d_name) >= (int)sizeof(full_path))
			continue;

		struct stat st;
		if (stat(full_path, &st) != 0)
			continue;

		if (S_ISDIR(st.st_mode)) {
			if (has_audio_recursive(full_path, depth + 1)) {
				closedir(dir);
				return true;
			}
		} else if (Browser_isAudioFile(ent->d_name)) {
			closedir(dir);
			return true;
		}
	}

	closedir(dir);
	return false;
}

// Asked on every redraw. A positive find sticks until the next load; an empty
// folder is re-checked at most every 2s so files copied in meanwhile show up
// without walking the SD card on every animation frame.
bool Browser_hasAudio(BrowserContext* ctx) {
	if (!ctx->has_audio) {
		uint32_t now = browser_now_ms();
		if (ctx->has_audio_checked_at == 0) {
			// First check after load when subdirs exist but root had no audio:
			// walk the already-loaded subdirectories directly instead of re-opening root.
			bool found = false;
			if (ctx->entry_count > 0) {
				for (int i = 0; i < ctx->entry_count; i++) {
					if (ctx->entries[i].is_dir && strcmp(ctx->entries[i].name, "..") != 0) {
						if (has_audio_recursive(ctx->entries[i].path, 1)) {
							found = true;
							break;
						}
					}
				}
			} else {
				found = has_audio_recursive(ctx->current_path, 0);
			}
			ctx->has_audio = found;
			ctx->has_audio_checked_at = now;
		} else if ((uint32_t)(now - ctx->has_audio_checked_at) >= 2000) {
			ctx->has_audio = has_audio_recursive(ctx->current_path, 0);
			ctx->has_audio_checked_at = now;
		}
	}
	return ctx->has_audio;
}
