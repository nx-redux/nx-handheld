#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include "../common/defines.h"
#include "../common/file_util.h"
#include "../common/m3u_ext.h"
#include "playlist_m3u.h"
#include "music_format.h"

void M3U_init(void) {
	mkdir(SHARED_USERDATA_PATH "/music-player", 0755);
	mkdir(PLAYLISTS_DIR, 0755);
}

static bool count_track_cb(const char* uri, const char* extinf, bool has_extinf, void* ctx) {
	(void)uri;
	(void)extinf;
	(void)has_extinf;
	(*(int*)ctx)++;
	return true;
}

// Count non-comment, non-empty lines in an m3u file (= track count)
static int count_tracks_in_file(const char* path) {
	int count = 0;
	(void)M3UExt_parseFile(path, count_track_cb, &count);
	return count;
}

int M3U_listPlaylists(PlaylistInfo* out, int max) {
	DIR* dir = opendir(PLAYLISTS_DIR);
	if (!dir)
		return 0;

	int count = 0;
	struct dirent* ent;
	while ((ent = readdir(dir)) != NULL && count < max) {
		if (ent->d_name[0] == '.')
			continue;

		// Only .m3u files
		int len = strlen(ent->d_name);
		if (len < 5 || strcasecmp(ent->d_name + len - 4, ".m3u") != 0)
			continue;

		PlaylistInfo* info = &out[count];
		snprintf(info->path, sizeof(info->path), "%s/%s", PLAYLISTS_DIR, ent->d_name);

		// Name without .m3u extension
		snprintf(info->name, sizeof(info->name), "%.*s", len - 4, ent->d_name);

		info->track_count = count_tracks_in_file(info->path);
		count++;
	}
	closedir(dir);

	// Sort by name (case-insensitive)
	for (int i = 0; i < count - 1; i++) {
		for (int j = i + 1; j < count; j++) {
			if (strcasecmp(out[i].name, out[j].name) > 0) {
				PlaylistInfo tmp = out[i];
				out[i] = out[j];
				out[j] = tmp;
			}
		}
	}

	return count;
}

int M3U_create(const char* name) {
	if (!name || !name[0])
		return -1;

	M3U_init();

	char path[512];
	snprintf(path, sizeof(path), "%s/%s.m3u", PLAYLISTS_DIR, name);

	FILE* f = fopen(path, "wx"); // never over an existing one: EEXIST
	if (!f)
		return -1;

	fprintf(f, "#EXTM3U\n");
	fclose(f);
	return 0;
}

int M3U_delete(const char* m3u_path) {
	if (!m3u_path)
		return -1;
	return unlink(m3u_path);
}

int M3U_rename(const char* m3u_path, const char* new_name) {
	if (!m3u_path || !new_name || !new_name[0])
		return -1;

	char new_path[512];
	snprintf(new_path, sizeof(new_path), "%s/%s.m3u", PLAYLISTS_DIR, new_name);

	if (strcmp(new_path, m3u_path) == 0)
		return 0;

	// Don't overwrite an existing playlist
	if (access(new_path, F_OK) == 0) {
		errno = EEXIST;
		return -1;
	}

	return rename(m3u_path, new_path);
}

// Start a rewrite of the playlist (file_atomic_open) with its current content,
// the last line ended, ready for new lines. A missing playlist counts as empty.
// Close with file_atomic_finish. NULL on failure, with the playlist untouched.
static FILE* append_begin(const char* m3u_path, char* tmp_path, size_t tmp_size) {
	FILE* in = fopen(m3u_path, "rb");
	if (!in && errno != ENOENT)
		return NULL;
	FILE* out = file_atomic_open(m3u_path, tmp_path, tmp_size);
	if (!out) {
		if (in)
			fclose(in);
		return NULL;
	}

	bool ok = true;
	if (in) {
		char buf[4096];
		size_t n;
		char last = '\n';
		while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) {
			ok = fwrite(buf, 1, n, out) == n;
			last = buf[n - 1];
		}
		if (ferror(in))
			ok = false;
		fclose(in);
		if (ok && last != '\n')
			ok = fputc('\n', out) != EOF;
	}
	if (!ok) {
		(void)file_atomic_finish(out, tmp_path, m3u_path, false);
		return NULL;
	}
	return out;
}

