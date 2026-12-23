#include "emu_overlay_cfg.h"
#include "emu_overlay_cfg_internal.h"

#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cjson/cJSON.h"
#include "file_util.h"

static const char* json_get_string(const cJSON* obj, const char* key) {
	const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
	if (cJSON_IsString(item) && item->valuestring)
		return item->valuestring;
	return NULL;
}

static int json_get_int(const cJSON* obj, const char* key, int fallback) {
	const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
	if (cJSON_IsNumber(item))
		return item->valueint;
	return fallback;
}

static bool json_get_bool(const cJSON* obj, const char* key, bool fallback) {
	const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
	if (cJSON_IsBool(item))
		return cJSON_IsTrue(item) ? true : false;
	return fallback;
}

static void parse_item(const cJSON* json_item, EmuOvlItem* item) {
	memset(item, 0, sizeof(*item));

	const char* s;

	s = json_get_string(json_item, "key");
	safe_strcpy(item->key, sizeof(item->key), s);

	s = json_get_string(json_item, "label");
	safe_strcpy(item->label, sizeof(item->label), s);

	s = json_get_string(json_item, "description");
	safe_strcpy(item->description, sizeof(item->description), s);

	// type
	const char* type_str = json_get_string(json_item, "type");
	if (type_str) {
		if (strcmp(type_str, "bool") == 0)
			item->type = EMU_OVL_TYPE_BOOL;
		else if (strcmp(type_str, "cycle") == 0)
			item->type = EMU_OVL_TYPE_CYCLE;
		else if (strcmp(type_str, "int") == 0)
			item->type = EMU_OVL_TYPE_INT;
		else if (strcmp(type_str, "enum") == 0)
			item->type = EMU_OVL_TYPE_ENUM;
		else
			item->type = EMU_OVL_TYPE_BOOL;
	}

	// values/labels arrays, sized to the actual schema content. For cycle
	// items values[] holds numbers; for enum items values[] holds strings —
	// svalues owns them and the internal int value is simply the index into
	// that array. labels[] is positional either way, backfilled with the value
	// string (enum) or "" (cycle) where the schema gave no label.
	item->value_count = 0;
	const cJSON* values_arr = cJSON_GetObjectItemCaseSensitive(json_item, "values");
	const cJSON* labels_arr = cJSON_GetObjectItemCaseSensitive(json_item, "labels");
	int count = cJSON_IsArray(values_arr) ? cJSON_GetArraySize(values_arr) : 0;
	if (count > 0 && item_reserve_values(item, count)) {
		for (int i = 0; i < count; i++) {
			const cJSON* v = cJSON_GetArrayItem(values_arr, i);
			const cJSON* l = cJSON_IsArray(labels_arr) ? cJSON_GetArrayItem(labels_arr, i) : NULL;
			const char* lstr = (cJSON_IsString(l) && l->valuestring) ? l->valuestring : NULL;
			int n = item->value_count;
			if (item->type == EMU_OVL_TYPE_ENUM) {
				const char* vstr = (cJSON_IsString(v) && v->valuestring) ? v->valuestring : "";
				item->svalues[n] = strdup(vstr);
				item->labels[n] = strdup(lstr && *lstr ? lstr : vstr);
				item->values[n] = n;
				if (!item->svalues[n] || !item->labels[n]) {
					free(item->svalues[n]);
					free(item->labels[n]);
					break;
				}
			} else {
				item->svalues[n] = NULL;
				item->labels[n] = strdup(lstr ? lstr : "");
				item->values[n] = cJSON_IsNumber(v) ? v->valueint : 0;
				if (!item->labels[n])
					break;
			}
			item->value_count++;
		}
	}

	// int range
	item->int_min = json_get_int(json_item, "min", 0);
	item->int_max = json_get_int(json_item, "max", 100);
	item->int_step = json_get_int(json_item, "step", 1);
	if (item->int_step < 1)
		item->int_step = 1;

	// float_scale: if >0, INI stores float value; multiply by scale for internal int
	item->float_scale = json_get_int(json_item, "float_scale", 0);

	// default — JSON bools need special handling
	if (item->type == EMU_OVL_TYPE_BOOL) {
		item->default_value = json_get_bool(json_item, "default", false) ? 1 : 0;
	} else if (item->type == EMU_OVL_TYPE_ENUM) {
		// string default -> index in svalues; 0 when absent or unknown
		const char* d = json_get_string(json_item, "default");
		item->default_value = 0;
		if (d) {
			for (int i = 0; i < item->value_count; i++) {
				if (strcmp(item->svalues[i], d) == 0) {
					item->default_value = i;
					break;
				}
			}
		}
	} else {
		item->default_value = json_get_int(json_item, "default", 0);
	}
	item->current_value = item->default_value;
	item->staged_value = item->default_value;
	item->dirty = false;
}

