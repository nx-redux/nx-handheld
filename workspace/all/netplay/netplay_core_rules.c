#include "netplay_core_rules.h"

#include <stddef.h>
#include <string.h>

typedef struct {
	const char* key;
	const char* value;
} ForcedOption;

// An option belongs here when it changes what the game can read (timing, registers, memory, the pad): neither the state
// nor the handshake carries it. Values are the core's default, or our pak's where they differ, unless a comment says
// why. Options for the picture or the sound only stay the player's.

// Everything that changes the emulation, or how a raw stick or button reaches the game. GLideN64's copies to RDRAM put
// a different image where the game reads it, and its threaded renderer makes that timing-dependent: both off. Rice and
// GLideN64 still differ in the framebuffer region of RDRAM only, which the game never reads back.
static const ForcedOption n64_options[] = {
	{"mupen64plus-cpucore", "dynamic_recompiler"},
	{"mupen64plus-rsp-plugin", "hle"},
	{"mupen64plus-Framerate", "Original"},
	{"mupen64plus-virefresh", "Auto"},
	{"mupen64plus-CountPerOp", "0"},
	{"mupen64plus-CountPerOpDenomPot", "0"},
	{"mupen64plus-ForceDisableExtraMem", "False"},
	{"mupen64plus-IgnoreTLBExceptions", "False"},
	{"mupen64plus-alt-map", "True"},
	{"mupen64plus-astick-deadzone", "15"},
	{"mupen64plus-astick-sensitivity", "100"},
	{"mupen64plus-r-cbutton", "C1"},
	{"mupen64plus-l-cbutton", "C2"},
	{"mupen64plus-d-cbutton", "C3"},
	{"mupen64plus-u-cbutton", "C4"},
	{"mupen64plus-pak1", "memory"},
	{"mupen64plus-pak2", "none"},
	{"mupen64plus-pak3", "none"},
	{"mupen64plus-pak4", "none"},
	{"mupen64plus-EnableCopyColorToRDRAM", "Off"},
	{"mupen64plus-EnableCopyDepthToRDRAM", "Off"},
	{"mupen64plus-EnableCopyAuxToRDRAM", "False"},
	{"mupen64plus-ThreadedRenderer", "False"},
};

// drc_thread: pcsx_rearmed compiles its dynarec blocks on a second thread by default ("auto"), running other code while a
// block compiles: how long that takes differs per device, so interrupts land at other instructions on each side and the
// session drifts apart within seconds. Compiled on the frame thread, both run the same cycles.
// memcard2: the core's default is a card shared by all games. It is outside the synced state, so a game that probes
// slot 2 takes another path on each side.
static const ForcedOption pcsx_options[] = {
	{"pcsx_rearmed_drc_thread", "disabled"},
	{"pcsx_rearmed_memcard2", "none"},
	{"pcsx_rearmed_memcard1", "libretro"},
	{"pcsx_rearmed_region", "auto"},
	{"pcsx_rearmed_bios", "auto"},
	{"pcsx_rearmed_drc", "enabled"},
	{"pcsx_rearmed_psxclock", "auto"},
	{"pcsx_rearmed_frameskip_type", "disabled"},
	{"pcsx_rearmed_fractional_framerate", "auto"},
	{"pcsx_rearmed_gpu_slow_llists", "auto"},
	{"pcsx_rearmed_spu_thread", "disabled"},
	{"pcsx_rearmed_analog_axis_modifier", "square"},
	{"pcsx_rearmed_analog_combo", "l1+r1+select"},
	{"pcsx_rearmed_multitap", "disabled"},
	{"pcsx_rearmed_icache_emulation", "enabled"},
	{"pcsx_rearmed_exception_emulation", "disabled"},
	{"pcsx_rearmed_cd_turbo", "disabled"},
	{"pcsx_rearmed_nocompathacks", "disabled"},
	{"pcsx_rearmed_nolddelay", "disabled"},
	{"pcsx_rearmed_nosmccheck", "disabled"},
	{"pcsx_rearmed_gteregsunneeded", "disabled"},
	{"pcsx_rearmed_nogteflags", "disabled"},
	{"pcsx_rearmed_nostalls", "disabled"},
};

