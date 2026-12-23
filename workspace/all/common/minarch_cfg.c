#include "minarch_cfg.h"
#include "file_util.h"
#include "game_preset.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char* MinarchCfg_deviceTag(void) {
	const char* dev = getenv("DEVICE");
	return (dev && dev[0]) ? dev : NULL;
}

bool MinarchCfg_userPath(const char* config_dir, const char* alt_name,
						 const char* device_tag, char* out, size_t out_size) {
	if (!config_dir || !config_dir[0] || !out || out_size == 0)
		return false;
	const char* stem = (alt_name && alt_name[0]) ? alt_name : "minarch";
	const char* dev = (device_tag && device_tag[0]) ? device_tag : NULL;
	int n = snprintf(out, out_size, "%s/%s%s%s.cfg", config_dir, stem, dev ? "-" : "", dev ? dev : "");
	return n > 0 && (size_t)n < out_size;
}

size_t MinarchCfg_peekLine(const char* cursor, char* buf, size_t buf_size) {
	const char* eol = strchr(cursor, '\n');
	size_t raw_len = eol ? (size_t)(eol - cursor + 1) : strlen(cursor);
	if (buf && buf_size > 0) {
		size_t copy_len = raw_len;
		if (copy_len >= buf_size)
			copy_len = buf_size - 1;
		memcpy(buf, cursor, copy_len);
		buf[copy_len] = '\0';
	}
	return raw_len;
}

bool MinarchCfg_parseLine(char* line, char** out_key, char** out_val, bool* out_locked) {
	if (!line)
		return false;
	size_t len = strlen(line);
	while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
		line[--len] = '\0';
	char* p = line;
	bool lock = false;
	if (*p == '-') {
		lock = true;
		p++;
	}
	char* sep = strstr(p, " = ");
	if (!sep || sep == p)
		return false;
	*sep = '\0';
	if (out_key)
		*out_key = p;
	if (out_val)
		*out_val = sep + 3;
	if (out_locked)
		*out_locked = lock;
	return true;
}

int MinarchCfg_getValue(const char* cfg, const char* key, char* out_value, size_t out_size, int* out_lock) {
	if (!cfg || !key || !out_value || out_size == 0)
		return 0;
	size_t key_len = strlen(key);
	const char* tmp = cfg;
	while ((tmp = strstr(tmp, key)) != NULL) {
		const char* at = tmp;
		tmp += key_len;
		int locked = at > cfg && *(at - 1) == '-';
		const char* line_start = locked ? at - 1 : at;
		if ((line_start == cfg || *(line_start - 1) == '\n') && strncmp(tmp, " = ", 3) == 0) {
			if (out_lock != NULL && locked)
				*out_lock = 1;
			break;
		}
	}
	if (!tmp)
		return 0;
	tmp += 3;

	size_t vlen = strcspn(tmp, "\r\n");
	if (vlen >= out_size)
		vlen = out_size - 1;
	memcpy(out_value, tmp, vlen);
	out_value[vlen] = '\0';
	return 1;
}

bool MinarchCfg_getTierValue(const MinarchCfgTier* tier, const char* key,
							 char* out_value, size_t out_size, bool* out_tier_locked) {
	if (!tier || !key || !out_value || out_size == 0)
		return false;
	bool matched = false;
	bool tier_lock = false;
	if (tier->base) {
		int l = 0;
		if (MinarchCfg_getValue(tier->base, key, out_value, out_size, &l)) {
			matched = true;
			tier_lock = (l != 0);
		}
	}
	if (tier->dev) {
		int l = 0;
		if (MinarchCfg_getValue(tier->dev, key, out_value, out_size, &l)) {
			matched = true;
			tier_lock = (l != 0);
		}
	}
	if (matched && out_tier_locked)
		*out_tier_locked = tier_lock;
	return matched;
}

void MinarchCfgTier_loadDir(MinarchCfgTier* t, const char* dir, const char* stem, const char* device_tag) {
	if (!t)
		return;
	t->base = NULL;
	t->dev = NULL;
	if (!dir || !dir[0] || !stem || !stem[0])
		return;
	char path[PATH_MAX];
	int n = snprintf(path, sizeof(path), "%s/%s.cfg", dir, stem);
	if (n > 0 && (size_t)n < sizeof(path))
		t->base = allocFileCapped(path, LONG_MAX, NULL);
	if (device_tag && device_tag[0]) {
		n = snprintf(path, sizeof(path), "%s/%s-%s.cfg", dir, stem, device_tag);
		if (n > 0 && (size_t)n < sizeof(path))
			t->dev = allocFileCapped(path, LONG_MAX, NULL);
	}
}

void MinarchCfgTier_loadResolved(MinarchCfgTier* t, const char* resolved_path, const char* stem) {
	if (!t)
		return;
	t->base = NULL;
	t->dev = NULL;
	if (!resolved_path || !resolved_path[0])
		return;

	char* loaded = allocFileCapped(resolved_path, LONG_MAX, NULL);
	const char* slash = strrchr(resolved_path, '/');
	const char* base = slash ? slash + 1 : resolved_path;
	size_t stem_len = stem ? strlen(stem) : 0;
	size_t base_len = strlen(base);
	bool is_dev_override = stem_len > 0 && base_len > stem_len + 5 &&
						   strncmp(base, stem, stem_len) == 0 && base[stem_len] == '-' &&
						   strcmp(base + base_len - 4, ".cfg") == 0;
	if (is_dev_override) {
		char sibling[PATH_MAX];
		int dir_len = slash ? (int)(slash - resolved_path + 1) : 0;
		int n = snprintf(sibling, sizeof(sibling), "%.*s%s.cfg", dir_len, resolved_path, stem);
		if (n > 0 && (size_t)n < sizeof(sibling))
			t->base = allocFileCapped(sibling, LONG_MAX, NULL);
		t->dev = loaded;
	} else {
		t->base = loaded;
	}
}

void MinarchCfgTier_extractPreset(MinarchCfgTier* t, const char* game_id) {
	if (!t || !game_id || !game_id[0])
		return;
	if (t->base) {
		char* extracted = GamePreset_extract(t->base, game_id);
		free(t->base);
		t->base = extracted;
	}
	if (t->dev) {
		char* extracted = GamePreset_extract(t->dev, game_id);
		free(t->dev);
		t->dev = extracted;
	}
}

void MinarchCfgTier_free(MinarchCfgTier* t) {
	if (!t)
		return;
	free(t->base);
	free(t->dev);
	t->base = NULL;
	t->dev = NULL;
}
