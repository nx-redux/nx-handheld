#include "opts_minarch.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ma_game_preset.h"
#include "utils.h"

// Longest line we can parse; anything longer passes through writes verbatim
// (a schema "key = value" line never gets near this).
#define LINE_MAX_LEN 1024

// Linear scan of ALL sections by item->key: minarch cfg files carry no INI
// sections, so emu_ovl_cfg_find_item (which matches on resolved section
// names) is the wrong tool here.
static EmuOvlItem* find_schema_item(EmuOvlConfig* cfg, const char* key, int* out_s, int* out_i) {
	for (int s = 0; s < cfg->section_count; s++) {
		for (int i = 0; i < cfg->sections[s].item_count; i++) {
			if (strcmp(cfg->sections[s].items[i].key, key) == 0) {
				if (out_s)
					*out_s = s;
				if (out_i)
					*out_i = i;
				return &cfg->sections[s].items[i];
			}
		}
	}
	return NULL;
}

// Split a mutable line copy into key/value on the exact " = " separator
// (Config_getValue's contract in minarch's ma_config.c: key anchored at line start,
// optionally behind a '-' lock marker, immediately followed by " = ").
// Leading whitespace is deliberately NOT skipped — minarch would not match
// such a line either. Like Config_getValue, only the line ending ("\n",
// "\r\n") is cut from the value; other trailing whitespace is part of it.
// Returns false for non-matching lines ("bind Up = UP" parses fine but fails
// the schema-key lookup downstream).
static bool parse_cfg_line(char* line, char** key, char** val, bool* locked) {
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
	*key = p;
	*val = sep + 3;
	*locked = lock;
	return true;
}

// Copy the line at *cursor into buf (NUL-terminated, truncated when huge) and
// return its raw length including the '\n' when present. Advancing is the
// caller's job so it can also copy the raw bytes.
static size_t peek_line(const char* cursor, char* buf, size_t buf_size) {
	const char* eol = strchr(cursor, '\n');
	size_t raw_len = eol ? (size_t)(eol - cursor + 1) : strlen(cursor);
	size_t copy_len = raw_len;
	if (copy_len >= buf_size)
		copy_len = buf_size - 1;
	memcpy(buf, cursor, copy_len);
	buf[copy_len] = '\0';
	return raw_len;
}

// A key can occur more than once in one cfg (hand edits, old tools).
// minarch's Config_getValue reads the FIRST line for a key in each layer (its
// lock marker included) and ignores the rest, so both passes below do too.

// One pass over one layer's content marking locked schema keys. Indices are
// pre-prune: only prune_locked below consumes this map.
static void apply_locks(EmuOvlConfig* cfg, const char* content,
						bool locked[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS]) {
	if (!content)
		return;
	bool seen[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS];
	memset(seen, 0, sizeof(seen));
	const char* cursor = content;
	char buf[LINE_MAX_LEN];
	while (*cursor) {
		size_t raw_len = peek_line(cursor, buf, sizeof(buf));
		char *key, *val;
		bool lock;
		if (parse_cfg_line(buf, &key, &val, &lock)) {
			int s, i;
			if (find_schema_item(cfg, key, &s, &i) && !seen[s][i]) {
				seen[s][i] = true;
				if (lock)
					locked[s][i] = true;
			}
		}
		cursor += raw_len;
	}
}

