#include "emu_overlay_cfg.h"
#include "emu_overlay_cfg_internal.h"

#include <ctype.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "file_util.h"
#include "str_trim.h"

// Case-insensitive string comparison for bool parsing.
static bool str_eq_nocase(const char* a, const char* b) {
	if (!a || !b)
		return false;
	while (*a && *b) {
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
			return false;
		a++;
		b++;
	}
	return *a == *b;
}

void emu_ovl_cfg_free(EmuOvlConfig* cfg) {
	if (!cfg)
		return;
	for (int s = 0; s < cfg->section_count; s++) {
		EmuOvlSection* sec = &cfg->sections[s];
		for (int i = 0; i < sec->item_count; i++) {
			EmuOvlItem* item = &sec->items[i];
			for (int v = 0; v < item->value_count; v++) {
				free(item->labels[v]);
				free(item->svalues[v]);
			}
			free(item->values);
			free(item->labels);
			free(item->svalues);
		}
	}
	memset(cfg, 0, sizeof(*cfg));
}

// ---------------------------------------------------------------------------
// INI reading — "key = value" inside [section]
// ---------------------------------------------------------------------------

static int parse_ini_bool(const char* val) {
	if (str_eq_nocase(val, "true") || str_eq_nocase(val, "1") ||
		str_eq_nocase(val, "yes") || str_eq_nocase(val, "on"))
		return 1;
	return 0;
}

static int parse_ini_int(const char* val) {
	if (!val || !*val)
		return 0;
	return atoi(val);
}

static int parse_item_value(const EmuOvlItem* item, const char* val) {
	char unquoted[EMU_OVL_MAX_STR];
	if (val) {
		size_t len = strlen(val);
		if (len >= 2 && val[0] == '"' && val[len - 1] == '"' &&
			len - 2 < sizeof(unquoted)) {
			memcpy(unquoted, val + 1, len - 2);
			unquoted[len - 2] = '\0';
			val = unquoted;
		}
	}
	switch (item->type) {
	case EMU_OVL_TYPE_BOOL:
		return parse_ini_bool(val);
	case EMU_OVL_TYPE_CYCLE:
	case EMU_OVL_TYPE_INT:
		if (item->float_scale > 0)
			return (int)(atof(val) * item->float_scale + 0.5);
		return parse_ini_int(val);
	case EMU_OVL_TYPE_ENUM:
		for (int i = 0; i < item->value_count; i++) {
			if (strcmp(item->svalues[i], val) == 0)
				return i;
		}
		return -1;
	default:
		return parse_ini_int(val);
	}
}

static bool str_is_number(const char* s) {
	if (!s || !*s)
		return false;
	char* end = NULL;
	strtod(s, &end);
	return end != NULL && end != s && *end == '\0';
}

static const char* get_ini_section(const EmuOvlConfig* cfg, const EmuOvlSection* sec) {
	if (sec->ini_section[0] != '\0')
		return sec->ini_section;
	return cfg->config_section;
}

const char* emu_ovl_cfg_section_name(const EmuOvlConfig* cfg, int sec_idx) {
	if (sec_idx < 0 || sec_idx >= cfg->section_count)
		return cfg->config_section;
	return get_ini_section(cfg, &cfg->sections[sec_idx]);
}

EmuOvlItem* emu_ovl_cfg_find_item(EmuOvlConfig* cfg, const char* ini_section, const char* key, int* out_sec, int* out_item) {
	if (!cfg || !ini_section || !key)
		return NULL;
	for (int s = 0; s < cfg->section_count; s++) {
		if (strcmp(emu_ovl_cfg_section_name(cfg, s), ini_section) != 0)
			continue;
		for (int i = 0; i < cfg->sections[s].item_count; i++) {
			if (strcmp(cfg->sections[s].items[i].key, key) == 0) {
				if (out_sec)
					*out_sec = s;
				if (out_item)
					*out_item = i;
				return &cfg->sections[s].items[i];
			}
		}
	}
	return NULL;
}