static void parse_section(const cJSON* json_sec, EmuOvlSection* sec) {
	memset(sec, 0, sizeof(*sec));

	const char* name = json_get_string(json_sec, "name");
	safe_strcpy(sec->name, sizeof(sec->name), name);

	const char* ini_sec = json_get_string(json_sec, "ini_section");
	safe_strcpy(sec->ini_section, sizeof(sec->ini_section), ini_sec);

	// Optional visibility condition. The memset above leaves all three fields
	// empty (= unconditional) when "visible_when" is missing or not an object.
	const cJSON* vis = cJSON_GetObjectItemCaseSensitive(json_sec, "visible_when");
	if (cJSON_IsObject(vis)) {
		safe_strcpy(sec->vis_ini_section, sizeof(sec->vis_ini_section),
					json_get_string(vis, "ini_section"));
		safe_strcpy(sec->vis_key, sizeof(sec->vis_key), json_get_string(vis, "key"));
		const cJSON* vval = cJSON_GetObjectItemCaseSensitive(vis, "value");
		if (cJSON_IsString(vval) && vval->valuestring) {
			safe_strcpy(sec->vis_value, sizeof(sec->vis_value), vval->valuestring);
		} else if (cJSON_IsBool(vval)) {
			safe_strcpy(sec->vis_value, sizeof(sec->vis_value),
						cJSON_IsTrue(vval) ? "true" : "false");
		} else if (cJSON_IsNumber(vval)) {
			char nbuf[32];
			snprintf(nbuf, sizeof(nbuf), "%d", vval->valueint);
			safe_strcpy(sec->vis_value, sizeof(sec->vis_value), nbuf);
		}
	}

	sec->item_count = 0;
	const cJSON* items_arr = cJSON_GetObjectItemCaseSensitive(json_sec, "items");
	if (!cJSON_IsArray(items_arr))
		return;

	int count = cJSON_GetArraySize(items_arr);
	if (count > EMU_OVL_MAX_ITEMS)
		count = EMU_OVL_MAX_ITEMS;

	for (int i = 0; i < count; i++) {
		const cJSON* json_item = cJSON_GetArrayItem(items_arr, i);
		if (!json_item)
			continue;
		if (json_get_bool(json_item, "hidden", false))
			continue;
		parse_item(json_item, &sec->items[sec->item_count]);
		sec->item_count++;
	}
}

int emu_ovl_cfg_load(EmuOvlConfig* cfg, const char* json_path) {
	if (!cfg || !json_path)
		return -1;

	memset(cfg, 0, sizeof(*cfg));

	char* json_str = allocFileCapped(json_path, LONG_MAX, NULL);
	if (!json_str) {
		printf("[emu_ovl_cfg] failed to read %s\n", json_path);
		return -1;
	}

	cJSON* root = cJSON_Parse(json_str);
	free(json_str);
	if (!root) {
		printf("[emu_ovl_cfg] failed to parse JSON from %s\n", json_path);
		return -1;
	}

	const char* s;

	s = json_get_string(root, "emulator");
	safe_strcpy(cfg->emulator, sizeof(cfg->emulator), s);

	s = json_get_string(root, "config_file");
	safe_strcpy(cfg->config_file, sizeof(cfg->config_file), s);

	s = json_get_string(root, "config_section");
	safe_strcpy(cfg->config_section, sizeof(cfg->config_section), s);

	s = json_get_string(root, "options_hint");
	safe_strcpy(cfg->options_hint, sizeof(cfg->options_hint), s);

	cfg->save_state = json_get_bool(root, "save_state", false);
	cfg->load_state = json_get_bool(root, "load_state", false);

	cfg->section_count = 0;
	const cJSON* sections_arr = cJSON_GetObjectItemCaseSensitive(root, "sections");
	if (cJSON_IsArray(sections_arr)) {
		int count = cJSON_GetArraySize(sections_arr);
		if (count > EMU_OVL_MAX_SECTIONS)
			count = EMU_OVL_MAX_SECTIONS;

		for (int i = 0; i < count; i++) {
			const cJSON* json_sec = cJSON_GetArrayItem(sections_arr, i);
			if (!json_sec)
				continue;
			parse_section(json_sec, &cfg->sections[cfg->section_count]);
			cfg->section_count++;
		}
	}

	cJSON_Delete(root);
	return 0;
}
