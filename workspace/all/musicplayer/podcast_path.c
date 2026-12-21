#include "podcast_path.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

// Only the types music_format.c decodes: the player picks the decoder from the
// extension, so a name the player does not know cannot be played.
static const char* const episode_extensions[] = {".mp3", ".m4a", ".aac", ".ogg", ".opus", ".wav", ".flac"};

static const struct {
	const char* mime_type;
	const char* extension;
} mime_extensions[] = {
	{"audio/mpeg", ".mp3"},
	{"audio/mp4", ".m4a"},
	{"audio/x-m4a", ".m4a"},
	{"audio/m4a", ".m4a"},
	{"audio/aac", ".aac"},
	{"audio/aacp", ".aac"},
	{"audio/ogg", ".ogg"},
	{"audio/opus", ".opus"},
	{"audio/wav", ".wav"},
	{"audio/x-wav", ".wav"},
	{"audio/flac", ".flac"},
	{"audio/x-flac", ".flac"},
};

void PodcastPath_sanitize(char* name) {
	for (char* p = name; *p; p++) {
		if (strchr("/\\:*?\"<>|'`$!&;(){}[]#~", *p))
			*p = '_';
	}
	// "", "." and ".." resolve to a parent or the folder itself, which would
	// make an unsubscribe delete far more than the feed's own folder.
	if (name[0] == '\0' || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
		strcpy(name, "_");
}

static const char* url_extension(const char* url) {
	size_t end = strcspn(url, "?#");
	size_t segment = end;
	while (segment > 0 && url[segment - 1] != '/')
		segment--;
	const char* dot = NULL;
	for (size_t i = segment; i < end; i++) {
		if (url[i] == '.')
			dot = url + i;
	}
	if (!dot)
		return NULL;
	size_t len = (size_t)(url + end - dot);
	for (size_t i = 0; i < sizeof(episode_extensions) / sizeof(episode_extensions[0]); i++) {
		if (strlen(episode_extensions[i]) == len && strncasecmp(dot, episode_extensions[i], len) == 0)
			return episode_extensions[i];
	}
	return NULL;
}

static const char* mime_extension(const char* mime_type) {
	size_t len = strcspn(mime_type, ";");
	while (len > 0 && (mime_type[len - 1] == ' ' || mime_type[len - 1] == '\t'))
		len--;
	for (size_t i = 0; i < sizeof(mime_extensions) / sizeof(mime_extensions[0]); i++) {
		if (strlen(mime_extensions[i].mime_type) == len && strncasecmp(mime_type, mime_extensions[i].mime_type, len) == 0)
			return mime_extensions[i].extension;
	}
	return NULL;
}

const char* PodcastPath_extension(const char* url, const char* mime_type) {
	const char* ext = url ? url_extension(url) : NULL;
	if (!ext && mime_type)
		ext = mime_extension(mime_type);
	return ext ? ext : episode_extensions[0];
}

bool PodcastPath_isUnder(const char* root, const char* path) {
	size_t root_len = strlen(root);
	if (!path || strncmp(path, root, root_len) != 0 || path[root_len] != '/' || path[root_len + 1] == '\0')
		return false;
	const char* rest = path + root_len;
	size_t rest_len = strlen(rest);
	return !strstr(rest, "/../") && !(rest_len >= 3 && strcmp(rest + rest_len - 3, "/..") == 0);
}

bool PodcastPath_feedDir(char* out, size_t size, const char* root, const char* feed_title) {
	char safe_feed[256];
	snprintf(safe_feed, sizeof(safe_feed), "%s", feed_title ? feed_title : "");
	PodcastPath_sanitize(safe_feed);
	int n = snprintf(out, size, "%s/%s", root, safe_feed);
	return n >= 0 && (size_t)n < size;
}

static uint32_t fnv1a(const char* s) {
	uint32_t hash = 2166136261u;
	for (; *s; s++)
		hash = (hash ^ (unsigned char)*s) * 16777619u;
	return hash;
}

bool PodcastPath_episodeFile(char* out, size_t size, const char* dir, const PodcastPathEpisode* ep) {
	const char* ext = PodcastPath_extension(ep->url, ep->mime_type);
	// The guid falls back to the enclosure URL in the feed parser; hash the URL
	// when even that is missing so the name stays stable.
	const char* key = ep->guid && ep->guid[0] ? ep->guid : (ep->url ? ep->url : "");
	char suffix[32];
	snprintf(suffix, sizeof(suffix), "-%08x%s", (unsigned)fnv1a(key), ext);

	if (size == 0)
		return false;
	size_t len_max = size - 1 < PODCAST_PATH_LEN_MAX ? size - 1 : PODCAST_PATH_LEN_MAX;
	size_t dir_len = strlen(dir);
	if (len_max < dir_len + 1)
		return false;
	size_t name_max = len_max - dir_len - 1;
	if (name_max > PODCAST_PATH_NAME_MAX)
		name_max = PODCAST_PATH_NAME_MAX;
	size_t suffix_len = strlen(suffix);
	if (name_max < suffix_len + 1)
		return false;
	size_t title_max = name_max - suffix_len;

	char safe_title[256];
	snprintf(safe_title, sizeof(safe_title), "%s", ep->title ? ep->title : "");
	size_t cut = strlen(safe_title);
	if (cut > title_max) {
		cut = title_max;
		// Back off to the lead byte so no multi-byte character is split.
		while (cut > 0 && ((unsigned char)safe_title[cut] & 0xC0) == 0x80)
			cut--;
		safe_title[cut] = '\0';
	}
	PodcastPath_sanitize(safe_title);

	int n = snprintf(out, size, "%s/%s%s", dir, safe_title, suffix);
	return n >= 0 && (size_t)n < size;
}

// The name downloads were saved under before they carried the guid hash and
// real extension; false when it does not fit in size.
static bool legacy_file(char* out, size_t size, const char* dir, const char* title) {
	char safe_title[256];
	snprintf(safe_title, sizeof(safe_title), "%s", title ? title : "");
	PodcastPath_sanitize(safe_title);
	int n = snprintf(out, size, "%s/%s.mp3", dir, safe_title);
	return n >= 0 && (size_t)n < size;
}

bool PodcastPath_resolve(char* out, size_t size, const char* root, const char* feed_title,
						 const PodcastPathEpisode* ep) {
	if (PodcastPath_isUnder(root, ep->stored) && strlen(ep->stored) < size && access(ep->stored, F_OK) == 0) {
		snprintf(out, size, "%s", ep->stored);
		return true;
	}

	char dir[512];
	if (!PodcastPath_feedDir(dir, sizeof(dir), root, feed_title))
		return false;
	if (!PodcastPath_episodeFile(out, size, dir, ep))
		return false;
	if (access(out, F_OK) == 0)
		return true;

	// Older downloads are used where they are rather than renamed.
	char legacy[1024];
	if (legacy_file(legacy, sizeof(legacy), dir, ep->title) && strlen(legacy) < size && access(legacy, F_OK) == 0)
		snprintf(out, size, "%s", legacy);
	return true;
}

static void remove_with_part(const char* path) {
	unlink(path);
	char part[1100];
	snprintf(part, sizeof(part), "%s.part", path);
	unlink(part);
}

void PodcastPath_removeEpisodeFiles(const char* root, const char* feed_title, const PodcastPathEpisode* ep) {
	char path[1024];
	if (PodcastPath_isUnder(root, ep->stored) && strlen(ep->stored) < sizeof(path)) {
		remove_with_part(ep->stored);
		snprintf(path, sizeof(path), "%s", ep->stored);
		char* slash = strrchr(path, '/');
		if (slash && slash > path + strlen(root)) {
			*slash = '\0';
			rmdir(path);
		}
	}

	char dir[512];
	if (!PodcastPath_feedDir(dir, sizeof(dir), root, feed_title))
		return;
	if (PodcastPath_episodeFile(path, sizeof(path), dir, ep))
		remove_with_part(path);
	if (legacy_file(path, sizeof(path), dir, ep->title))
		remove_with_part(path);
}
