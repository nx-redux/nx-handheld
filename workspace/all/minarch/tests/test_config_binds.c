// Host test for ma_config_binds.c: Config_parseBinds layering default.cfg and
// default-<device>.cfg bind lines into one map.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ma_config_binds.h"

static int fails = 0;
#define CHECK(cond, msg)               \
	do {                               \
		if (cond) {                    \
			printf("PASS: %s\n", msg); \
		} else {                       \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		}                              \
	} while (0)

// name, retro, local
static const ButtonMapping labels[] = {
	{"UP", 4, 0},
	{"DOWN", 5, 1},
	{"A", 8, 4},
	{"B", 0, 5},
	{"X", 9, 6},
	{"L2", 12, 10},
	{"MENU", -1, 14},
	{NULL, 0, 0},
};

static int is_shortcut(const char* name) {
	return !strcmp(name, "Save State");
}

static int find(const ButtonMapping* map, int count, const char* name) {
	for (int i = 0; i < count; i++)
		if (!strcmp(map[i].name, name))
			return i;
	return -1;
}

static void clear(ButtonMapping* map, int count) {
	for (int i = 0; i < count; i++)
		free(map[i].name);
	memset(map, 0, sizeof(ButtonMapping) * (count + 1));
}

int main(void) {
	ButtonMapping map[5] = {{0}};
	int n, i;

	// base only
	n = Config_parseBinds("bind Up = UP\nbind Fire = A\n", 0, 4, map, labels, is_shortcut);
	CHECK(n == 2, "base: two binds");
	i = find(map, n, "Fire");
	CHECK(i == 1 && map[i].local == 4 && map[i].retro == 8, "base: Fire = A");

	// device overlay updates an existing name in place
	n = Config_parseBinds("bind Fire = B\n", n, 4, map, labels, is_shortcut);
	CHECK(n == 2, "overlay: no new entry for an existing name");
	i = find(map, n, "Fire");
	CHECK(i == 1 && map[i].local == 5 && map[i].retro == 0, "overlay: Fire rebound to B");

	// device overlay appends a new name while there is room
	n = Config_parseBinds("bind Jump = DOWN\n", n, 4, map, labels, is_shortcut);
	CHECK(n == 3 && find(map, n, "Jump") == 2, "overlay: new name appended");

	// NULL cfg (no device file) leaves the map alone
	CHECK(Config_parseBinds(NULL, n, 4, map, labels, is_shortcut) == 3, "NULL cfg: count unchanged");
	clear(map, n);

	// base fills every slot: the overlay must still update existing names
	n = Config_parseBinds("bind Up = UP\nbind Down = DOWN\nbind Fire = A\nbind R. Up = NONE:X\n", 0, 4, map, labels,
						  is_shortcut);
	CHECK(n == 4, "full base: four binds");
	n = Config_parseBinds("bind R. Up = NONE:L2\nbind Fire = B\nbind Extra = A\n", n, 4, map, labels, is_shortcut);
	CHECK(n == 4, "full base: overflow name not appended");
	i = find(map, n, "R. Up");
	CHECK(i == 3 && map[i].retro == 12 && map[i].local == -1, "full base: R. Up retro id overridden to L2");
	i = find(map, n, "Fire");
	CHECK(i == 2 && map[i].local == 5, "full base: Fire rebound to B");
	CHECK(find(map, n, "Extra") == -1, "full base: Extra dropped");
	clear(map, n);

	// a full base still stops appending its own extra lines
	n = Config_parseBinds("bind a = UP\nbind b = UP\nbind c = UP\nbind d = UP\nbind e = UP\n", 0, 4, map, labels,
						  is_shortcut);
	CHECK(n == 4 && find(map, n, "e") == -1, "base over max: fifth bind dropped");
	clear(map, n);

	// CRLF line endings
	n = Config_parseBinds("bind Up = UP\r\nbind Fire = A:B\r\n", 0, 4, map, labels, is_shortcut);
	CHECK(n == 2 && map[0].local == 0 && map[0].retro == 4, "CRLF: Up = UP");
	CHECK(map[1].local == 4 && map[1].retro == 0, "CRLF: Fire = A:B");
	clear(map, n);

	// shortcuts are not core buttons
	n = Config_parseBinds("bind Save State = MENU\nbind Up = UP\n", 0, 4, map, labels, is_shortcut);
	CHECK(n == 1 && find(map, n, "Save State") == -1, "shortcut bind skipped");
	clear(map, n);

	if (fails) {
		printf("%d FAILED\n", fails);
		return 1;
	}
	printf("ALL PASS\n");
	return 0;
}
