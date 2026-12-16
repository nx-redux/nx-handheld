#include "play_cands.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

static bool isM3u(const char* path) {
	size_t len = strlen(path);
	return len >= 4 && strcasecmp(path + len - 4, ".m3u") == 0;
}

bool PlayCands_each(const char* path, const PlayCandsOps* ops, PlayCands_visit visit, void* ctx) {
	if (!path || !path[0])
		return false;
	if (visit(path, ctx))
		return true;
	char game[PLAY_CANDS_PATH];
	const char* resolved = path;
	if (ops->is_dir(path) && ops->dir_game_file(path, game)) {
		if (visit(game, ctx))
			return true;
		resolved = game;
	}
	char disc[PLAY_CANDS_PATH];
	if (isM3u(resolved) && ops->first_disc(resolved, disc) && strcmp(disc, path) != 0 &&
		(resolved == path || strcmp(disc, resolved) != 0))
		return visit(disc, ctx);
	return false;
}

void PlayCands_normalise(const char* path, char out[PLAY_CANDS_PATH]) {
	size_t n = 0;
	bool absolute = path[0] == '/';
	if (absolute)
		out[n++] = '/';
	size_t root = n; // segments start here; ".." never climbs above it
	for (const char* p = path; *p;) {
		while (*p == '/')
			p++;
		const char* end = p;
		while (*end && *end != '/')
			end++;
		size_t len = (size_t)(end - p);
		if (len == 0)
			break;
		if (len == 1 && p[0] == '.') {
			// "." stays where it is
		} else if (len == 2 && p[0] == '.' && p[1] == '.') {
			while (n > root && out[n - 1] != '/')
				n--;
			if (n > root)
				n--; // the slash before the dropped segment
		} else {
			if (n > root && n < PLAY_CANDS_PATH - 1)
				out[n++] = '/';
			for (size_t i = 0; i < len && n < PLAY_CANDS_PATH - 1; i++)
				out[n++] = p[i];
		}
		p = end;
	}
	out[n] = '\0';
}