// PGXP and the widescreen hack change what the GTE answers, so what a game culls.
static const ForcedOption swanstation_options[] = {
	{"swanstation_Console_Region", "Auto"},
	{"swanstation_Console_Enable8MBRAM", "false"},
	{"swanstation_BIOS_PathNTSCJ", "scph5500.bin"},
	{"swanstation_BIOS_PathNTSCU", "scph5501.bin"},
	{"swanstation_BIOS_PathPAL", "scph5502.bin"},
	{"swanstation_BIOS_PatchFastBoot", "false"},
	{"swanstation_Main_ApplyGameSettings", "true"},
	{"swanstation_Main_RunaheadFrameCount", "0"},
	{"swanstation_CPU_ExecutionMode", "Recompiler"},
	{"swanstation_CPU_Overclock", "100"},
	{"swanstation_CPU_RecompilerICache", "false"},
	{"swanstation_CPU_RecompilerBlockLinking", "true"},
	{"swanstation_CPU_FastmemMode", "LUT"},
	{"swanstation_CDROM_RegionCheck", "false"},
	{"swanstation_CDROM_LoadImagePatches", "false"},
	{"swanstation_CDROM_ReadSpeedup", "1"},
	{"swanstation_CDROM_SeekSpeedup", "1"},
	{"swanstation_GPU_ForceNTSCTimings", "false"},
	{"swanstation_GPU_WidescreenHack", "false"},
	{"swanstation_GPU_PGXPEnable", "false"},
	{"swanstation_Hacks_OldMDECRoutines", "true"},
	{"swanstation_MemoryCards_Card1Type", "Libretro"},
	{"swanstation_MemoryCards_Card2Type", "None"},
	{"swanstation_ControllerPorts_MultitapMode", "Disabled"},
	{"swanstation_Controller_AnalogCombo", "3"},
	{"swanstation_Controller1_ForceAnalog", "false"},
	{"swanstation_Controller2_ForceAnalog", "false"},
	{"swanstation_Controller1_AnalogDPadInDigitalMode", "true"},
	{"swanstation_Controller2_AnalogDPadInDigitalMode", "true"},
	{"swanstation_Controller1_AxisScale", "1.33"},
	{"swanstation_Controller2_AxisScale", "1.33"},
};

static const ForcedOption fceumm_options[] = {
	{"fceumm_region", "Auto"},
	{"fceumm_game_genie", "disabled"},
	{"fceumm_overclocking", "disabled"},
	{"fceumm_nospritelimit", "disabled"},
	{"fceumm_up_down_allowed", "disabled"},
	{"fceumm_turbo_enable", "Player 1"},
	{"fceumm_turbo_delay", "3"},
};

// audio_interpolation: the DSP hands the interpolated sample back to the game (OUTX).
static const ForcedOption snes9x_options[] = {
	{"snes9x_region", "auto"},
	{"snes9x_overclock_cycles", "disabled"},
	{"snes9x_overclock_superfx", "100%"},
	{"snes9x_superfx_timing", "compat"},
	{"snes9x_reduce_sprite_flicker", "disabled"},
	{"snes9x_block_invalid_vram_access", "enabled"},
	{"snes9x_echo_buffer_hack", "disabled"},
	{"snes9x_audio_interpolation", "gaussian"},
	{"snes9x_up_down_allowed", "disabled"},
};

static const ForcedOption supafaust_options[] = {
	{"supafaust_region", "auto"},
	{"supafaust_frame_begin_vblank", "enabled"},
	{"supafaust_run_ahead", "disabled"},
	{"supafaust_multitap", "disabled"},
	{"supafaust_cx4_clock_rate", "100"},
	{"supafaust_superfx_clock_rate", "100"},
	{"supafaust_superfx_icache", "disabled"},
};

// The renderer, frame skip and sprite limit decide when sprite collisions and overflows are seen. smstype belongs to the
// folder (the paks lock it): not here.
static const ForcedOption picodrive_options[] = {
	{"picodrive_region", "Auto"},
	{"picodrive_smsmapper", "Auto"},
	{"picodrive_ramcart", "disabled"},
	{"picodrive_renderer", "accurate"},
	{"picodrive_frameskip", "disabled"},
	{"picodrive_sprlim", "disabled"},
	{"picodrive_smsfm", "off"},
	{"picodrive_sound_rate", "44100"},
	{"picodrive_drc", "enabled"},
	{"picodrive_overclk68k", "disabled"},
};

