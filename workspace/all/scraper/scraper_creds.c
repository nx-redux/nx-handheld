#include "scraper_creds.h"
#include "scraper_core.h" // creds_user_path, creds_pass_path
#include "utils.h"		  // mkdir_p, writeFileAtomic

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char* CREDS_TEMPLATE_HEADER =
	"# Artwork Manager credentials (also editable in Artwork Manager > Settings)\n";

static void copyTrimmed(char* dst, size_t dst_size, const char* src) {
	if (!dst || dst_size == 0)
		return;
	dst[0] = '\0';
	if (!src)
		return;
	while (*src && isspace((unsigned char)*src))
		src++;
	size_t len = strlen(src);
	while (len > 0 && isspace((unsigned char)src[len - 1]))
		len--;
	if (len >= 2 && ((src[0] == '"' && src[len - 1] == '"') || (src[0] == '\'' && src[len - 1] == '\''))) {
		src++;
		len -= 2;
	}
	if (len >= dst_size)
		len = dst_size - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
}

static void ensureParentDir(const char* path) {
	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s", path);
	char* slash = strrchr(dir, '/');
	if (slash && slash > dir) {
		*slash = '\0';
		mkdir_p(dir);
	}
}

void ScraperCreds_path(char* out, size_t out_size) {
	snprintf(out, out_size, "%s/scraper.env", SHARED_USERDATA_PATH);
}

bool ScraperCreds_ensureFile(const char* path) {
	if (!path || !path[0])
		return false;
	if (access(path, F_OK) == 0)
		return true;
	ensureParentDir(path);
	ScraperCreds empty = {0};
	return ScraperCreds_saveTo(path, &empty);
}

void ScraperCreds_loadFrom(const char* path, ScraperCreds* out) {
	memset(out, 0, sizeof(*out));
	if (!path || !path[0])
		return;

	FILE* f = fopen(path, "r");
	if (!f)
		return;

	char line[512];
	while (fgets(line, sizeof(line), f)) {
		char* p = line;
		while (*p && isspace((unsigned char)*p))
			p++;
		if (*p == '\0' || *p == '#')
			continue;
		char* eq = strchr(p, '=');
		if (!eq)
			continue;
		*eq = '\0';
		char key[64];
		copyTrimmed(key, sizeof(key), p);
		const char* val = eq + 1;

		if (strcmp(key, "SCREENSCRAPER_USER") == 0)
			copyTrimmed(out->ss_user, sizeof(out->ss_user), val);
		else if (strcmp(key, "SCREENSCRAPER_PASSWORD") == 0)
			copyTrimmed(out->ss_pass, sizeof(out->ss_pass), val);
		else if (strcmp(key, "STEAMGRIDDB_API_KEY") == 0)
			copyTrimmed(out->sgdb_key, sizeof(out->sgdb_key), val);
	}
	fclose(f);
}

static void stripNewlines(char* dst, size_t dst_size, const char* src) {
	size_t j = 0;
	for (size_t i = 0; src && src[i] && j + 1 < dst_size; i++) {
		if (src[i] != '\r' && src[i] != '\n')
			dst[j++] = src[i];
	}
	dst[j] = '\0';
}

bool ScraperCreds_saveTo(const char* path, const ScraperCreds* c) {
	if (!path || !path[0] || !c)
		return false;
	ensureParentDir(path);
	char u[sizeof(c->ss_user)], p[sizeof(c->ss_pass)], k[sizeof(c->sgdb_key)];
	stripNewlines(u, sizeof(u), c->ss_user);
	stripNewlines(p, sizeof(p), c->ss_pass);
	stripNewlines(k, sizeof(k), c->sgdb_key);

	char buf[768];
	int len = snprintf(buf, sizeof(buf),
					   "%s"
					   "SCREENSCRAPER_USER=%s\n"
					   "SCREENSCRAPER_PASSWORD=%s\n"
					   "STEAMGRIDDB_API_KEY=%s\n",
					   CREDS_TEMPLATE_HEADER, u, p, k);
	return len > 0 && (size_t)len < sizeof(buf) && writeFileAtomic(path, buf, (size_t)len);
}

static void readLegacyFile(const char* path, char* out, size_t out_size) {
	out[0] = '\0';
	FILE* f = fopen(path, "r");
	if (!f)
		return;
	if (fgets(out, (int)out_size, f)) {
		char* nl = strpbrk(out, "\r\n");
		if (nl)
			*nl = '\0';
	}
	fclose(f);
}

void ScraperCreds_load(ScraperCreds* out) {
	char path[MAX_PATH];
	ScraperCreds_path(path, sizeof(path));
	ScraperCreds_ensureFile(path);
	ScraperCreds_loadFrom(path, out);

	// Carry over legacy .userdata/shared/.scraper/ss_{user,pass}.txt once
	if (!out->ss_user[0] && !out->ss_pass[0]) {
		char legacy_user[sizeof(out->ss_user)] = "";
		char legacy_pass[sizeof(out->ss_pass)] = "";
		readLegacyFile(creds_user_path(), legacy_user, sizeof(legacy_user));
		readLegacyFile(creds_pass_path(), legacy_pass, sizeof(legacy_pass));
		if (legacy_user[0] || legacy_pass[0]) {
			snprintf(out->ss_user, sizeof(out->ss_user), "%s", legacy_user);
			snprintf(out->ss_pass, sizeof(out->ss_pass), "%s", legacy_pass);
			// removed once carried over, or a later logout is undone by the
			// next import
			if (ScraperCreds_saveTo(path, out)) {
				unlink(creds_user_path());
				unlink(creds_pass_path());
			}
		}
	}
}

bool ScraperCreds_save(const ScraperCreds* c) {
	char path[MAX_PATH];
	ScraperCreds_path(path, sizeof(path));
	return ScraperCreds_saveTo(path, c);
}