bool emu_ovl_cfg_parse_value(const EmuOvlItem* item, const char* str, int* out_value) {
	if (!item || !str || !*str)
		return false;
	if (item->type != EMU_OVL_TYPE_BOOL && item->type != EMU_OVL_TYPE_ENUM &&
		!str_is_number(str))
		return false;
	int val = parse_item_value(item, str);
	if (item->type == EMU_OVL_TYPE_ENUM && val < 0)
		return false;
	if (out_value)
		*out_value = val;
	return true;
}

bool emu_ovl_cfg_section_visible(EmuOvlConfig* cfg, int sec_idx) {
	if (!cfg || sec_idx < 0 || sec_idx >= cfg->section_count)
		return true;
	const EmuOvlSection* sec = &cfg->sections[sec_idx];
	if (sec->vis_key[0] == '\0')
		return true;
	const char* ini = sec->vis_ini_section[0] ? sec->vis_ini_section : cfg->config_section;
	EmuOvlItem* item = emu_ovl_cfg_find_item(cfg, ini, sec->vis_key, NULL, NULL);
	if (!item)
		return true;
	int want;
	if (!emu_ovl_cfg_parse_value(item, sec->vis_value, &want))
		return true;
	return item->staged_value == want;
}

int emu_ovl_cfg_read_ini(EmuOvlConfig* cfg, const char* ini_path) {
	if (!cfg || !ini_path)
		return -1;

	FILE* f = fopen(ini_path, "r");
	if (!f) {
		printf("[emu_ovl_cfg] failed to open INI %s for reading\n", ini_path);
		return -1;
	}

	char current_ini_section[EMU_OVL_MAX_STR] = "";
	char line[1024];

	while (fgets(line, sizeof(line), f)) {
		char* trimmed = strTrimSpace(line);

		if (trimmed[0] == '[') {
			char* end = strchr(trimmed, ']');
			if (end) {
				*end = '\0';
				safe_strcpy(current_ini_section, sizeof(current_ini_section), trimmed + 1);
			} else {
				current_ini_section[0] = '\0';
			}
			continue;
		}

		if (current_ini_section[0] == '\0')
			continue;

		if (trimmed[0] == '#' || trimmed[0] == ';' || trimmed[0] == '\0')
			continue;

		char* eq = strchr(trimmed, '=');
		if (!eq)
			continue;

		*eq = '\0';
		char* ini_key = strTrimSpace(trimmed);
		char* ini_val = strTrimSpace(eq + 1);

		for (int s = 0; s < cfg->section_count; s++) {
			EmuOvlSection* sec = &cfg->sections[s];
			const char* target_sec = get_ini_section(cfg, sec);
			if (strcmp(target_sec, current_ini_section) != 0)
				continue;

			for (int i = 0; i < sec->item_count; i++) {
				EmuOvlItem* item = &sec->items[i];
				if (strcmp(item->key, ini_key) != 0)
					continue;

				int val = parse_item_value(item, ini_val);
				if (item->type == EMU_OVL_TYPE_ENUM && val < 0)
					continue;

				item->current_value = val;
				item->staged_value = val;
				item->dirty = false;
			}
		}
	}

	fclose(f);
	return 0;
}

// ---------------------------------------------------------------------------
// INI writing — preserve entire file, only replace matching keys in [section]
// ---------------------------------------------------------------------------

void emu_ovl_cfg_format_value(const EmuOvlItem* item, int value, char* out, int out_size) {
	if (!out || out_size <= 0)
		return;
	out[0] = '\0';
	if (!item)
		return;
	switch (item->type) {
	case EMU_OVL_TYPE_BOOL:
		snprintf(out, (size_t)out_size, "%s", value ? "True" : "False");
		break;
	case EMU_OVL_TYPE_CYCLE:
	case EMU_OVL_TYPE_INT:
		if (item->float_scale > 0)
			snprintf(out, (size_t)out_size, "%f", (double)value / item->float_scale);
		else
			snprintf(out, (size_t)out_size, "%d", value);
		break;
	case EMU_OVL_TYPE_ENUM:
		if (item->value_count <= 0)
			break;
		if (value < 0)
			value = 0;
		else if (value >= item->value_count)
			value = item->value_count - 1;
		snprintf(out, (size_t)out_size, "%s", item->svalues[value]);
		break;
	}
}