// cart_size: the backup RAM cart is in no state and is not copied, so there is none. system_bram: the joiner's copy of
// the host's Sega CD saves is laid out one file per region (netplay-prelaunch.sh); the host keeps its own files.
static const ForcedOption gpgx_options[] = {
	{"genesis_plus_gx_cart_size", "disabled"},
	{"genesis_plus_gx_system_bram", "per bios"},
	{"genesis_plus_gx_system_hw", "auto"},
	{"genesis_plus_gx_region_detect", "auto"},
	{"genesis_plus_gx_vdp_mode", "auto"},
	{"genesis_plus_gx_bios", "disabled"},
	{"genesis_plus_gx_add_on", "auto"},
	{"genesis_plus_gx_lock_on", "disabled"},
	{"genesis_plus_gx_frameskip", "disabled"},
	{"genesis_plus_gx_no_sprite_limit", "disabled"},
	{"genesis_plus_gx_overclock", "100"},
	{"genesis_plus_gx_force_dtack", "enabled"},
	{"genesis_plus_gx_addr_error", "enabled"},
	{"genesis_plus_gx_cd_latency", "enabled"},
	{"genesis_plus_gx_ym2413", "auto"},
	{"genesis_plus_gx_ym2413_core", "mame"},
	{"genesis_plus_gx_ym2612", "mame (ym2612)"},
};

// samplerate and fm-interpolation: sound chips are stepped per output sample, and games read their "sample ended" flags.
// hiscores: written into game RAM on the side that has them.
static const ForcedOption fbneo_options[] = {
	{"fbneo-cpu-speed-adjust", "100%"},
	{"fbneo-force-60hz", "disabled"},
	{"fbneo-frameskip-type", "disabled"},
	{"fbneo-fixed-frameskip", "0"},
	{"fbneo-diagnostic-input", "Hold Start"},
	{"fbneo-hiscores", "disabled"},
	{"fbneo-allow-patched-romsets", "enabled"},
	{"fbneo-samplerate", "48000"},
	{"fbneo-fm-interpolation", "4-point 3rd order"},
	{"fbneo-analog-speed", "100%"},
	{"fbneo-socd", "3"},
	{"fbneo-neogeo-mode", "DIPSWITCH"},
	{"fbneo-memcard-mode", "disabled"},
};

// Options named after the game (DIP switches, cheats, patches, IC cards): each to its own default.
static const struct {
	const char* core;
	const char* prefix;
} per_game_options[] = {
	{"fbneo", "fbneo-dipswitch-"},
	{"fbneo", "fbneo-cheat-"},
	{"fbneo", "fbneo-debug-dip-"},
	{"fbneo", "fbneo-ips-"},
	{"fbneo", "fbneo-romdata-"},
	{"fbneo", "fbneo-pgm2-ic-"},
	{"fceumm", "fceumm_dipswitch_"},
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define CORE(name, list) {name, list, COUNT(list)}
static const struct {
	const char* core;
	const ForcedOption* options;
	size_t count;
} cores[] = {
	CORE("mupen64plus_next", n64_options),
	CORE("pcsx_rearmed", pcsx_options),
	CORE("swanstation", swanstation_options),
	CORE("fceumm", fceumm_options),
	CORE("snes9x", snes9x_options),
	CORE("mednafen_supafaust", supafaust_options),
	CORE("picodrive", picodrive_options),
	CORE("genesis_plus_gx", gpgx_options),
	CORE("fbneo", fbneo_options),
};

int NetplayRules_presyncFrames(const char* core_name) {
	return core_name && strcmp(core_name, "mupen64plus_next") == 0 ? 30 : 0;
}

bool NetplayRules_forcedOption(const char* core_name, const char* key, bool joiner, const char** value) {
	*value = NULL;
	if (!core_name || !key)
		return false;
	if (!joiner && strcmp(key, "genesis_plus_gx_system_bram") == 0)
		return false; // the host's saves stay where they are
	for (size_t c = 0; c < COUNT(cores); c++) {
		if (strcmp(core_name, cores[c].core) != 0)
			continue;
		for (size_t i = 0; i < cores[c].count; i++) {
			const ForcedOption* option = &cores[c].options[i];
			if (strcmp(key, option->key) == 0) {
				*value = option->value;
				return true;
			}
		}
	}
	for (size_t i = 0; i < COUNT(per_game_options); i++)
		if (strcmp(core_name, per_game_options[i].core) == 0 &&
			strncmp(key, per_game_options[i].prefix, strlen(per_game_options[i].prefix)) == 0)
			return true;
	return false;
}
