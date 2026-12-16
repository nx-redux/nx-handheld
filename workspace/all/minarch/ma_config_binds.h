#pragma once

typedef struct ButtonMapping {
	char* name;
	int retro;
	int local; // TODO: dislike this name...
	int mod;
	int default_;
	int ignore;
} ButtonMapping;

// Reads `bind <name> = <LOCAL>[:<RETRO>]` lines from cfg into map, whose first
// count entries are already filled (plain C, host-tested by
// tests/test_config_binds.c). A name already in map is updated in place, so a
// later cfg (default-<device>.cfg) overlays an earlier one (default.cfg); a new
// name is appended only while count < max. Names for which is_shortcut returns
// nonzero are skipped. labels is a NULL-name-terminated table of button names.
// Returns the new count; the caller terminates map.
int Config_parseBinds(const char* cfg, int count, int max, ButtonMapping* map, const ButtonMapping* labels,
					  int (*is_shortcut)(const char* name));
