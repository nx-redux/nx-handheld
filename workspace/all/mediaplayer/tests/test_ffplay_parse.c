// Host-compiled unit test for ffplay_parse.h: the subtitle filter and its
// path escaping, and the fatal open-error line match of the captured stderr.
// Build & run (from workspace/all/mediaplayer):
//   cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I. tests/test_ffplay_parse.c -o /tmp/t && /tmp/t
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../ffplay_parse.h"

static void test_escape(void) {
	char out[64];
	assert(FfplayParse_escapeFilterSquote("", out, sizeof(out)));
	assert(out[0] == '\0');

	// Never cut, never past out_size: it fits with its NUL or comes back empty
	char small[10];
	memset(small, 'X', sizeof(small));
	assert(FfplayParse_escapeFilterSquote("ab'", small, 8)); // 2 + 5 + NUL
	assert(strcmp(small, "ab\\'\\''") == 0);
	assert(small[8] == 'X');
	assert(!FfplayParse_escapeFilterSquote("abc'", small, 8));
	assert(small[0] == '\0' && small[8] == 'X');
	assert(FfplayParse_escapeFilterSquote("abcdefg", small, 8));
	assert(!FfplayParse_escapeFilterSquote("abcdefgh", small, 8));
	assert(small[0] == '\0' && small[8] == 'X');

	small[0] = 'X';
	assert(!FfplayParse_escapeFilterSquote("abc", small, 0)); // nothing written
	assert(small[0] == 'X');
}

#define V "/mnt/SDCARD/Videos/"

// Every name here was accepted by our ffplay (FFmpeg 6.1) in this exact form
static void test_subtitle_filter(void) {
	static const struct {
		const char *path, *escaped;
	} names[] = {
		{V "plain.srt", V "plain.srt"},
		{V "Schindler's List.srt", V "Schindler\\'\\''s List.srt"},
		{V "watch_v=abc.srt", V "watch_v=abc.srt"},
		{V "Show [EP=01].srt", V "Show [EP=01].srt"},
		{V "it's=1.srt", V "it\\'\\''s=1.srt"},
		{V "a, b.srt", V "a, b.srt"},
		{V "a; b.srt", V "a; b.srt"},
		{V "10: 30.srt", V "10\\: 30.srt"},
		{V "back\\slash.srt", V "back\\\\slash.srt"},
	};
	const char* scale = "scale='min(1024,iw)':-2:flags=fast_bilinear";
	char out[1024], want[1024];
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		FfplayParse_subtitleFilter(out, sizeof(out), scale, names[i].path, "/res", "Fontname=X,FontSize=32");
		snprintf(want, sizeof(want),
				 "%s,subtitles=filename='%s':fontsdir='/res':force_style='Fontname=X,FontSize=32'", scale,
				 names[i].escaped);
		assert(strcmp(out, want) == 0);
	}

	// no scale, no style (embedded subtitles)
	FfplayParse_subtitleFilter(out, sizeof(out), "", "/a.mkv", "/res", NULL);
	assert(strcmp(out, "subtitles=filename='/a.mkv':fontsdir='/res'") == 0);

	// too long: the scale filter alone, for one byte over and for a path that
	// does not even fit escaped
	char exact[128];
	FfplayParse_subtitleFilter(out, sizeof(out), scale, "/a.mkv", "/res", NULL);
	size_t len = strlen(out);
	assert(len + 1 <= sizeof(exact));
	FfplayParse_subtitleFilter(exact, len + 1, scale, "/a.mkv", "/res", NULL);
	assert(strcmp(exact, out) == 0);
	FfplayParse_subtitleFilter(exact, len, scale, "/a.mkv", "/res", NULL);
	assert(strcmp(exact, scale) == 0);
	char quotes[512];
	memset(quotes, '\'', sizeof(quotes) - 1);
	quotes[sizeof(quotes) - 1] = '\0';
	FfplayParse_subtitleFilter(out, sizeof(out), scale, quotes, "/res", NULL);
	assert(strcmp(out, scale) == 0);
	FfplayParse_subtitleFilter(out, sizeof(out), "", quotes, "/res", NULL);
	assert(out[0] == '\0');
}

static void test_fatal_line(void) {
	const char* url = "https://cdn.example.com/live/index.m3u8";
	assert(FfplayParse_isFatalLine("https://cdn.example.com/live/index.m3u8: Server returned 403 Forbidden\n", url));
	assert(FfplayParse_isFatalLine("https://cdn.example.com/live/index.m3u8: Invalid data found when processing input\n", url));
	// benign mid-stream warning
	assert(!FfplayParse_isFatalLine("[https @ 0x55d0] Stream ends prematurely at 1234, should be 5678\n", url));
	// the URL is a prefix of a longer one
	assert(!FfplayParse_isFatalLine("https://cdn.example.com/live/index.m3u8?token=1: error\n", url));
	assert(!FfplayParse_isFatalLine("https://cdn.example.com/live/index.m3u8\n", url));
	assert(!FfplayParse_isFatalLine("https://cdn.example.com/live/index.m3u", url));
	// an empty URL never matches
	assert(!FfplayParse_isFatalLine(": something\n", ""));
	assert(FfplayParse_isFatalLine("/mnt/SDCARD/Videos/a b.mkv: No such file or directory\n", "/mnt/SDCARD/Videos/a b.mkv"));
}

int main(void) {
	test_escape();
	test_subtitle_filter();
	test_fatal_line();
	printf("test_ffplay_parse: OK\n");
	return 0;
}
