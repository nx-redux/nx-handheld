#ifndef __FFPLAY_PARSE_H__
#define __FFPLAY_PARSE_H__

// Pure text helpers of ffplay_engine.c, split out so they can be unit-tested
// on the host: see tests/test_ffplay_parse.c.

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// Escape a path for a single-quoted option value in an ffmpeg filtergraph. ffmpeg
// reads the value twice, so there are two steps: \ ' and : get a backslash for the
// filter's option parser, then every ' is written as '\'' (close-quote,
// backslash-quote, reopen-quote) for the graph parser around it. False, with an
// empty out, when the result does not fit: a cut path must never be used.
static inline bool FfplayParse_escapeFilterSquote(const char* in, char* out, size_t out_size) {
	if (out_size == 0)
		return false;
	size_t j = 0;
	for (; *in; in++) {
		char one[3] = {*in, '\0', '\0'};
		const char* esc = one;
		if (*in == '\'') {
			esc = "\\'\\''";
		} else if (*in == '\\' || *in == ':') {
			one[0] = '\\';
			one[1] = *in;
		}
		size_t n = strlen(esc);
		if (j + n >= out_size) {
			out[0] = '\0';
			return false;
		}
		memcpy(out + j, esc, n);
		j += n;
	}
	out[j] = '\0';
	return true;
}

// Build a -vf value: scale (may be empty), then the subtitles of path. style is a
// force_style value or NULL. The path goes in as filename=, by name: without it a
// path like "/Videos/watch_v=abc.srt" is read as an option called "/Videos/watch_v".
// When the whole does not fit, out is scale alone: ffplay drops all of a filter it
// cannot read, the scale-down too.
static inline void FfplayParse_subtitleFilter(char* out, size_t out_size, const char* scale, const char* path,
											  const char* fonts_dir, const char* style) {
	char esc[1024];
	if (FfplayParse_escapeFilterSquote(path, esc, sizeof(esc))) {
		int n = snprintf(out, out_size, "%s%ssubtitles=filename='%s':fontsdir='%s'%s%s%s", scale,
						 scale[0] ? "," : "", esc, fonts_dir, style ? ":force_style='" : "", style ? style : "",
						 style ? "'" : "");
		if (n >= 0 && (size_t)n < out_size)
			return;
	}
	snprintf(out, out_size, "%s", scale);
}

// ffplay/ffmpeg exits 0 even when it fails to OPEN the input (e.g. "Invalid
// data found when processing input", "Server returned 403 Forbidden"). On a
// fatal open failure it prints a line beginning with the input URL followed by
// ':'. True for such a line of the captured stderr — distinct from benign
// mid-stream warnings like "[https @ ...] Stream ends prematurely" which a
// working stream may print.
static inline bool FfplayParse_isFatalLine(const char* line, const char* url) {
	size_t urllen = strlen(url);
	return urllen > 0 && strncmp(line, url, urllen) == 0 && line[urllen] == ':';
}

#endif
