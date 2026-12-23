#include "mapfile.h"

#include "api.h"
#include "utils.h"
#include "line_rewrite.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The whole
// file is read (no line-length limit), filtered in memory (LineRewrite_filter)
// and replaced with writeFileAtomic (tmp + fsync + rename), so a full card or a
// power cut never leaves it empty or cut short, and the original stays on any
// failure. A missing file reads as empty. Returns 1 if the file was rewritten,
// 0 if nothing changed, -1 on a read or write error.
int MapFile_rewriteLines(const char* path, const char* key, bool map_key, const char* replacement, bool append_if_absent) {
	char* data = NULL;
	size_t data_len = 0;
	FILE* in = fopen(path, "rb");
	if (in) {
		size_t cap = 0;
		char chunk[4096];
		size_t n;
		while ((n = fread(chunk, 1, sizeof(chunk), in)) > 0) {
			if (data_len + n > cap) {
				size_t ncap = cap ? cap * 2 : 8192;
				char* grown = realloc(data, ncap);
				if (!grown) {
					free(data);
					fclose(in);
					return -1;
				}
				data = grown;
				cap = ncap;
			}
			memcpy(data + data_len, chunk, n);
			data_len += n;
		}
		bool read_failed = ferror(in) != 0;
		fclose(in);
		if (read_failed) {
			free(data);
			return -1;
		}
	} else if (!append_if_absent)
		return 0; // nothing to prune

	size_t out_len = 0;
	bool changed = false;
	char* out = LineRewrite_filter(data ? data : "", data_len, key, map_key, replacement, append_if_absent, &out_len, &changed);
	free(data);
	if (!out)
		return -1;
	int r = 0;
	if (changed) {
		r = writeFileAtomic(path, out, out_len) ? 1 : -1;
		if (r < 0)
			LOG_error("rewrite %s failed, original kept\n", path);
	}
	free(out);
	return r;
}

// Upsert a display alias into a map.txt: rewrite `key`'s value to `value`, or
// append the pair if absent. Atomic (MapFile_rewriteLines). Used when renaming
// an aliased entry — the alias IS the shown name, so we edit it instead of the
// file. Returns false when the map could not be written (unwritable dir, full
// card); the old map.txt is then left as it was.
bool MapFile_setAlias(const char* map_path, const char* key, const char* value) {
	size_t len = strlen(key) + strlen(value) + 3;
	char* pair = malloc(len);
	if (!pair)
		return false;
	snprintf(pair, len, "%s\t%s\n", key, value);
	int r = MapFile_rewriteLines(map_path, key, true, pair, true);
	free(pair);
	return r == 1;
}

// Remove a basename-keyed alias line from a map.txt (key<TAB>alias). Used on
// delete so a later file that reuses the name doesn't inherit the dead entry's
// alias. No-op if the file or the key is absent.
void MapFile_dropKey(const char* map_path, const char* key) {
	MapFile_rewriteLines(map_path, key, true, NULL, false);
}
