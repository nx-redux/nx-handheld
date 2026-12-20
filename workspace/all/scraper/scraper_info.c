#include "scraper_info.h"
#include "cjson/cJSON.h"
#include "defines.h" // MAX_PATH
#include "utils.h"	 // mkdir_p, writeFileAtomic

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void Scraper_infoPath(const char* out_png, char* out, size_t out_size) {
	if (!out || out_size == 0)
		return;
	out[0] = '\0';
	if (!out_png || !out_png[0])
		return;

	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s", out_png);
	char* slash = strrchr(dir, '/');
	char base[256];
	if (slash) {
		*slash = '\0';
		snprintf(base, sizeof(base), "%s", slash + 1);
	} else {
		dir[0] = '\0';
		snprintf(base, sizeof(base), "%s", out_png);
	}
	char* dot = strrchr(base, '.');
	if (dot && dot != base)
		*dot = '\0';

	if (dir[0])
		snprintf(out, out_size, "%s/info/%s.json", dir, base);
	else
		snprintf(out, out_size, "info/%s.json", base);
}

static cJSON* readExistingJson(const char* path) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 0 || sz > 256 * 1024) {
		fclose(f);
		return NULL;
	}
	char* buf = malloc((size_t)sz + 1);
	if (!buf) {
		fclose(f);
		return NULL;
	}
	size_t n = fread(buf, 1, (size_t)sz, f);
	fclose(f);
	buf[n] = '\0';
	cJSON* root = cJSON_Parse(buf);
	free(buf);
	if (root && !cJSON_IsObject(root)) {
		cJSON_Delete(root);
		return NULL;
	}
	return root;
}

static void setOrReplaceStr(cJSON* obj, const char* key, const char* val) {
	if (!val || !val[0])
		return;
	cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
	cJSON_AddStringToObject(obj, key, val);
}

bool ScraperInfo_save(const char* out_png, const ScraperGameInfo* info, int sgdb_id) {
	bool have_facts = info && info->has_info;
	if (!out_png || !out_png[0] || (!have_facts && sgdb_id <= 0))
		return false;

	char path[MAX_PATH];
	Scraper_infoPath(out_png, path, sizeof(path));
	if (!path[0])
		return false;

	cJSON* root = readExistingJson(path);
	if (!root)
		root = cJSON_CreateObject();
	if (!root)
		return false;

	if (have_facts) {
		setOrReplaceStr(root, "synopsis", info->synopsis);
		setOrReplaceStr(root, "genre", info->genre);
		setOrReplaceStr(root, "year", info->year);
		setOrReplaceStr(root, "publisher", info->publisher);
		setOrReplaceStr(root, "lang", info->lang);
		setOrReplaceStr(root, "ssId", info->ss_id);
		cJSON_DeleteItemFromObjectCaseSensitive(root, "fetchedAt");
		cJSON_AddNumberToObject(root, "fetchedAt", (double)((long long)time(NULL) * 1000LL));
	}
	if (sgdb_id > 0) {
		char id_str[32];
		snprintf(id_str, sizeof(id_str), "%d", sgdb_id);
		setOrReplaceStr(root, "sgdbId", id_str);
	}

	char* printed = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	if (!printed)
		return false;

	char dir[MAX_PATH];
	snprintf(dir, sizeof(dir), "%s", path);
	char* slash = strrchr(dir, '/');
	if (slash && slash > dir) {
		*slash = '\0';
		mkdir_p(dir);
	}

	bool ok = writeFileAtomic(path, printed, strlen(printed));
	free(printed);
	return ok;
}