int emu_ovl_cfg_enum_intern(EmuOvlItem* item, const char* value) {
	if (!item || item->type != EMU_OVL_TYPE_ENUM || !value)
		return -1;
	for (int i = 0; i < item->value_count; i++)
		if (strcmp(item->svalues[i], value) == 0)
			return i;
	if (!item_reserve_values(item, item->value_count + 1))
		return -1;
	int i = item->value_count;
	item->svalues[i] = strdup(value);
	item->labels[i] = strdup(value);
	item->values[i] = i;
	if (!item->svalues[i] || !item->labels[i]) {
		free(item->svalues[i]);
		free(item->labels[i]);
		return -1;
	}
	item->value_count++;
	return i;
}

const char* emu_ovl_cfg_value_str(const EmuOvlItem* item, int value, char* buf, int buf_size) {
	if (!buf || buf_size <= 0)
		return "";
	buf[0] = '\0';
	if (!item)
		return buf;
	if (item->type == EMU_OVL_TYPE_ENUM) {
		if (item->value_count <= 0)
			return buf;
		if (value < 0)
			value = 0;
		else if (value >= item->value_count)
			value = item->value_count - 1;
		return item->svalues[value];
	}
	emu_ovl_cfg_format_value(item, value, buf, buf_size);
	return buf;
}

static void write_item_value(FILE* out, const EmuOvlItem* item) {
	char buf[64];
	fprintf(out, "%s = %s\n", item->key, emu_ovl_cfg_value_str(item, item->staged_value, buf, sizeof(buf)));
}

typedef struct {
	EmuOvlItem* item;
	const char* ini_section;
	bool written;
} DirtyEntry;

