#include "ma_config_binds.h"
#include <stdlib.h>
#include <string.h>

int Config_parseBinds(const char* cfg, int count, int max, ButtonMapping* map, const ButtonMapping* labels,
					  int (*is_shortcut)(const char* name)) {
	if (!cfg)
		return count;

	const char* tmp = cfg;
	char* tmp2;
	const char* key;

	char button_name[128];
	char button_id[128];
	// No count < max gate here: a full map must still take in-place updates
	// from an overlay cfg; the limit applies only when appending below.
	while ((tmp = strstr(tmp, "bind "))) {
		tmp += 5; // tmp now points to the button name (plus the rest of the line)
		key = tmp;
		tmp = strstr(tmp, " = ");
		if (!tmp)
			break;

		int len = (int)(tmp - key);
		if (len <= 0 || len >= (int)sizeof(button_name)) {
			tmp += 3;
			continue; // malformed or oversized bind name
		}
		strncpy(button_name, key, len);
		button_name[len] = '\0';

		tmp += 3;
		if (is_shortcut && is_shortcut(button_name))
			continue; // a shortcut, not a core button (Config_readShortcuts)
		strncpy(button_id, tmp, sizeof(button_id) - 1);
		button_id[sizeof(button_id) - 1] = '\0';
		tmp2 = strchr(button_id, '\n');
		if (!tmp2)
			tmp2 = strchr(button_id, '\r');
		if (tmp2)
			*tmp2 = '\0';

		int retro_id = -1;
		int local_id = -1;

		tmp2 = strrchr(button_id, ':');
		if (tmp2) {
			for (int j = 0; labels[j].name; j++) {
				if (!strcmp(tmp2 + 1, labels[j].name)) {
					retro_id = labels[j].retro;
					break;
				}
			}
			*tmp2 = '\0';
		}
		for (int j = 0; labels[j].name; j++) {
			if (!strcmp(button_id, labels[j].name)) {
				local_id = labels[j].local;
				if (retro_id == -1)
					retro_id = labels[j].retro;
				break;
			}
		}

		tmp += strlen(button_id); // prepare to continue search

		// Update in place if an earlier cfg already registered this button name
		int existing = -1;
		for (int k = 0; k < count; k++) {
			if (map[k].name && !strcmp(map[k].name, button_name)) {
				existing = k;
				break;
			}
		}
		if (existing >= 0) {
			map[existing].local = local_id;
			if (retro_id != -1)
				map[existing].retro = retro_id;
		} else if (count < max) {
			tmp2 = calloc(strlen(button_name) + 1, sizeof(char));
			strcpy(tmp2, button_name);
			ButtonMapping* button = &map[count++];
			button->name = tmp2;
			button->retro = retro_id;
			button->local = local_id;
		}
	}
	return count;
}