int M3U_addTrack(const char* m3u_path, const char* track_path, const char* display_name) {
	if (!m3u_path || !track_path)
		return -1;

	// Don't add duplicates
	if (M3U_containsTrack(m3u_path, track_path))
		return -1;

	char tmp_path[PATH_MAX + 8];
	FILE* f = append_begin(m3u_path, tmp_path, sizeof(tmp_path));
	if (!f)
		return -1;

	const char* name = display_name ? display_name : track_path;
	bool ok = fprintf(f, "#EXTINF:0,%s\n%s\n", name, track_path) > 0;
	return file_atomic_finish(f, tmp_path, m3u_path, ok) ? 0 : -1;
}

int M3U_addTracks(const char* m3u_path, const PlaylistTrack* tracks, int count) {
	if (!m3u_path || !tracks || count <= 0)
		return -1;

	// Read the existing paths once for the dup check (heap: ~386 KB).
	PlaylistTrack* existing = malloc(sizeof(PlaylistTrack) * PLAYLIST_MAX_TRACKS);
	if (!existing)
		return -1;
	int existing_count = 0;
	M3U_loadTracks(m3u_path, existing, PLAYLIST_MAX_TRACKS, &existing_count);

	char tmp_path[PATH_MAX + 8];
	FILE* f = NULL; // opened at the first new track: only duplicates means no write
	bool ok = true;
	int added = 0;
	for (int i = 0; ok && i < count; i++) {
		const char* path = tracks[i].path;
		if (!path[0])
			continue;
		// Skip if already in the file OR already appended this batch.
		bool dup = false;
		for (int j = 0; j < existing_count; j++) {
			if (strcmp(existing[j].path, path) == 0) {
				dup = true;
				break;
			}
		}
		if (dup)
			continue;

		if (!f && !(f = append_begin(m3u_path, tmp_path, sizeof(tmp_path)))) {
			ok = false;
			break;
		}
		const char* name = tracks[i].name[0] ? tracks[i].name : path;
		ok = fprintf(f, "#EXTINF:0,%s\n%s\n", name, path) > 0;
		added++;

		// Record so later tracks in this batch dedup against it too.
		if (existing_count < PLAYLIST_MAX_TRACKS) {
			snprintf(existing[existing_count].path, sizeof(existing[existing_count].path), "%s", path);
			existing_count++;
		}
	}
	free(existing);
	if (f)
		ok = file_atomic_finish(f, tmp_path, m3u_path, ok);
	return ok ? added : -1;
}

