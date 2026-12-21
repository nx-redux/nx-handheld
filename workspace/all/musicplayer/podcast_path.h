#ifndef PODCAST_PATH_H
#define PODCAST_PATH_H

#include <stdbool.h>
#include <stddef.h>

// The longest name wget_download_file puts beside a download: it writes
// "<file>.part" and, next to that, ".headers", ".pid" and ".done" markers.
#define PODCAST_PATH_DOWNLOAD_SUFFIX ".part.headers"
#define PODCAST_PATH_DOWNLOAD_SUFFIX_LEN (sizeof(PODCAST_PATH_DOWNLOAD_SUFFIX) - 1)
// A longer file name would push the marker past the 255-byte NAME_MAX: the
// shell redirect creating it fails, wget never starts and the download waits
// forever for its done marker.
#define PODCAST_PATH_NAME_MAX (255 - PODCAST_PATH_DOWNLOAD_SUFFIX_LEN)
// wget_download_file builds the marker paths in 512-byte buffers.
#define PODCAST_PATH_LEN_MAX (511 - PODCAST_PATH_DOWNLOAD_SUFFIX_LEN)

// What an episode's file name is derived from. stored is the path its
// finished download was saved to, or empty.
typedef struct {
	const char* title;
	const char* guid;
	const char* url;
	const char* mime_type;
	const char* stored;
} PodcastPathEpisode;

// Replace characters that are unsafe in a file name (path separators, FAT
// reserved, shell metacharacters) with '_'; "", "." and ".." become "_".
void PodcastPath_sanitize(char* name);

// ".mp3", ".m4a", ... from the last path segment of the enclosure URL, else
// from the enclosure MIME type; ".mp3" when neither names a type the player
// decodes.
const char* PodcastPath_extension(const char* url, const char* mime_type);

// True when path is a file below root with no ".." segment.
bool PodcastPath_isUnder(const char* root, const char* path);

// "<root>/<sanitised feed title>". False when it does not fit.
bool PodcastPath_feedDir(char* out, size_t size, const char* root, const char* feed_title);

// "<dir>/<title>-<8 hex of the guid hash><extension>". The title part is
// sanitised and, when the path would pass size or PODCAST_PATH_LEN_MAX or the
// name PODCAST_PATH_NAME_MAX, shortened on a UTF-8 character boundary. False
// when not even a one-byte title part fits.
bool PodcastPath_episodeFile(char* out, size_t size, const char* dir, const PodcastPathEpisode* ep);

// The episode's file: the stored path when it lies under root and exists, else
// the new-style file, else the "<title>.mp3" name older builds saved when that
// exists, else the new-style path as the download target. False when no path
// fits in size.
bool PodcastPath_resolve(char* out, size_t size, const char* root, const char* feed_title,
						 const PodcastPathEpisode* ep);

// Delete every file the episode may have: the stored, new-style and
// "<title>.mp3" names and their ".part" downloads, and the stored file's
// folder once empty.
void PodcastPath_removeEpisodeFiles(const char* root, const char* feed_title, const PodcastPathEpisode* ep);

#endif
