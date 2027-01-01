// Host-compiled tests: per-core lockstep session rules (presync frames, forced options).
// Build & run: workspace/all/netplay/tests/run_tests.sh
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../netplay_core_rules.h"

static const char* forced(const char* core, const char* key, bool joiner) {
	const char* value;
	if (!NetplayRules_forcedOption(core, key, joiner, &value))
		return NULL;
	return value ? value : "(default)";
}

static void check(const char* core, const char* key, const char* want) {
	for (int joiner = 0; joiner < 2; joiner++) {
		const char* value = forced(core, key, joiner);
		assert(value && strcmp(value, want) == 0);
	}
}

static void test_presync_only_mupen(void) {
	assert(NetplayRules_presyncFrames("mupen64plus_next") == 30);
	assert(NetplayRules_presyncFrames("snes9x") == 0);
	assert(NetplayRules_presyncFrames("fbneo") == 0);
	assert(NetplayRules_presyncFrames(NULL) == 0);
}

static void test_player_options_stay(void) {
	// the picture and the sound are each player's own
	assert(!forced("snes9x", "snes9x_aspect", true));
	assert(!forced("pcsx_rearmed", "pcsx_rearmed_dithering", true));
	assert(!forced("swanstation", "swanstation_GPU_Renderer", true));
	// a key of another core, a core without rules
	assert(!forced("snes9x", "fceumm_region", true));
	assert(!forced("gpsp", "gpsp_serial", true));
	assert(!forced(NULL, "snes9x_region", true));
	assert(!forced("snes9x", NULL, true));
}

static void test_sega_cd_saves(void) {
	// the joiner's copy of the host's save is one file per region; the host keeps reading its own
	check("genesis_plus_gx", "genesis_plus_gx_cart_size", "disabled");
	const char* bram = forced("genesis_plus_gx", "genesis_plus_gx_system_bram", true);
	assert(bram && strcmp(bram, "per bios") == 0);
	assert(!forced("genesis_plus_gx", "genesis_plus_gx_system_bram", false));
}

static void test_per_game_options(void) {
	check("fbneo", "fbneo-hiscores", "disabled");
	check("fbneo", "fbneo-dipswitch-sf2-Difficulty", "(default)");
	check("fbneo", "fbneo-cheat-0-sf2-Infinite_Time", "(default)");
	check("fceumm", "fceumm_dipswitch_nwc", "(default)");
	assert(!forced("fbneo", "fbneo-lightgun-crosshair-emulation", true));
}

int main(void) {
	test_presync_only_mupen();
	test_player_options_stay();
	test_sega_cd_saves();
	test_per_game_options();
	printf("test_core_rules: ALL PASS\n");
	return 0;
}