// Apply locks for a (base, device-override) cfg pair: keys absent from
// dev_content inherit base_content's lock, while a key explicitly set without
// '-' in dev_content clears base_content's lock for this tier (e.g. VB.pak's
// default-brickpro.cfg unlocking -vb_right_analog_to_digital).
static void apply_tier_locks(EmuOvlConfig* cfg, const char* base_content, const char* dev_content,
							 bool locked[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS]) {
	if (!dev_content) {
		apply_locks(cfg, base_content, locked);
		return;
	}
	if (!base_content) {
		apply_locks(cfg, dev_content, locked);
		return;
	}
	bool tier_locked[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	apply_locks(cfg, base_content, tier_locked);

	bool seen[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	const char* cursor = dev_content;
	char buf[LINE_MAX_LEN];
	while (*cursor) {
		size_t raw_len = peek_line(cursor, buf, sizeof(buf));
		char *key, *val;
		bool lock;
		if (parse_cfg_line(buf, &key, &val, &lock)) {
			int s, i;
			if (find_schema_item(cfg, key, &s, &i) && !seen[s][i]) {
				seen[s][i] = true;
				tier_locked[s][i] = lock;
			}
		}
		cursor += raw_len;
	}
	for (int s = 0; s < cfg->section_count; s++)
		for (int i = 0; i < cfg->sections[s].item_count; i++)
			if (tier_locked[s][i])
				locked[s][i] = true;
}

// When options.sh passes .../default-<device>.cfg or .../system-<device>.cfg,
// load the sibling .../default.cfg or .../system.cfg underneath it so device
// files act as overlays rather than wholesale replacements (matching Config_load).
static char* load_base_sibling_cfg(const char* cfg_path, const char* stem) {
	if (!cfg_path)
		return NULL;
	const char* slash = strrchr(cfg_path, '/');
	const char* base = slash ? slash + 1 : cfg_path;
	size_t stem_len = strlen(stem);
	size_t base_len = strlen(base);
	if (base_len <= stem_len + 5 || strncmp(base, stem, stem_len) != 0 || base[stem_len] != '-' ||
		strcmp(base + base_len - 4, ".cfg") != 0)
		return NULL;
	char sibling[1024];
	int dir_len = slash ? (int)(slash - cfg_path + 1) : 0;
	int n = snprintf(sibling, sizeof(sibling), "%.*s%s.cfg", dir_len, cfg_path, stem);
	if (n < 0 || n >= (int)sizeof(sibling))
		return NULL;
	return allocFile(sibling);
}

// One pass over one layer's content filling vals[s][i] for every parseable,
// non-locked schema-key line. Unknown enum values are interned here — the
// ONLY place that interns — so a hand-edited or newer-core value displays
// and round-trips instead of collapsing to the default.
static void apply_values(EmuOvlConfig* cfg, const char* content,
						 int vals[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS]) {
	if (!content)
		return;
	bool seen[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS];
	memset(seen, 0, sizeof(seen));
	const char* cursor = content;
	char buf[LINE_MAX_LEN];
	while (*cursor) {
		size_t raw_len = peek_line(cursor, buf, sizeof(buf));
		cursor += raw_len;
		char *key, *val;
		bool lock;
		if (!parse_cfg_line(buf, &key, &val, &lock))
			continue;
		int s, i;
		EmuOvlItem* item = find_schema_item(cfg, key, &s, &i);
		if (!item || seen[s][i])
			continue; // a later duplicate: minarch never reads it
		seen[s][i] = true;
		if (lock)
			continue;
		int value;
		if (emu_ovl_cfg_parse_value(item, val, &value)) {
			vals[s][i] = value;
			continue;
		}
		value = emu_ovl_cfg_enum_intern(item, val);
		if (value >= 0)
			vals[s][i] = value;
	}
}

static void free_item_svalues(EmuOvlItem* item) {
	for (int v = 0; v < item->value_count; v++) {
		free(item->labels[v]);
		free(item->svalues[v]);
	}
	free(item->values);
	free(item->labels);
	free(item->svalues);
	item->values = NULL;
	item->labels = NULL;
	item->svalues = NULL;
	item->value_count = 0;
	item->value_cap = 0;
}

// Drop locked items from the schema, then sections left empty. Runs BEFORE
// any value snapshot so every [s][i] taken afterwards refers to the pruned
// layout. Vacated tail slots are zeroed so their stale svalues pointers can
// never be double-freed by emu_ovl_cfg_free.
static void prune_locked(EmuOvlConfig* cfg,
						 bool locked[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS]) {
	for (int s = 0; s < cfg->section_count; s++) {
		EmuOvlSection* sec = &cfg->sections[s];
		int w = 0;
		for (int r = 0; r < sec->item_count; r++) {
			if (locked[s][r]) {
				free_item_svalues(&sec->items[r]);
				continue;
			}
			if (w != r)
				sec->items[w] = sec->items[r];
			w++;
		}
		for (int k = w; k < sec->item_count; k++)
			memset(&sec->items[k], 0, sizeof(sec->items[k]));
		sec->item_count = w;
	}
	int w = 0;
	for (int r = 0; r < cfg->section_count; r++) {
		if (cfg->sections[r].item_count == 0)
			continue;
		if (w != r)
			cfg->sections[w] = cfg->sections[r];
		w++;
	}
	for (int k = w; k < cfg->section_count; k++)
		memset(&cfg->sections[k], 0, sizeof(cfg->sections[k]));
	cfg->section_count = w;
}

// writeFileAtomic ("<path>.tmp" -> fsync -> rename), then sync so the rename
// is on the card too: a launch-time power cut leaves either the old file or
// the new one, never a torn half.
static int write_atomic(const char* path, const char* content) {
	if (!writeFileAtomic(path, content, strlen(content)))
		return -1;
	sync();
	return 0;
}

/*
 * The per-game content builder: walk base_content copying every line
 * verbatim, EXCEPT lines whose key is a schema item — the first occurrence
 * is replaced with "key = <formatted>", later duplicates are dropped — then
 * append, newline-guarded, every schema key that never occurred. Locked
 * lines pass through byte-for-byte (their keys were pruned, so they cannot
 * match a schema item anyway). use_staged switches between item->staged_value
 * and vals[][] so candidate (staged) and reference (console values) come out
 * of the SAME renderer and compare byte-for-byte when equivalent.
 * Returns a malloc'd buffer, NULL on OOM.
 */
static char* render_full(EmuOvlConfig* cfg, const char* base_content,
						 const int vals[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS],
						 bool use_staged) {
	char* out_buf = NULL;
	size_t out_len = 0;
	FILE* out = open_memstream(&out_buf, &out_len);
	if (!out)
		return NULL;

	bool emitted[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	bool ends_nl = true; // empty output counts as newline-terminated
	const char* cursor = base_content;
	char buf[LINE_MAX_LEN];
	while (*cursor) {
		size_t raw_len = peek_line(cursor, buf, sizeof(buf));
		char *key, *val;
		bool lock;
		int s, i;
		if (parse_cfg_line(buf, &key, &val, &lock) && !lock &&
			find_schema_item(cfg, key, &s, &i)) {
			if (!emitted[s][i]) {
				EmuOvlItem* item = &cfg->sections[s].items[i];
				char value[64];
				int v = use_staged ? item->staged_value : vals[s][i];
				fprintf(out, "%s = %s\n", item->key, emu_ovl_cfg_value_str(item, v, value, sizeof(value)));
				emitted[s][i] = true;
				ends_nl = true;
			}
			// later duplicate of a schema key: drop
		} else {
			fwrite(cursor, 1, raw_len, out);
			ends_nl = (cursor[raw_len - 1] == '\n');
		}
		cursor += raw_len;
	}
	for (int s = 0; s < cfg->section_count; s++) {
		for (int i = 0; i < cfg->sections[s].item_count; i++) {
			if (emitted[s][i])
				continue;
			if (!ends_nl) {
				fputc('\n', out);
				ends_nl = true;
			}
			EmuOvlItem* item = &cfg->sections[s].items[i];
			char value[64];
			int v = use_staged ? item->staged_value : vals[s][i];
			fprintf(out, "%s = %s\n", item->key, emu_ovl_cfg_value_str(item, v, value, sizeof(value)));
		}
	}
	if (fclose(out) != 0) {
		free(out_buf);
		return NULL;
	}
	return out_buf;
}

int opts_minarch_load(EmuOvlConfig* cfg, OptsMinarchState* st, OptsOverrideState* ost,
					  const char* system_cfg_path, const char* default_cfg_path,
					  const char* config_dir, const char* alt_name) {
	return opts_minarch_load_with_preset(cfg, st, ost, system_cfg_path, default_cfg_path,
										 NULL, NULL, NULL, config_dir, alt_name);
}

int opts_minarch_load_with_preset(EmuOvlConfig* cfg, OptsMinarchState* st, OptsOverrideState* ost,
								  const char* system_cfg_path, const char* default_cfg_path,
								  const char* preset_cfg_path, const char* rom_path, const char* core_tag,
								  const char* config_dir, const char* alt_name) {
	if (!cfg || !st || !ost || !config_dir)
		return -1;
	memset(st, 0, sizeof(*st));
	memset(ost, 0, sizeof(*ost));

	// Empty-string DEVICE counts as unset, matching minarch (config.device_tag
	// is only ever set to a non-empty tag).
	const char* dev = getenv("DEVICE");
	if (dev && !*dev)
		dev = NULL;
	int n = snprintf(st->console_path, sizeof(st->console_path), "%s/minarch%s%s.cfg",
					 config_dir, dev ? "-" : "", dev ? dev : "");
	if (n < 0 || n >= (int)sizeof(st->console_path))
		return -1;
	st->per_game = (alt_name != NULL);
	if (st->per_game) {
		n = snprintf(st->game_path, sizeof(st->game_path), "%s/%s%s%s.cfg",
					 config_dir, alt_name, dev ? "-" : "", dev ? dev : "");
		if (n < 0 || n >= (int)sizeof(st->game_path))
			return -1;
	}

	// System/default paths arrive pre-resolved from the shell; NULL or a
	// missing file is simply an empty layer. When a device-suffixed file is
	// passed (e.g. default-brickpro.cfg), load sibling default.cfg underneath
	// so device files overlay rather than replace pak defaults.
	char* base_system_content = load_base_sibling_cfg(system_cfg_path, "system");
	char* system_content = system_cfg_path ? allocFile((char*)system_cfg_path) : NULL;
	char* base_default_content = load_base_sibling_cfg(default_cfg_path, "default");
	char* default_content = default_cfg_path ? allocFile((char*)default_cfg_path) : NULL;
	char* base_preset_content = NULL;
	char* preset_content = NULL;
	if (st->per_game && preset_cfg_path && rom_path && core_tag) {
		char game_id[32];
		if (GamePreset_detectId(rom_path, core_tag, game_id, sizeof(game_id))) {
			char* base_raw = load_base_sibling_cfg(preset_cfg_path, "presets");
			char* dev_raw = allocFile((char*)preset_cfg_path);
			if (base_raw) {
				base_preset_content = GamePreset_extract(base_raw, game_id);
				free(base_raw);
			}
			if (dev_raw) {
				preset_content = GamePreset_extract(dev_raw, game_id);
				free(dev_raw);
			}
		}
	}
	st->console_content = allocFile((char*)st->console_path);
	st->game_content = st->per_game ? allocFile((char*)st->game_path) : NULL;
	st->game_existed = (st->game_content != NULL);

	// Lock pass over all layers FIRST, then prune, so every value
	// snapshot below uses stable post-prune indices. A pruned key's lines
	// simply stop matching schema items and pass through writes untouched.
	bool locked[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	apply_tier_locks(cfg, base_system_content, system_content, locked);
	apply_tier_locks(cfg, base_default_content, default_content, locked);
	apply_locks(cfg, st->console_content, locked);
	apply_tier_locks(cfg, base_preset_content, preset_content, locked);
	apply_locks(cfg, st->game_content, locked);
	prune_locked(cfg, locked);

	// base = schema defaults + system + pak default; console layers on top of
	// base, followed by shipped per-game presets (matching minarch's
	// default -> console -> preset precedence). The user's per-game file, when
	// present, layers on top of base + preset and always wins.
	int base[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS];
	for (int s = 0; s < cfg->section_count; s++)
		for (int i = 0; i < cfg->sections[s].item_count; i++)
			base[s][i] = cfg->sections[s].items[i].default_value;
	apply_values(cfg, base_system_content, base);
	apply_values(cfg, system_content, base);
	apply_values(cfg, base_default_content, base);
	apply_values(cfg, default_content, base);
	// "Reset to default" stages default_value: it has to be the pak's tuning, not the core's own default
	for (int s = 0; s < cfg->section_count; s++)
		for (int i = 0; i < cfg->sections[s].item_count; i++)
			cfg->sections[s].items[i].default_value = base[s][i];

	memcpy(st->console_value, base, sizeof(st->console_value));
	apply_values(cfg, st->console_content, st->console_value);
	apply_values(cfg, base_preset_content, st->console_value);
	apply_values(cfg, preset_content, st->console_value);

	int eff[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS];
	if (st->per_game && st->game_existed) {
		memcpy(eff, base, sizeof(eff));
		apply_values(cfg, base_preset_content, eff);
		apply_values(cfg, preset_content, eff);
		apply_values(cfg, st->game_content, eff);
	} else {
		memcpy(eff, st->console_value, sizeof(eff));
	}

	for (int s = 0; s < cfg->section_count; s++) {
		for (int i = 0; i < cfg->sections[s].item_count; i++) {
			EmuOvlItem* item = &cfg->sections[s].items[i];
			item->current_value = eff[s][i];
			item->staged_value = eff[s][i];
			item->dirty = false;
			// the shared UI's baseline is always the console+preset tier: the "* "
			// markers, count_overrides and reset-to-global all key off it
			ost->global_value[s][i] = st->console_value[s][i];
			ost->overridden[s][i] = st->per_game && eff[s][i] != st->console_value[s][i];
		}
	}

	free(base_system_content);
	free(system_content);
	free(base_default_content);
	free(default_content);
	free(base_preset_content);
	free(preset_content);
	return 0;
}

static bool is_blank(const char* s) {
	for (; *s; s++)
		if (!isspace((unsigned char)*s))
			return false;
	return true;
}

// Minimal-diff rewrite of the console file: keys whose staged value moved off
// the loaded effective value are rewritten (first occurrence replaced, later
// duplicates of a CHANGED key dropped — minarch reads the first match, a stale
// second line would win on the next plain-text edit); keys reset to default
// lose every line, so the pak's default.cfg decides again, including after a
// pak update. Everything else is byte-for-byte. Missing changed keys are
// appended, newline-guarded. A file left with nothing in it is removed, and an
// unchanged result is never written.
static int write_global(EmuOvlConfig* cfg, OptsMinarchState* st) {
	bool changed[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	bool dropped[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	for (int s = 0; s < cfg->section_count; s++) {
		for (int i = 0; i < cfg->sections[s].item_count; i++) {
			EmuOvlItem* item = &cfg->sections[s].items[i];
			if (st->cleared[s][i] && item->staged_value == item->default_value)
				dropped[s][i] = true;
			else if (item->staged_value != item->current_value)
				changed[s][i] = true;
		}
	}

	char* out_buf = NULL;
	size_t out_len = 0;
	FILE* out = open_memstream(&out_buf, &out_len);
	if (!out)
		return -1;

	bool emitted[EMU_OVL_MAX_SECTIONS][EMU_OVL_MAX_ITEMS] = {{false}};
	bool ends_nl = true;
	const char* original = st->console_content ? st->console_content : "";
	const char* cursor = original;
	char buf[LINE_MAX_LEN];
	while (*cursor) {
		size_t raw_len = peek_line(cursor, buf, sizeof(buf));
		char *key, *val;
		bool lock;
		int s, i;
		if (parse_cfg_line(buf, &key, &val, &lock) && !lock &&
			find_schema_item(cfg, key, &s, &i) && (changed[s][i] || dropped[s][i])) {
			if (changed[s][i] && !emitted[s][i]) {
				EmuOvlItem* item = &cfg->sections[s].items[i];
				char value[64];
				fprintf(out, "%s = %s\n", item->key, emu_ovl_cfg_value_str(item, item->staged_value, value, sizeof(value)));
				emitted[s][i] = true;
				ends_nl = true;
			}
		} else {
			fwrite(cursor, 1, raw_len, out);
			ends_nl = (cursor[raw_len - 1] == '\n');
		}
		cursor += raw_len;
	}
	for (int s = 0; s < cfg->section_count; s++) {
		for (int i = 0; i < cfg->sections[s].item_count; i++) {
			if (!changed[s][i] || emitted[s][i])
				continue;
			if (!ends_nl) {
				fputc('\n', out);
				ends_nl = true;
			}
			EmuOvlItem* item = &cfg->sections[s].items[i];
			char value[64];
			fprintf(out, "%s = %s\n", item->key, emu_ovl_cfg_value_str(item, item->staged_value, value, sizeof(value)));
		}
	}
	if (fclose(out) != 0) {
		free(out_buf);
		return -1;
	}
	int ret = 0;
	if (strcmp(out_buf, original) != 0) {
		if (!is_blank(out_buf))
			ret = write_atomic(st->console_path, out_buf);
		else if (unlink(st->console_path) == 0)
			sync();
	}
	free(out_buf);
	return ret;
}

// Full-snapshot per-game file, or none: when the candidate is byte-identical
// to what the console tier would produce anyway, the file is pure redundancy
// and gets unlinked, so the game falls back to tracking the console config
// again (minarch treats file EXISTENCE as "has per-game overrides").
static int write_pergame(EmuOvlConfig* cfg, OptsMinarchState* st) {
	const char* seed = st->game_content		 ? st->game_content
					   : st->console_content ? st->console_content
											 : "";
	char* candidate = render_full(cfg, seed, NULL, true);
	if (!candidate)
		return -1;
	char* reference = render_full(cfg, st->console_content ? st->console_content : "",
								  (const int (*)[EMU_OVL_MAX_ITEMS])st->console_value, false);
	if (!reference) {
		free(candidate);
		return -1;
	}
	int ret = 0;
	if (strcmp(candidate, reference) == 0) {
		if (st->game_existed) {
			unlink(st->game_path); // ENOENT is fine: absent is the goal state
			sync();
		}
	} else {
		ret = write_atomic(st->game_path, candidate);
	}
	free(candidate);
	free(reference);
	return ret;
}

void opts_minarch_reset_section(EmuOvlConfig* cfg, OptsMinarchState* st, int s) {
	if (!cfg || !st || s < 0 || s >= cfg->section_count)
		return;
	for (int i = 0; i < cfg->sections[s].item_count; i++) {
		cfg->sections[s].items[i].staged_value = cfg->sections[s].items[i].default_value;
		st->cleared[s][i] = true;
	}
}

int opts_minarch_save(EmuOvlConfig* cfg, OptsMinarchState* st, const OptsOverrideState* ost) {
	(void)ost; // baseline already lives in st->console_value; kept for symmetry
	if (!cfg || !st)
		return -1;
	return st->per_game ? write_pergame(cfg, st) : write_global(cfg, st);
}

void opts_minarch_free(OptsMinarchState* st) {
	if (!st)
		return;
	free(st->console_content);
	st->console_content = NULL;
	free(st->game_content);
	st->game_content = NULL;
}
