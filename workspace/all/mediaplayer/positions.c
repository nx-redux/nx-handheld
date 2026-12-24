#include "positions.h"
#include "../common/pos_store.h"

// Tests compile on the host with -DPOSITIONS_DIR/-DPOSITIONS_FILE;
// device builds derive both from APP_DATA_DIR.
#ifndef POSITIONS_FILE
#include "vp_defines.h"
#define POSITIONS_FILE APP_DATA_DIR "/positions.cfg"
#endif

static PosStore g_positions;

void Positions_init(void) {
	PosStore_init(&g_positions, POSITIONS_FILE);
}

int Positions_get(const char* path) {
	return PosStore_get(&g_positions, path);
}

void Positions_set(const char* path, int sec) {
	if (!g_positions.file_path[0])
		PosStore_init(&g_positions, POSITIONS_FILE);
	PosStore_set(&g_positions, path, sec);
}

void Positions_remove(const char* path) {
	if (!g_positions.file_path[0])
		PosStore_init(&g_positions, POSITIONS_FILE);
	PosStore_remove(&g_positions, path);
}