int M3U_removeTrack(const char* m3u_path, int index) {
	if (!m3u_path || index < 0)
		return -1;

	FILE* f = fopen(m3u_path, "r");
	if (!f)
		return -1;

	// Read all lines
	char** lines = NULL;
	int line_count = 0;
	int capacity = 64;
	lines = malloc(sizeof(char*) * capacity);
	if (!lines) {
		fclose(f);
		return -1;
	}

	char buf[1024];
	while (fgets(buf, sizeof(buf), f)) {
		if (line_count >= capacity) {
			capacity *= 2;
			char** new_lines = realloc(lines, sizeof(char*) * capacity);
			if (!new_lines) {
				for (int i = 0; i < line_count; i++)
					free(lines[i]);
				free(lines);
				fclose(f);
				return -1;
			}
			lines = new_lines;
		}
		lines[line_count] = strdup(buf);
		if (!lines[line_count]) {
			// Abort rather than silently drop a line (which would corrupt the
			// rewritten playlist). The original file is left untouched.
			for (int i = 0; i < line_count; i++)
				free(lines[i]);
			free(lines);
			fclose(f);
			return -1;
		}
		line_count++;
	}
	fclose(f);

	// Find the track line at the given index (skip # and empty lines). The
	// index is one into M3U_loadTracks' list, which leaves out tracks whose
	// file is missing: skip those here too, or a missing track before it
	// shifts the count and the wrong track is removed. Line ends are trimmed
	// as M3UExt_parseFile does (spaces too), so both find the same files.
	int track_idx = 0;
	int remove_line = -1;
	for (int i = 0; i < line_count; i++) {
		char* line = lines[i];
		int len = strlen(line);
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' '))
			len--;
		if (len == 0 || line[0] == '#')
			continue;
		char path[sizeof(buf)];
		snprintf(path, sizeof(path), "%.*s", len, line);
		if (access(path, F_OK) != 0)
			continue;

		if (track_idx == index) {
			remove_line = i;
			break;
		}
		track_idx++;
	}

	if (remove_line < 0) {
		for (int i = 0; i < line_count; i++)
			free(lines[i]);
		free(lines);
		return -1;
	}

	// Rewrite atomically: write the new content to a temp file then rename()
	// over the original, so a power loss or a full card can't leave a
	// truncated/empty playlist.
	char tmp_path[PATH_MAX + 8];
	f = file_atomic_open(m3u_path, tmp_path, sizeof(tmp_path));
	if (!f) {
		for (int i = 0; i < line_count; i++)
			free(lines[i]);
		free(lines);
		return -1;
	}

	bool ok = true;
	for (int i = 0; i < line_count; i++) {
		// Skip the track path line
		if (i == remove_line)
			continue;
		// Skip the #EXTINF line right before the track
		if (i == remove_line - 1 && lines[i][0] == '#' &&
			strncmp(lines[i], "#EXTINF", 7) == 0)
			continue;
		if (fputs(lines[i], f) == EOF) {
			ok = false;
			break;
		}
	}

	for (int i = 0; i < line_count; i++)
		free(lines[i]);
	free(lines);

	return file_atomic_finish(f, tmp_path, m3u_path, ok) ? 0 : -1;
}

typedef struct {
	PlaylistTrack* tracks;
	int max;
	int* count;
} LoadTracksCtx;

static bool load_track_cb(const char* uri, const char* extinf, bool has_extinf, void* ctx) {
	LoadTracksCtx* c = (LoadTracksCtx*)ctx;
	if (*c->count >= c->max)
		return false;

	if (access(uri, F_OK) != 0)
		return true;

	PlaylistTrack* track = &c->tracks[*c->count];
	// A path cut short would name another file: one that does not fit is left out
	if (snprintf(track->path, sizeof(track->path), "%s", uri) >= (int)sizeof(track->path))
		return true;

	char title[256];
	if (has_extinf && strncmp(extinf, "#EXTINF:", 8) == 0 &&
		M3UExt_getTitle(extinf, title, sizeof(title))) {
		snprintf(track->name, sizeof(track->name), "%.*s", (int)sizeof(track->name) - 1, title);
	} else {
		const char* slash = strrchr(uri, '/');
		const char* fname = slash ? slash + 1 : uri;
		snprintf(track->name, sizeof(track->name), "%.*s", (int)sizeof(track->name) - 1, fname);
	}

	track->format = MusicFormat_detect(uri);
	(*c->count)++;
	return *c->count < c->max;
}

int M3U_loadTracks(const char* m3u_path, PlaylistTrack* tracks, int max, int* count) {
	if (!m3u_path || !tracks || !count)
		return -1;
	*count = 0;

	LoadTracksCtx ctx = {.tracks = tracks, .max = max, .count = count};
	return M3UExt_parseFile(m3u_path, load_track_cb, &ctx) ? 0 : -1;
}

typedef struct {
	const char* target;
	bool found;
} ContainsTrackCtx;

static bool contains_track_cb(const char* uri, const char* extinf, bool has_extinf, void* ctx) {
	(void)extinf;
	(void)has_extinf;
	ContainsTrackCtx* c = (ContainsTrackCtx*)ctx;
	if (strcmp(uri, c->target) == 0) {
		c->found = true;
		return false;
	}
	return true;
}

bool M3U_containsTrack(const char* m3u_path, const char* track_path) {
	if (!m3u_path || !track_path)
		return false;

	ContainsTrackCtx ctx = {.target = track_path, .found = false};
	(void)M3UExt_parseFile(m3u_path, contains_track_cb, &ctx);
	return ctx.found;
}
