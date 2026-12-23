#ifndef SETTINGS_KV_H
#define SETTINGS_KV_H

// Header-only readers and line splitters for key=value files (minuisettings.txt,
// xtras metadata, scraper prefs, usblink state), for tools and daemons that
// don't link config.c. No SDL; host-tested in common/tests/test_settings_kv.c.

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// In-place key=value line splitter: strips trailing \r and \n, NUL-terminates
// at the first '=' (requiring a non-empty key before '='), and writes pointers
// into `line` to *out_key and *out_val. Returns false when no '=' or empty key.
static inline bool settings_kv_split(char* line, const char** out_key, const char** out_val) {
	if (!line)
		return false;
	size_t len = strlen(line);
	while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
		line[--len] = '\0';
	char* eq = strchr(line, '=');
	if (!eq || eq == line)
		return false;
	*eq = '\0';
	if (out_key)
		*out_key = line;
	if (out_val)
		*out_val = eq + 1;
	return true;
}

// Value of `line` when it starts with exactly "key=", else NULL (so "keyX=" and
// "xkey=" don't match "key").
static inline const char* settings_kv_value(const char* line, const char* key) {
	size_t n = strlen(key);
	if (strncmp(line, key, n) != 0 || line[n] != '=')
		return NULL;
	return line + n + 1;
}

// Raw string value of `key` (trailing \r\n stripped): the first "key=" line
// wins. Returns false when the file or key is missing or out_size is 0.
static inline bool settings_kv_str(const char* path, const char* key, char* out, size_t out_size) {
	if (!path || !key || !out || out_size == 0)
		return false;
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	char line[512];
	bool found = false;
	while (fgets(line, sizeof(line), f)) {
		const char* v = settings_kv_value(line, key);
		if (!v)
			continue;
		size_t n = strlen(v);
		while (n > 0 && (v[n - 1] == '\n' || v[n - 1] == '\r'))
			n--;
		if (n >= out_size)
			n = out_size - 1;
		memcpy(out, v, n);
		out[n] = '\0';
		found = true;
		break;
	}
	fclose(f);
	return found;
}

// Integer value of `key`, scanf "%i" style (decimal, 0x hex, 0 octal; leading
// spaces skipped): the first "key=" line whose value parses wins. fallback
// when the file or such a line is missing.
static inline int settings_kv_int(const char* path, const char* key, int fallback) {
	FILE* f = fopen(path, "r");
	if (!f)
		return fallback;
	char line[256];
	int value = fallback;
	while (fgets(line, sizeof(line), f)) {
		const char* v = settings_kv_value(line, key);
		if (!v)
			continue;
		char* end;
		long parsed = strtol(v, &end, 0);
		if (end != v) {
			value = (int)parsed;
			break;
		}
	}
	fclose(f);
	return value;
}

// Hex value of `key` written as 0x... / 0X... (a theme color): the first
// "key=" line with such a value wins. false when missing.
static inline bool settings_kv_hex(const char* path, const char* key, unsigned* out) {
	FILE* f = fopen(path, "r");
	if (!f)
		return false;
	char line[256];
	bool found = false;
	while (!found && fgets(line, sizeof(line), f)) {
		const char* v = settings_kv_value(line, key);
		found = v && (sscanf(v, "0x%x", out) == 1 || sscanf(v, "0X%x", out) == 1);
	}
	fclose(f);
	return found;
}

#endif // SETTINGS_KV_H
