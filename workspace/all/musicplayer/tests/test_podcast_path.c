// Host test for podcast_path.c: where a podcast episode's download is saved and found.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "podcast_path.h"

static char root[] = "/tmp/nx_test_podcast_pathXXXXXX";

static void touch(const char* path) {
	FILE* f = fopen(path, "wb");
	assert(f);
	fclose(f);
}

static int exists(const char* path) {
	return access(path, F_OK) == 0;
}

static void repeat(char* out, const char* unit, int times) {
	out[0] = '\0';
	for (int i = 0; i < times; i++)
		strcat(out, unit);
}

static PodcastPathEpisode episode(const char* title, const char* guid, const char* url) {
	PodcastPathEpisode ep = {title, guid, url, NULL, NULL};
	return ep;
}

static void test_extension(void) {
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/show/ep1.m4a?token=abc&next=x.mp3", NULL), ".m4a") ==
		   0);
	assert(strcmp(PodcastPath_extension("https://dts.podtrac.com/redirect.mp3/cdn.example.com/ep.M4A#t=10", NULL),
				  ".m4a") == 0);
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/ep1.mp3", NULL), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/ep1.opus", NULL), ".opus") == 0);
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/stream?id=7.aac", NULL), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/video.mp4", NULL), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension("https://example.com", NULL), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension(NULL, NULL), ".mp3") == 0);

	// The MIME type names the file only when the URL has no usable extension
	const char* bare = "https://cdn.example.com/play?id=7";
	assert(strcmp(PodcastPath_extension(bare, "audio/mpeg"), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/mp4"), ".m4a") == 0);
	assert(strcmp(PodcastPath_extension(bare, "Audio/X-M4A"), ".m4a") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/m4a"), ".m4a") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/aacp; charset=binary"), ".aac") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/aac"), ".aac") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/ogg"), ".ogg") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/opus"), ".opus") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/x-wav"), ".wav") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/x-flac"), ".flac") == 0);
	assert(strcmp(PodcastPath_extension(bare, "video/mp4"), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension(bare, "audio/mp4a"), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension(bare, ""), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/ep.mp3", "audio/mp4"), ".mp3") == 0);
	assert(strcmp(PodcastPath_extension("https://cdn.example.com/video.mp4", "audio/mp4"), ".m4a") == 0);
}

static void test_is_under(void) {
	assert(PodcastPath_isUnder("/r", "/r/Feed/a.mp3"));
	assert(PodcastPath_isUnder("/r", "/r/a..b/c.mp3"));
	assert(!PodcastPath_isUnder("/r", "/r2/x"));
	assert(!PodcastPath_isUnder("/r", "/r/../x"));
	assert(!PodcastPath_isUnder("/r", "/r/Feed/../../x"));
	assert(!PodcastPath_isUnder("/r", "/r/Feed/.."));
	assert(!PodcastPath_isUnder("/r", "/r/"));
	assert(!PodcastPath_isUnder("/r", "/r"));
	assert(!PodcastPath_isUnder("/r", ""));
	assert(!PodcastPath_isUnder("/r", NULL));
}

static void test_names(void) {
	char a[512], b[512];
	// FNV-1a 32 of "ep-1" is 29e99fa2, of "ep-2" 28e99e0f
	PodcastPathEpisode ep = episode("Trailer", "ep-1", "https://x.test/a.m4a?s=1");
	assert(PodcastPath_episodeFile(a, sizeof(a), "/r/Feed", &ep));
	assert(strcmp(a, "/r/Feed/Trailer-29e99fa2.m4a") == 0);
	ep = episode("Trailer", "ep-2", "https://x.test/b.mp3");
	assert(PodcastPath_episodeFile(b, sizeof(b), "/r/Feed", &ep));
	assert(strcmp(b, "/r/Feed/Trailer-28e99e0f.mp3") == 0);

	ep = episode("Trailer", "ep-1", "https://x.test/play?id=1");
	ep.mime_type = "audio/x-m4a";
	assert(PodcastPath_episodeFile(a, sizeof(a), "/r/Feed", &ep));
	assert(strcmp(a, "/r/Feed/Trailer-29e99fa2.m4a") == 0);

	ep = episode("Q&A: what? (part 1/2)", "ep-1", "https://x.test/a.mp3");
	assert(PodcastPath_episodeFile(a, sizeof(a), "/r/Feed", &ep));
	assert(strcmp(a, "/r/Feed/Q_A_ what_ _part 1_2_-29e99fa2.mp3") == 0);
	ep = episode("..", "ep-1", "https://x.test/a.mp3");
	assert(PodcastPath_episodeFile(a, sizeof(a), "/r/Feed", &ep));
	assert(strcmp(a, "/r/Feed/_-29e99fa2.mp3") == 0);

	char feed[512];
	assert(PodcastPath_feedDir(feed, sizeof(feed), "/r", "News: Daily"));
	assert(strcmp(feed, "/r/News_ Daily") == 0);
}

static void test_long_titles(void) {
	char title[512], expect[512], out[1024], full[1024];

	// 127 x U+00E9 (2 bytes each) = 254 bytes. A name may be 242 bytes, so
	// "<name>.part.headers" stays within 255; "-29e99fa2.mp3" takes 13, which
	// leaves 229 bytes of title: 114 whole characters.
	repeat(title, "\xC3\xA9", 127);
	PodcastPathEpisode ep = episode(title, "ep-1", "https://x.test/a.mp3");
	assert(PodcastPath_episodeFile(out, sizeof(out), "/r/Feed", &ep));
	repeat(expect, "\xC3\xA9", 114);
	snprintf(full, sizeof(full), "/r/Feed/%s-29e99fa2.mp3", expect);
	assert(strcmp(out, full) == 0);

	// At the cap: a 255-byte ASCII title gives a name of exactly 242 bytes
	repeat(title, "a", 255);
	ep = episode(title, "ep-1", "https://x.test/a.mp3");
	assert(PodcastPath_episodeFile(out, sizeof(out), "/r/Feed", &ep));
	repeat(expect, "a", 229);
	snprintf(full, sizeof(full), "/r/Feed/%s-29e99fa2.mp3", expect);
	assert(strcmp(out, full) == 0);
	assert(strlen(strrchr(out, '/') + 1) == 242);
	assert(strlen(strrchr(out, '/') + 1) + strlen(".part.headers") == 255);

	// The whole path stays within 498 bytes, so wget's 512-byte marker paths
	// ("<path>.part.headers") are not cut: a 480-byte folder leaves 4 bytes
	// of title even in a larger buffer.
	char dir[600];
	dir[0] = '/';
	repeat(dir + 1, "d", 479);
	ep = episode("Trailer", "ep-1", "https://x.test/a.mp3");
	assert(PodcastPath_episodeFile(out, sizeof(out), dir, &ep));
	snprintf(full, sizeof(full), "%s/Trai-29e99fa2.mp3", dir);
	assert(strcmp(out, full) == 0);
	assert(strlen(out) == 498);

	// A 39-byte buffer under "/r/Feed" leaves 17 bytes of title: five whole
	// 3-byte U+65E5 characters, never a split one.
	repeat(title, "\xE6\x97\xA5", 20);
	ep = episode(title, "ep-1", "https://x.test/a.mp3");
	char small[39];
	assert(PodcastPath_episodeFile(small, sizeof(small), "/r/Feed", &ep));
	assert(strcmp(small, "/r/Feed/\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5-29e99fa2.mp3") == 0);

	char tiny[16];
	ep = episode("Trailer", "ep-1", "https://x.test/a.mp3");
	assert(!PodcastPath_episodeFile(tiny, sizeof(tiny), "/r/Feed", &ep));
}

static void test_resolve(void) {
	char out[512], path[600], dir[600];
	snprintf(dir, sizeof(dir), "%s/My Show", root);
	assert(mkdir(dir, 0755) == 0);

	// Nothing on disk: the new-style name is the download target
	PodcastPathEpisode ep = episode("Trailer", "ep-1", "https://x.test/a.m4a");
	ep.stored = "";
	assert(PodcastPath_resolve(out, sizeof(out), root, "My Show", &ep));
	snprintf(path, sizeof(path), "%s/My Show/Trailer-29e99fa2.m4a", root);
	assert(strcmp(out, path) == 0);

	// A file saved by an older build under "<title>.mp3" is used where it is
	snprintf(path, sizeof(path), "%s/My Show/Trailer.mp3", root);
	touch(path);
	ep.stored = NULL;
	assert(PodcastPath_resolve(out, sizeof(out), root, "My Show", &ep));
	assert(strcmp(out, path) == 0);

	// The new-style file wins over the legacy one
	snprintf(path, sizeof(path), "%s/My Show/Trailer-29e99fa2.m4a", root);
	touch(path);
	assert(PodcastPath_resolve(out, sizeof(out), root, "My Show", &ep));
	assert(strcmp(out, path) == 0);

	// A recorded file survives a renamed feed and episode
	PodcastPathEpisode renamed = episode("Trailer v2", "ep-1", "https://x.test/a.m4a");
	renamed.stored = path;
	assert(PodcastPath_resolve(out, sizeof(out), root, "My Show (Renamed)", &renamed));
	assert(strcmp(out, path) == 0);

	// A recorded path outside the download root, or gone, is not used
	PodcastPathEpisode other = episode("Other", "ep-2", "https://x.test/b.mp3");
	other.stored = "/etc/hosts";
	assert(PodcastPath_resolve(out, sizeof(out), root, "My Show", &other));
	snprintf(path, sizeof(path), "%s/My Show/Other-28e99e0f.mp3", root);
	assert(strcmp(out, path) == 0);
	char gone[600];
	snprintf(gone, sizeof(gone), "%s/Old/Other-28e99e0f.mp3", root);
	other.stored = gone;
	assert(PodcastPath_resolve(out, sizeof(out), root, "My Show", &other));
	assert(strcmp(out, path) == 0);
}

static void test_remove(void) {
	char path[600], dir[600], keep[600];
	snprintf(dir, sizeof(dir), "%s/Shared", root);
	assert(mkdir(dir, 0755) == 0);
	snprintf(dir, sizeof(dir), "%s/Old Title", root);
	assert(mkdir(dir, 0755) == 0);

	// This feed's files: a recorded one in an earlier title's folder, a
	// new-style one, a legacy one and an unfinished download
	char stored[600];
	snprintf(stored, sizeof(stored), "%s/Old Title/A-29e99fa2.mp3", root);
	touch(stored);
	PodcastPathEpisode a = episode("A", "ep-1", "https://x.test/a.mp3");
	a.stored = stored;
	PodcastPathEpisode b = episode("B", "ep-2", "https://x.test/b.m4a");
	snprintf(path, sizeof(path), "%s/Shared/B-28e99e0f.m4a", root);
	touch(path);
	snprintf(path, sizeof(path), "%s/Shared/B-28e99e0f.m4a.part", root);
	touch(path);
	PodcastPathEpisode c = episode("C", "guid-a", "https://x.test/c.mp3");
	snprintf(path, sizeof(path), "%s/Shared/C.mp3", root);
	touch(path);
	// Another feed in the same sanitised folder
	snprintf(keep, sizeof(keep), "%s/Shared/Other-de2e260d.mp3", root);
	touch(keep);

	PodcastPath_removeEpisodeFiles(root, "Shared", &a);
	PodcastPath_removeEpisodeFiles(root, "Shared", &b);
	PodcastPath_removeEpisodeFiles(root, "Shared", &c);

	assert(!exists(stored));
	assert(!exists(dir)); // the emptied earlier-title folder
	snprintf(path, sizeof(path), "%s/Shared/B-28e99e0f.m4a", root);
	assert(!exists(path));
	snprintf(path, sizeof(path), "%s/Shared/B-28e99e0f.m4a.part", root);
	assert(!exists(path));
	snprintf(path, sizeof(path), "%s/Shared/C.mp3", root);
	assert(!exists(path));
	assert(exists(keep));

	// A stored path escaping the root is never deleted
	snprintf(path, sizeof(path), "%s/Shared/../outside.mp3", root);
	snprintf(keep, sizeof(keep), "%s/outside.mp3", root);
	touch(keep);
	PodcastPathEpisode bad = episode("Z", "ep-9", "https://x.test/z.mp3");
	bad.stored = path;
	char shared_root[600];
	snprintf(shared_root, sizeof(shared_root), "%s/Shared", root);
	PodcastPath_removeEpisodeFiles(shared_root, "Nothing", &bad);
	assert(exists(keep));
}

int main(void) {
	if (!mkdtemp(root))
		return 1;
	test_extension();
	test_is_under();
	test_names();
	test_long_titles();
	test_resolve();
	test_remove();

	char cmd[600];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s'", root);
	if (system(cmd) != 0)
		return 1;
	printf("test_podcast_path: all passed\n");
	return 0;
}
