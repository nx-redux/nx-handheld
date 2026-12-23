// Tool pak -> its own icon.png. SDL-free, host-tested by common/tests/test_toolicon.c.

#include "toolicon.h"
#include "../common/image_probe.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// Looked up once per pak (a file open each) instead of every frame
#define TOOL_ICON_SLOTS 64
static struct {
	char pak[512];
	char file[512]; // "" = none
} slots[TOOL_ICON_SLOTS];
static int slot_count = 0;

static bool isPak(const char* path) {
	size_t len = strlen(path);
	return len > 4 && strcasecmp(path + len - 4, ".pak") == 0;
}

const char* ToolIcon_fileFor(const char* pak_path) {
	if (!pak_path || !isPak(pak_path) || strlen(pak_path) >= sizeof(slots[0].pak))
		return NULL;
	for (int i = 0; i < slot_count; i++)
		if (strcmp(slots[i].pak, pak_path) == 0)
			return slots[i].file[0] ? slots[i].file : NULL;
	if (slot_count == TOOL_ICON_SLOTS)
		slot_count = 0; // more paks than slots: start over (still once per pak per pass)
	int i = slot_count++;
	snprintf(slots[i].pak, sizeof(slots[i].pak), "%s", pak_path);
	int len = snprintf(slots[i].file, sizeof(slots[i].file), "%s/icon.png", pak_path);
	int w, h;
	if (len >= (int)sizeof(slots[i].file) || !ImageProbe_dimensions(slots[i].file, &w, &h) ||
		w > IMAGE_PROBE_MAX_SIDE || h > IMAGE_PROBE_MAX_SIDE)
		slots[i].file[0] = '\0';
	return slots[i].file[0] ? slots[i].file : NULL;
}

bool ToolIcon_isIcon(const char* path) {
	static const char end[] = ".pak/icon.png";
	size_t len = strlen(path), n = sizeof(end) - 1;
	return len > n && strcasecmp(path + len - n, end) == 0;
}

void ToolIcon_forget(void) {
	slot_count = 0;
}
