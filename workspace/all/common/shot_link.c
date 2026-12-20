#include "shot_link.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../libgametimedb/next_cmd.h"

#define SHOT_LINK_PATH_MAX 1024

bool ShotLink_sidecarPath(const char* img, char* out, size_t size) {
	if (!img || !out || size == 0)
		return false;
	const char* slash = strrchr(img, '/');
	int dir_len = slash ? (int)(slash - img + 1) : 0; // keeps the '/'
	const char* name = slash ? slash + 1 : img;
	int n = snprintf(out, size, "%.*s.%s.rom", dir_len, img, name);
	if (n < 0 || (size_t)n >= size) {
		out[0] = '\0';
		return false;
	}
	return true;
}

bool ShotLink_romFromCmdFile(const char* cmd_path, const char* roms_root, char* out, size_t size) {
	if (!cmd_path || !roms_root || !out || size == 0)
		return false;
	if (!NextCmd_readRomPath(cmd_path, out, size))
		return false;
	size_t root_len = strlen(roms_root);
	if (root_len == 0 || strncmp(out, roms_root, root_len) != 0 || out[root_len] != '/' || !out[root_len + 1]) {
		out[0] = '\0';
		return false;
	}
	return true;
}

bool ShotLink_write(const char* img, const char* rom) {
	char side[SHOT_LINK_PATH_MAX], tmp[SHOT_LINK_PATH_MAX + 8];
	if (!rom || !rom[0] || !ShotLink_sidecarPath(img, side, sizeof(side)))
		return false;
	int n = snprintf(tmp, sizeof(tmp), "%s.tmp", side);
	if (n < 0 || (size_t)n >= sizeof(tmp))
		return false;
	FILE* f = fopen(tmp, "w");
	if (!f)
		return false;
	bool ok = fputs(rom, f) >= 0 && fflush(f) == 0;
	if (fclose(f) != 0)
		ok = false;
	if (!ok || rename(tmp, side) != 0) {
		unlink(tmp);
		return false;
	}
	return true;
}

bool ShotLink_read(const char* img, char* out, size_t size) {
	char side[SHOT_LINK_PATH_MAX];
	if (!out || size == 0 || !ShotLink_sidecarPath(img, side, sizeof(side)))
		return false;
	out[0] = '\0';
	FILE* f = fopen(side, "r");
	if (!f)
		return false;
	char* got = fgets(out, (int)size, f);
	// more left after a full buffer: the path was cut, which names another file
	bool cut = got && strlen(out) == size - 1 && fgetc(f) != EOF;
	fclose(f);
	if (!got || cut) {
		out[0] = '\0';
		return false;
	}
	out[strcspn(out, "\r\n")] = '\0';
	return out[0] != '\0';
}

void ShotLink_rename(const char* old_img, const char* new_img) {
	char from[SHOT_LINK_PATH_MAX], to[SHOT_LINK_PATH_MAX];
	if (!ShotLink_sidecarPath(old_img, from, sizeof(from)) || !ShotLink_sidecarPath(new_img, to, sizeof(to)))
		return;
	if (access(from, F_OK) == 0)
		rename(from, to);
	else
		unlink(to); // a leftover link must not attach to the renamed picture
}

void ShotLink_remove(const char* img) {
	char side[SHOT_LINK_PATH_MAX];
	if (ShotLink_sidecarPath(img, side, sizeof(side)))
		unlink(side);
}
