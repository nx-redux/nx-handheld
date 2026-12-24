#include "ratools_reset.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "defines.h"
#include "file_ops.h"
#include "ra_offline.h"
#include "ra_paths.h"

static const char* ra_root(void) {
	return RA_USER_DIR;
}

void RATReset_clearAccountData(void) {
	char path[MAX_PATH];
	// offline journals (pending + confirmed + last-sync)
	snprintf(path, sizeof(path), "%s/pending", ra_root());
	FileOps_removeTree(path);
	// per-game server unlock state
	snprintf(path, sizeof(path), "%s/cache/sessions", ra_root());
	FileOps_removeTree(path);
	// cached login (points, token validation)
	snprintf(path, sizeof(path), "%s/cache/login.json", ra_root());
	unlink(path);
	// recreate the folders: only startup makes them, and later actions in
	// this session write into them
	RA_Offline_init(RA_USER_DIR, SDCARD_PATH);
}

void RATReset_clearAll(void) {
	// nuke the whole tree (game data + fallback badges included); a later
	// online play / prefetch rebuilds it. The console folders'
	// .retroachievements (hashes.json, badges) stay: rom fingerprints and
	// images, nothing account-related.
	FileOps_removeTree(ra_root());
	RA_Offline_init(RA_USER_DIR, SDCARD_PATH);
}
