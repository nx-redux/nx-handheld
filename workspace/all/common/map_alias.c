#include "map_alias.h"
#include "file_util.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool MapAlias_parseLine(char* line, char** out_key, char** out_val) {
	if (!line)
		return false;
	size_t len = strlen(line);
	while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
		line[--len] = '\0';
	char* tab = strchr(line, '\t');
	if (!tab || tab == line)
		return false;
	*tab = '\0';
	char* val = tab + 1;
	// Drop any 3rd tab column and trailing whitespace (tabs/CR/spaces) so
	// tab-separated caches never break and rows never display blank.
	val[strcspn(val, "\t")] = '\0';
	size_t vlen = strlen(val);
	while (vlen > 0 && isspace((unsigned char)val[vlen - 1]))
		val[--vlen] = '\0';
	if (vlen == 0)
		return false;
	if (out_key)
		*out_key = line;
	if (out_val)
		*out_val = val;
	return true;
}

void MapAlias_readBuffer(const char* text, MapAliasVisitFn cb, void* ctx) {
	if (!text || !cb)
		return;
	const char* p = text;
	char stack_buf[1024];
	while (*p) {
		const char* nl = strchr(p, '\n');
		size_t line_len = nl ? (size_t)(nl - p) : strlen(p);
		char* buf = stack_buf;
		char* heap_buf = NULL;
		if (line_len >= sizeof(stack_buf)) {
			heap_buf = (char*)malloc(line_len + 1);
			if (!heap_buf)
				return;
			buf = heap_buf;
		}
		memcpy(buf, p, line_len);
		buf[line_len] = '\0';
		char *key, *val;
		bool cont = true;
		if (MapAlias_parseLine(buf, &key, &val))
			cont = cb(key, val, ctx);
		free(heap_buf);
		if (!cont)
			return;
		p = nl ? nl + 1 : p + line_len;
	}
}

bool MapAlias_readFile(const char* map_path, MapAliasVisitFn cb, void* ctx) {
	if (!map_path || !cb)
		return false;
	char* text = allocFileCapped(map_path, 16 * 1024 * 1024L, NULL);
	if (!text)
		return false;
	MapAlias_readBuffer(text, cb, ctx);
	free(text);
	return true;
}

typedef struct {
	const char* target;
	char* out;
	size_t out_size;
	bool found;
} LookupCtx;

static bool lookup_cb(const char* key, const char* val, void* ud) {
	LookupCtx* c = (LookupCtx*)ud;
	if (strcmp(key, c->target) == 0) {
		if (c->out && c->out_size > 0)
			snprintf(c->out, c->out_size, "%s", val);
		c->found = true;
		return false;
	}
	return true;
}

bool MapAlias_lookupBuffer(const char* text, const char* key, char* out, size_t out_size) {
	if (!text || !key || !key[0])
		return false;
	LookupCtx ctx = {.target = key, .out = out, .out_size = out_size, .found = false};
	MapAlias_readBuffer(text, lookup_cb, &ctx);
	return ctx.found;
}

bool MapAlias_lookup(const char* map_path, const char* key, char* out, size_t out_size) {
	if (!map_path || !key || !key[0])
		return false;
	LookupCtx ctx = {.target = key, .out = out, .out_size = out_size, .found = false};
	MapAlias_readFile(map_path, lookup_cb, &ctx);
	return ctx.found;
}

bool MapAlias_forPath(const char* rom_path, char* out, size_t out_size) {
	if (!rom_path || !out || out_size == 0)
		return false;
	const char* slash = strrchr(rom_path, '/');
	if (!slash || !slash[1])
		return false;
	char map_path[PATH_MAX + 8];
	int dir_len = (int)(slash - rom_path);
	int n = snprintf(map_path, sizeof(map_path), "%.*s/map.txt", dir_len, rom_path);
	if (n < 0 || (size_t)n >= sizeof(map_path))
		return false;
	return MapAlias_lookup(map_path, slash + 1, out, out_size);
}

char* LineRewrite_filter(const char* data, size_t len, const char* key, bool map_key,
						 const char* replacement, bool append_if_absent, size_t* out_len, bool* changed) {
	size_t key_len = strlen(key);
	size_t rep_len = replacement ? strlen(replacement) : 0;
	size_t lines = 1;
	for (size_t i = 0; i < len; i++)
		if (data[i] == '\n')
			lines++;
	char* out = (char*)malloc(len + (lines + 1) * rep_len + 2);
	if (!out)
		return NULL;
	size_t n = 0;
	bool matched = false;
	size_t pos = 0;
	while (pos < len) {
		const char* line = data + pos;
		const char* nl = (const char*)memchr(line, '\n', len - pos);
		size_t raw_len = nl ? (size_t)(nl - line) + 1 : len - pos;
		size_t cmp_len = nl ? (size_t)(nl - line) : raw_len;
		if (cmp_len > 0 && line[cmp_len - 1] == '\r')
			cmp_len--;
		bool is_match;
		if (map_key) {
			const char* tab = (const char*)memchr(line, '\t', cmp_len);
			is_match = tab && (size_t)(tab - line) == key_len && memcmp(line, key, key_len) == 0;
		} else {
			is_match = cmp_len == key_len && memcmp(line, key, key_len) == 0;
		}
		if (is_match) {
			matched = true;
			if (replacement) {
				memcpy(out + n, replacement, rep_len);
				n += rep_len;
			}
		} else {
			memcpy(out + n, line, raw_len);
			n += raw_len;
		}
		pos += raw_len;
	}
	if (!matched && append_if_absent && replacement) {
		if (n > 0 && out[n - 1] != '\n')
			out[n++] = '\n';
		memcpy(out + n, replacement, rep_len);
		n += rep_len;
		matched = true;
	}
	out[n] = '\0';
	*out_len = n;
	*changed = matched;
	return out;
}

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
				char* grown = (char*)realloc(data, ncap);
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
	} else if (!append_if_absent) {
		return 0;
	}

	size_t out_len = 0;
	bool changed = false;
	char* out = LineRewrite_filter(data ? data : "", data_len, key, map_key, replacement, append_if_absent, &out_len, &changed);
	free(data);
	if (!out)
		return -1;
	int r = 0;
	if (changed)
		r = file_write_atomic(path, out, out_len) ? 1 : -1;
	free(out);
	return r;
}

bool MapFile_setAlias(const char* map_path, const char* key, const char* value) {
	size_t len = strlen(key) + strlen(value) + 3;
	char* pair = (char*)malloc(len);
	if (!pair)
		return false;
	snprintf(pair, len, "%s\t%s\n", key, value);
	int r = MapFile_rewriteLines(map_path, key, true, pair, true);
	free(pair);
	return r == 1;
}

void MapFile_dropKey(const char* map_path, const char* key) {
	(void)MapFile_rewriteLines(map_path, key, true, NULL, false);
}
