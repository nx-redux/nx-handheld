#include "m3u_ext.h"
#include "str_trim.h"

#include <stdio.h>
#include <string.h>

int M3UExt_getAttr(const char* extinf_line, const char* attr, char* out, size_t out_sz) {
	if (!out || out_sz == 0)
		return 0;
	out[0] = '\0';
	if (!extinf_line || !attr || !attr[0])
		return 0;

	char needle[64];
	int nlen = snprintf(needle, sizeof(needle), "%s=\"", attr);
	if (nlen <= 0 || (size_t)nlen >= sizeof(needle))
		return 0;

	const char* p = strstr(extinf_line, needle);
	if (!p)
		return 0;
	p += (size_t)nlen;
	const char* end = strchr(p, '"');
	if (!end)
		return 0;

	size_t val_len = (size_t)(end - p);
	bool truncated = val_len >= out_sz;
	size_t copy_len = truncated ? out_sz - 1 : val_len;
	memcpy(out, p, copy_len);
	out[copy_len] = '\0';
	return truncated ? -1 : 1;
}

bool M3UExt_getTitle(const char* extinf_line, char* out, size_t out_sz) {
	if (!out || out_sz == 0)
		return false;
	out[0] = '\0';
	if (!extinf_line)
		return false;

	const char* comma = NULL;
	bool quoted = false;
	for (const char* p = extinf_line; *p && !comma; p++) {
		if (*p == '"')
			quoted = !quoted;
		else if (*p == ',' && !quoted)
			comma = p;
	}
	if (!comma || strstr(comma, "=\""))
		comma = strrchr(extinf_line, ',');
	if (!comma)
		return false;

	const char* name = comma + 1;
	while (*name == ' ' || *name == '\t')
		name++;
	snprintf(out, out_sz, "%s", name);
	strTrimRight(out, "\n\r ");
	return out[0] != '\0';
}

// fgets that swallows the rest of any over-long line so a huge #EXTINF line is
// consumed as one line rather than letting its tail masquerade as a URI.
static char* m3u_read_line(char* buf, int sz, FILE* f) {
	if (!fgets(buf, sz, f))
		return NULL;
	size_t len = strlen(buf);
	if (len > 0 && buf[len - 1] == '\n')
		return buf;
	if (len < (size_t)(sz - 1))
		return buf;
	int c;
	while ((c = fgetc(f)) != EOF && c != '\n') {
	}
	return buf;
}

bool M3UExt_parseFile(const char* path, M3UExtEntryFn cb, void* ctx) {
	if (!path || !cb)
		return false;
	FILE* f = fopen(path, "r");
	if (!f)
		return false;

	char line[2048];
	char extinf[2048];
	extinf[0] = '\0';
	bool has_extinf = false;

	while (m3u_read_line(line, sizeof(line), f)) {
		if (strncmp(line, "#EXTINF", 7) == 0) {
			strTrimRight(line, "\r\n");
			snprintf(extinf, sizeof(extinf), "%s", line);
			has_extinf = true;
			continue;
		}
		if (line[0] == '#')
			continue; // other directives (#EXTM3U, #EXTVLCOPT, comments)

		strTrimRight(line, "\n\r ");
		if (line[0] == '\0')
			continue; // blank line

		bool cont = cb(line, has_extinf ? extinf : "", has_extinf, ctx);
		has_extinf = false;
		extinf[0] = '\0';
		if (!cont)
			break;
	}

	fclose(f);
	return true;
}