int emu_ovl_cfg_write_ini(EmuOvlConfig* cfg, const char* ini_path) {
	if (!cfg || !ini_path)
		return -1;

	char* original = allocFileCapped(ini_path, LONG_MAX, NULL);
	if (!original) {
		printf("[emu_ovl_cfg] failed to read INI %s for writing\n", ini_path);
		return -1;
	}

	DirtyEntry dirty[EMU_OVL_MAX_SECTIONS * EMU_OVL_MAX_ITEMS];
	int dirty_count = 0;
	for (int s = 0; s < cfg->section_count; s++) {
		EmuOvlSection* sec = &cfg->sections[s];
		const char* target = get_ini_section(cfg, sec);
		for (int i = 0; i < sec->item_count; i++) {
			if (sec->items[i].dirty) {
				dirty[dirty_count].item = &sec->items[i];
				dirty[dirty_count].ini_section = target;
				dirty[dirty_count].written = false;
				dirty_count++;
			}
		}
	}

	if (dirty_count == 0) {
		free(original);
		return 0;
	}

	size_t tmp_len = strlen(ini_path) + 5;
	char* tmp_path = malloc(tmp_len);
	FILE* out = NULL;
	if (tmp_path) {
		snprintf(tmp_path, tmp_len, "%s.tmp", ini_path);
		out = fopen(tmp_path, "w");
	}
	if (!out) {
		printf("[emu_ovl_cfg] failed to open INI %s for writing\n", ini_path);
		free(tmp_path);
		free(original);
		return -1;
	}

	char current_ini_section[EMU_OVL_MAX_STR] = "";
	char* cursor = original;
	bool out_ends_with_nl = true;

	while (cursor && *cursor) {
		char* eol = strchr(cursor, '\n');
		size_t line_len = eol ? (size_t)(eol - cursor + 1) : strlen(cursor);
		out_ends_with_nl = (eol != NULL);

		char line_buf[1024];
		size_t copy_len = line_len;
		if (copy_len >= sizeof(line_buf))
			copy_len = sizeof(line_buf) - 1;
		memcpy(line_buf, cursor, copy_len);
		line_buf[copy_len] = '\0';

		char* trimmed = strTrimSpace(line_buf);

		if (trimmed[0] == '[') {
			if (current_ini_section[0] != '\0') {
				for (int d = 0; d < dirty_count; d++) {
					if (!dirty[d].written && strcmp(dirty[d].ini_section, current_ini_section) == 0) {
						write_item_value(out, dirty[d].item);
						dirty[d].written = true;
					}
				}
			}

			char* end = strchr(trimmed, ']');
			if (end) {
				*end = '\0';
				safe_strcpy(current_ini_section, sizeof(current_ini_section), trimmed + 1);
			} else {
				current_ini_section[0] = '\0';
			}
			fwrite(cursor, 1, line_len, out);
			cursor += line_len;
			continue;
		}

		bool section_has_dirty = false;
		for (int d = 0; d < dirty_count; d++) {
			if (!dirty[d].written && strcmp(dirty[d].ini_section, current_ini_section) == 0) {
				section_has_dirty = true;
				break;
			}
		}

		if (!section_has_dirty) {
			fwrite(cursor, 1, line_len, out);
			cursor += line_len;
			continue;
		}

		char parse_buf[1024];
		memcpy(parse_buf, cursor, copy_len);
		parse_buf[copy_len] = '\0';
		char* parse_trimmed = strTrimSpace(parse_buf);

		if (parse_trimmed[0] == '#' || parse_trimmed[0] == ';' || parse_trimmed[0] == '\0') {
			fwrite(cursor, 1, line_len, out);
			cursor += line_len;
			continue;
		}

		char* eq = strchr(parse_trimmed, '=');
		if (!eq) {
			fwrite(cursor, 1, line_len, out);
			cursor += line_len;
			continue;
		}

		*eq = '\0';
		char* ini_key = strTrimSpace(parse_trimmed);

		int matched_idx = -1;
		for (int d = 0; d < dirty_count; d++) {
			if (!dirty[d].written &&
				strcmp(dirty[d].ini_section, current_ini_section) == 0 &&
				strcmp(dirty[d].item->key, ini_key) == 0) {
				matched_idx = d;
				break;
			}
		}

		if (matched_idx >= 0) {
			write_item_value(out, dirty[matched_idx].item);
			dirty[matched_idx].written = true;
			out_ends_with_nl = true;
		} else {
			fwrite(cursor, 1, line_len, out);
		}

		cursor += line_len;
	}

	if (current_ini_section[0] != '\0') {
		for (int d = 0; d < dirty_count; d++) {
			if (!dirty[d].written && strcmp(dirty[d].ini_section, current_ini_section) == 0) {
				if (!out_ends_with_nl) {
					fputc('\n', out);
					out_ends_with_nl = true;
				}
				write_item_value(out, dirty[d].item);
				dirty[d].written = true;
			}
		}
	}

	for (int d = 0; d < dirty_count; d++) {
		if (dirty[d].written)
			continue;
		if (!out_ends_with_nl) {
			fputc('\n', out);
			out_ends_with_nl = true;
		}
		const char* target = dirty[d].ini_section;
		fprintf(out, "[%s]\n", target);
		for (int d2 = d; d2 < dirty_count; d2++) {
			if (!dirty[d2].written && strcmp(dirty[d2].ini_section, target) == 0) {
				write_item_value(out, dirty[d2].item);
				dirty[d2].written = true;
			}
		}
	}

	free(original);
	int ok = !ferror(out) && fflush(out) == 0 && fsync(fileno(out)) == 0;
	if (fclose(out) != 0)
		ok = 0;
	if (!ok || rename(tmp_path, ini_path) != 0) {
		printf("[emu_ovl_cfg] failed to write INI %s, original kept\n", ini_path);
		remove(tmp_path);
		free(tmp_path);
		return -1;
	}
	free(tmp_path);
	return 0;
}

// ---------------------------------------------------------------------------
// Staged value helpers
// ---------------------------------------------------------------------------

void emu_ovl_cfg_reset_section_to_defaults(EmuOvlSection* sec) {
	if (!sec)
		return;
	for (int i = 0; i < sec->item_count; i++) {
		sec->items[i].staged_value = sec->items[i].default_value;
		sec->items[i].dirty = (sec->items[i].staged_value != sec->items[i].current_value);
	}
}

bool emu_ovl_cfg_has_changes(EmuOvlConfig* cfg) {
	if (!cfg)
		return false;
	for (int s = 0; s < cfg->section_count; s++) {
		EmuOvlSection* sec = &cfg->sections[s];
		for (int i = 0; i < sec->item_count; i++) {
			if (sec->items[i].dirty)
				return true;
		}
	}
	return false;
}
