#include "config_io.h"
#include "defines.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void CFG_settingsPath(char* out, size_t cap) {
	const char* shared_userdata = getenv("SHARED_USERDATA_PATH");
	if (!shared_userdata || !shared_userdata[0])
		shared_userdata = SHARED_USERDATA_PATH;
	snprintf(out, cap, "%s/minuisettings.txt", shared_userdata);
}

bool CFG_fileKeyInt(const char* buf, const char* key_eq, int* out) {
	if (!buf || !key_eq || !out)
		return false;
	size_t klen = strlen(key_eq);
	const char* p = buf;
	while (p && *p) {
		if (strncmp(p, key_eq, klen) == 0)
			return sscanf(p + klen, "%d", out) == 1;
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	return false;
}

int CFG_lineKeyLen(const char* line, size_t len) {
	for (size_t i = 0; i < len; i++) {
		if (line[i] == '=')
			return (int)i;
		if (line[i] == '\n')
			break;
	}
	return -1;
}

bool CFG_mergeSerialized(const char* old_buf, size_t old_len, const char* ours,
						 char* merged, size_t merged_cap, size_t* out_len) {
	if (!old_buf || !ours || !merged || merged_cap == 0 || !out_len)
		return false;

	int oalloc = 1;
	for (const char* q = ours; *q; q++)
		if (*q == '\n')
			oalloc++;

	const char** olines = malloc((size_t)oalloc * sizeof(*olines));
	size_t* olens = malloc((size_t)oalloc * sizeof(*olens));
	bool* used = calloc((size_t)oalloc, sizeof(*used));
	if (!olines || !olens || !used) {
		printf("[CFG] out of memory merging settings, writing them alone\n");
		free(olines);
		free(olens);
		free(used);
		return false;
	}

	bool ok = false;
	if (old_len < CFG_FILE_MAX - 1) {
		int ocount = 0;
		for (const char* q = ours; *q && ocount < oalloc; q += olens[ocount - 1]) {
			const char* nl = strchr(q, '\n');
			olines[ocount] = q;
			olens[ocount] = nl ? (size_t)(nl - q) + 1 : strlen(q);
			ocount++;
		}

		size_t moff = 0;
		bool overflow = false;
		for (const char* p = old_buf; *p && !overflow;) {
			const char* nl = strchr(p, '\n');
			size_t len = nl ? (size_t)(nl - p) + 1 : strlen(p);
			int klen = CFG_lineKeyLen(p, len);
			int match = -1;
			if (klen > 0) {
				for (int i = 0; i < ocount; i++) {
					if (CFG_lineKeyLen(olines[i], olens[i]) == klen &&
						strncmp(p, olines[i], (size_t)klen) == 0) {
						match = i;
						break;
					}
				}
			}
			if (match >= 0) {
				if (!used[match]) {
					used[match] = true;
					if (moff + olens[match] < merged_cap) {
						memcpy(merged + moff, olines[match], olens[match]);
						moff += olens[match];
					} else {
						overflow = true;
					}
				}
			} else {
				if (moff + len + 1 < merged_cap) {
					memcpy(merged + moff, p, len);
					moff += len;
					if (merged[moff - 1] != '\n')
						merged[moff++] = '\n';
				} else {
					overflow = true;
				}
			}
			p += len;
		}
		for (int i = 0; i < ocount && !overflow; i++) {
			if (used[i])
				continue;
			if (moff + olens[i] < merged_cap) {
				memcpy(merged + moff, olines[i], olens[i]);
				moff += olens[i];
			} else {
				overflow = true;
			}
		}
		if (!overflow) {
			merged[moff] = '\0';
			*out_len = moff;
			ok = true;
		}
	}

	free(olines);
	free(olens);
	free(used);
	return ok;
}

void CFG_formatJsonString(const char* src, char* dst, size_t dst_cap) {
	if (!dst || dst_cap == 0)
		return;
	if (dst_cap < 3) {
		dst[0] = '\0';
		return;
	}
	size_t off = 0;
	dst[off++] = '"';
	for (const unsigned char* p = (const unsigned char*)(src ? src : ""); *p; p++) {
		unsigned char c = *p;
		char esc[8];
		size_t elen = 0;
		if (c == '"' || c == '\\') {
			esc[0] = '\\';
			esc[1] = (char)c;
			elen = 2;
		} else if (c == '\b') {
			esc[0] = '\\';
			esc[1] = 'b';
			elen = 2;
		} else if (c == '\f') {
			esc[0] = '\\';
			esc[1] = 'f';
			elen = 2;
		} else if (c == '\n') {
			esc[0] = '\\';
			esc[1] = 'n';
			elen = 2;
		} else if (c == '\r') {
			esc[0] = '\\';
			esc[1] = 'r';
			elen = 2;
		} else if (c == '\t') {
			esc[0] = '\\';
			esc[1] = 't';
			elen = 2;
		} else if (c < 0x20) {
			elen = (size_t)snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)c);
		} else {
			esc[0] = (char)c;
			elen = 1;
		}
		// Reserve 2 bytes for closing '"' and NUL
		if (off + elen + 2 > dst_cap)
			break;
		memcpy(dst + off, esc, elen);
		off += elen;
	}
	dst[off++] = '"';
	dst[off] = '\0';
}
