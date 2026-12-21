#include <strings.h>

#include "ma_internal.h"
#include "utils.h"
#include "ma_config.h"
#include "ma_input.h"
#include "ma_options.h"
#include "ma_rewind.h"
#include "ma_shaders.h"
#include "ma_cpu_profile.h"
#include "ma_config_value.h"
#include "ma_game_preset.h"
#include "netplay_core_rules.h"
#include "wiz_caps.h" // WizCaps_sessionPad

char* onoff_labels[] = {
	"Off",
	"On",
	NULL};
char* scaling_labels[] = {
	"Native",
	"Aspect",
	"Aspect Screen",
	"Fullscreen",
	NULL};
static char* resample_labels[] = {
	"Low",
	"Medium",
	"High",
	"Max",
	NULL};
static char* rewind_enable_labels[] = {
	"Off",
	"On",
	NULL};
static char* rewind_buffer_labels[] = {
	"8",
	"16",
	"32",
	"64",
	"128",
	"256",
	NULL};
static char* rewind_granularity_values[] = {
	"16",
	"22",
	"25",
	"33",
	"50",
	"66",
	"100",
	"150",
	"200",
	"300",
	"450",
	"600",
	NULL};
static char* rewind_granularity_labels[] = {
	"16 ms (~60 fps)",
	"22 ms (~45 fps)",
	"25 ms (~40 fps)",
	"33 ms (~30 fps)",
	"50 ms (~20 fps)",
	"66 ms (~15 fps)",
	"100 ms (~10 fps)",
	"150 ms (~7 fps)",
	"200 ms (~5 fps)",
	"300 ms",
	"450 ms",
	"600 ms",
	NULL};
static char* rewind_compression_accel_values[] = {
	"1",
	"2",
	"4",
	"8",
	"12",
	NULL};
static char* rewind_compression_accel_labels[] = {
	"1 (best ratio)",
	"2 (default)",
	"4 (fast)",
	"8 (faster)",
	"12 (fastest)",
	NULL};
static char* ambient_labels[] = {
	"Off",
	"All",
	"Top",
	"FN",
	"LR",
	"Top/LR",
	NULL};

static char* effect_labels[] = {
	"None",
	"Line",
	"Grid",
	NULL};
static char* overlay_labels[] = {
	"None",
	NULL};
// static char* sharpness_labels[] = {
// 	"Sharp",
// 	"Crisp",
// 	"Soft",
// 	NULL
// };
static char* sharpness_labels[] = {
	"NEAREST",
	"LINEAR",
	NULL};
char* sync_ref_labels[] = {
	"Auto",
	"Screen",
	"Native",
	"Emulated",
	NULL};
static char* max_ff_labels[] = {
	"None",
	"2x",
	"3x",
	"4x",
	"5x",
	"6x",
	"7x",
	"8x",
	NULL,
};
static char* offset_labels[] = {
	"-64",
	"-63",
	"-62",
	"-61",
	"-60",
	"-59",
	"-58",
	"-57",
	"-56",
	"-55",
	"-54",
	"-53",
	"-52",
	"-51",
	"-50",
	"-49",
	"-48",
	"-47",
	"-46",
	"-45",
	"-44",
	"-43",
	"-42",
	"-41",
	"-40",
	"-39",
	"-38",
	"-37",
	"-36",
	"-35",
	"-34",
	"-33",
	"-32",
	"-31",
	"-30",
	"-29",
	"-28",
	"-27",
	"-26",
	"-25",
	"-24",
	"-23",
	"-22",
	"-21",
	"-20",
	"-19",
	"-18",
	"-17",
	"-16",
	"-15",
	"-14",
	"-13",
	"-12",
	"-11",
	"-10",
	"-9",
	"-8",
	"-7",
	"-6",
	"-5",
	"-4",
	"-3",
	"-2",
	"-1",
	"0",
	"1",
	"2",
	"3",
	"4",
	"5",
	"6",
	"7",
	"8",
	"9",
	"10",
	"11",
	"12",
	"13",
	"14",
	"15",
	"16",
	"17",
	"18",
	"19",
	"20",
	"21",
	"22",
	"23",
	"24",
	"25",
	"26",
	"27",
	"28",
	"29",
	"30",
	"31",
	"32",
	"33",
	"34",
	"35",
	"36",
	"37",
	"38",
	"39",
	"40",
	"41",
	"42",
	"43",
	"44",
	"45",
	"46",
	"47",
	"48",
	"49",
	"50",
	"51",
	"52",
	"53",
	"54",
	"55",
	"56",
	"57",
	"58",
	"59",
	"60",
	"61",
	"62",
	"63",
	"64",
	NULL,
};
static char* nrofshaders_labels[] = {
	"off",
	"1",
	"2",
	"3",
	NULL};
static char* shupscale_labels[] = {
	"1",
	"2",
	"3",
	"4",
	"5",
	"6",
	"7",
	"8",
	"screen",
	NULL};
static char* shfilter_labels[] = {
	"NEAREST",
	"LINEAR",
	NULL};
static char* shscaletype_labels[] = {
	"source",
	"relative",
	NULL};

///////////////////////////////

// FE_OPT_*/SHORTCUT_*/SYNC_SRC_*/SH_* enums live in ma_internal.h

// LOCAL_BUTTON_COUNT/RETRO_BUTTON_COUNT and ButtonMapping live in ma_internal.h

// clang-format off
ButtonMapping default_button_mapping[] = { // used if pak.cfg doesn't exist or doesn't have bindings
	{"Up", RETRO_DEVICE_ID_JOYPAD_UP, BTN_ID_DPAD_UP},
	{"Down", RETRO_DEVICE_ID_JOYPAD_DOWN, BTN_ID_DPAD_DOWN},
	{"Left", RETRO_DEVICE_ID_JOYPAD_LEFT, BTN_ID_DPAD_LEFT},
	{"Right", RETRO_DEVICE_ID_JOYPAD_RIGHT, BTN_ID_DPAD_RIGHT},
	{"A Button", RETRO_DEVICE_ID_JOYPAD_A, BTN_ID_A},
	{"B Button", RETRO_DEVICE_ID_JOYPAD_B, BTN_ID_B},
	{"X Button", RETRO_DEVICE_ID_JOYPAD_X, BTN_ID_X},
	{"Y Button", RETRO_DEVICE_ID_JOYPAD_Y, BTN_ID_Y},
	{"Start", RETRO_DEVICE_ID_JOYPAD_START, BTN_ID_START},
	{"Select", RETRO_DEVICE_ID_JOYPAD_SELECT, BTN_ID_SELECT},
	{"L1 Button", RETRO_DEVICE_ID_JOYPAD_L, BTN_ID_L1},
	{"R1 Button", RETRO_DEVICE_ID_JOYPAD_R, BTN_ID_R1},
	{"L2 Button", RETRO_DEVICE_ID_JOYPAD_L2, BTN_ID_L2},
	{"R2 Button", RETRO_DEVICE_ID_JOYPAD_R2, BTN_ID_R2},
	{"L3 Button", RETRO_DEVICE_ID_JOYPAD_L3, BTN_ID_L3},
	{"R3 Button", RETRO_DEVICE_ID_JOYPAD_R3, BTN_ID_R3},
	{NULL, 0, 0}};
ButtonMapping button_label_mapping[] = { // used to lookup the retro_id and local btn_id from button name
	{"NONE", -1, BTN_ID_NONE},
	{"UP", RETRO_DEVICE_ID_JOYPAD_UP, BTN_ID_DPAD_UP},
	{"DOWN", RETRO_DEVICE_ID_JOYPAD_DOWN, BTN_ID_DPAD_DOWN},
	{"LEFT", RETRO_DEVICE_ID_JOYPAD_LEFT, BTN_ID_DPAD_LEFT},
	{"RIGHT", RETRO_DEVICE_ID_JOYPAD_RIGHT, BTN_ID_DPAD_RIGHT},
	{"A", RETRO_DEVICE_ID_JOYPAD_A, BTN_ID_A},
	{"B", RETRO_DEVICE_ID_JOYPAD_B, BTN_ID_B},
	{"X", RETRO_DEVICE_ID_JOYPAD_X, BTN_ID_X},
	{"Y", RETRO_DEVICE_ID_JOYPAD_Y, BTN_ID_Y},
	{"START", RETRO_DEVICE_ID_JOYPAD_START, BTN_ID_START},
	{"SELECT", RETRO_DEVICE_ID_JOYPAD_SELECT, BTN_ID_SELECT},
	{"L1", RETRO_DEVICE_ID_JOYPAD_L, BTN_ID_L1},
	{"R1", RETRO_DEVICE_ID_JOYPAD_R, BTN_ID_R1},
	{"L2", RETRO_DEVICE_ID_JOYPAD_L2, BTN_ID_L2},
	{"R2", RETRO_DEVICE_ID_JOYPAD_R2, BTN_ID_R2},
	{"L3", RETRO_DEVICE_ID_JOYPAD_L3, BTN_ID_L3},
	{"R3", RETRO_DEVICE_ID_JOYPAD_R3, BTN_ID_R3},
	{NULL, 0, 0}};
// clang-format on
ButtonMapping core_button_mapping[RETRO_BUTTON_COUNT + 1] = {0};

const char* device_button_names[LOCAL_BUTTON_COUNT] = {
	[BTN_ID_DPAD_UP] = "UP",
	[BTN_ID_DPAD_DOWN] = "DOWN",
	[BTN_ID_DPAD_LEFT] = "LEFT",
	[BTN_ID_DPAD_RIGHT] = "RIGHT",
	[BTN_ID_SELECT] = "SELECT",
	[BTN_ID_START] = "START",
	[BTN_ID_Y] = "Y",
	[BTN_ID_X] = "X",
	[BTN_ID_B] = "B",
	[BTN_ID_A] = "A",
	[BTN_ID_L1] = "L1",
	[BTN_ID_R1] = "R1",
	[BTN_ID_L2] = "L2",
	[BTN_ID_R2] = "R2",
	[BTN_ID_L3] = "L3",
	[BTN_ID_R3] = "R3",
	[BTN_ID_L4] = "L4",
	[BTN_ID_R4] = "R4",
};


// button_labels[] (bind labels, NONE/A/MENU+X...) lives in common/emu_shortcuts.c
static char* overclock_labels[] = {
	"Powersave",
	"Normal",
	"Performance",
	"Auto",
	NULL,
};

// PlayStation's by default; Config_useMegaDrivePads swaps in picodrive's 3/6-button
// pads, Config_useGenesisPads Genesis Plus GX's Auto/3/6. NULL-terminated, with a
// spare slot for the third row.
char* gamepad_labels[] = {
	"Standard",
	"DualShock",
	NULL,
	NULL,
};
char* gamepad_values[] = {
	"1",
	"517",
	NULL,
	NULL,
};
// The core's Controller rows: a cfg's minarch_gamepad_type indexes them
static int Config_gamepadTypeCount(void) {
	int count = 0;
	while (gamepad_labels[count])
		count++;
	return count;
}

// CONFIG_NONE/CONFIG_CONSOLE/CONFIG_GAME live in ma_internal.h

struct Config config = {
	.frontend = {// (OptionList)
				 .count = FE_OPT_COUNT,
				 .options = (Option[]){
					 [FE_OPT_SCALING] = {
						 .key = "minarch_screen_scaling",
						 .name = "Screen Scaling",
						 .desc = "Native uses integer scaling.\nAspect uses core reported aspect ratio.\nAspect screen uses screen aspect ratio\nFullscreen has non-square pixels.",
						 .default_value = 1,
						 .value = 1,
						 .values = scaling_labels,
						 .labels = scaling_labels,
					 },
					 [FE_OPT_RESAMPLING] = {
						 .key = "minarch__resampling_quality",
						 .name = "Audio Resampling Quality",
						 .desc = "Resampling quality higher takes more CPU",
						 .default_value = 2,
						 .value = 2,
						 .values = resample_labels,
						 .labels = resample_labels,
					 },
					 [FE_OPT_AMBIENT] = {
						 .key = "minarch_ambient",
						 .name = "Ambient Mode",
						 .desc = "Makes your leds follow on screen colors",
						 .default_value = 0,
						 .value = 0,
						 .values = ambient_labels,
						 .labels = ambient_labels,
					 },
					 [FE_OPT_EFFECT] = {
						 .key = "minarch_screen_effect",
						 .name = "Screen Effect",
						 .desc = "Grid simulates an LCD grid.\nLine simulates CRT scanlines.\nEffects usually look best at native scaling.",
						 .default_value = 0,
						 .value = 0,
						 .values = effect_labels,
						 .labels = effect_labels,
					 },
					 [FE_OPT_OVERLAY] = {
						 .key = "minarch_overlay",
						 .name = "Overlay",
						 .desc = "Choose a custom overlay png from the Overlays folder",
						 .default_value = 0,
						 .value = 0,
						 .values = overlay_labels,
						 .labels = overlay_labels,
					 },
					 [FE_OPT_SCREENX] = {
						 .key = "minarch_screen_offsetx",
						 .name = "Offset screen X",
						 .desc = "Offset X pixels",
						 .default_value = 64,
						 .value = 64,
						 .values = offset_labels,
						 .labels = offset_labels,
					 },
					 [FE_OPT_SCREENY] = {
						 .key = "minarch_screen_offsety",
						 .name = "Offset screen Y",
						 .desc = "Offset Y pixels",
						 .default_value = 64,
						 .value = 64,
						 .values = offset_labels,
						 .labels = offset_labels,
					 },
					 [FE_OPT_SHARPNESS] = {
						 // 	.key	= "minarch_screen_sharpness",
						 .key = "minarch_scale_filter",
						 .name = "Screen Sharpness",
						 .desc = "LINEAR smooths lines, but works better when final image is at higher resolution, so either core that outputs higher resolution or upscaling with shaders",
						 .default_value = 1,
						 .value = 1,
						 .values = sharpness_labels,
						 .labels = sharpness_labels,
					 },
					 [FE_OPT_SYNC_REFERENCE] = {
						 .key = "minarch_sync_reference",
						 .name = "Core Sync",
						 .desc = "Choose what should be used as a\nreference for the frame rate.\n\"Native\" uses the emulator frame rate,\n\"Screen\" uses the frame rate of the screen,\n\"Emulated\" follows the game's own timing\n(GPU cores).",
						 .default_value = SYNC_SRC_AUTO,
						 .value = SYNC_SRC_AUTO,
						 .values = sync_ref_labels,
						 .labels = sync_ref_labels,
					 },
					 [FE_OPT_OVERCLOCK] = {
						 .key = "minarch_cpu_speed",
						 .name = "CPU Speed",
						 .desc = "Over- or underclock the CPU to prioritize\npure performance or power savings.",
						 .default_value = 3,
						 .value = 3,
						 .values = overclock_labels,
						 .labels = overclock_labels,
					 },
					 [FE_OPT_DEBUG] = {
						 .key = "minarch_debug_hud",
						 .name = "Debug HUD",
						 .desc = "Show frames per second, cpu load,\nresolution, and scaler information.",
						 .default_value = 0,
						 .value = 0,
						 .values = onoff_labels,
						 .labels = onoff_labels,
					 },
					 [FE_OPT_MAXFF] = {
						 .key = "minarch_max_ff_speed",
						 .name = "Max FF Speed",
						 .desc = "Fast forward will not exceed the\nselected speed (but may be less\ndepending on game and emulator).",
						 .default_value = 3, // 4x
						 .value = 3,		 // 4x
						 .values = max_ff_labels,
						 .labels = max_ff_labels,
					 },
					 [FE_OPT_FF_AUDIO] = {
						 .key = "minarch__ff_audio",
						 .name = "Fast forward audio",
						 .desc = "Play or mute audio when fast forwarding.",
						 .default_value = 0,
						 .value = 0,
						 .values = onoff_labels,
						 .labels = onoff_labels,
					 },
					 [FE_OPT_REWIND_ENABLE] = {
						 .key = "minarch_rewind_enable",
						 .name = "Rewind",
						 .desc = "Enable in-memory rewind buffer.\nMust set a shortcut to access rewind during gameplay.\nUses extra CPU and memory.",
						 .default_value = MINARCH_DEFAULT_REWIND_ENABLE ? 1 : 0,
						 .value = MINARCH_DEFAULT_REWIND_ENABLE ? 1 : 0,
						 .values = rewind_enable_labels,
						 .labels = rewind_enable_labels,
					 },
					 [FE_OPT_REWIND_BUFFER] = {
						 .key = "minarch_rewind_buffer_mb",
						 .name = "Rewind Buffer (MB)",
						 .desc = "Memory reserved for rewind snapshots.\nIncrease for longer rewind times.",
						 .default_value = 3, // 64MB
						 .value = 3,
						 .values = rewind_buffer_labels,
						 .labels = rewind_buffer_labels,
					 },
					 [FE_OPT_REWIND_GRANULARITY] = {
						 .key = "minarch_rewind_granularity",
						 .name = "Rewind Interval",
						 .desc = "Interval between rewind snapshots.\nShorter intervals improve smoothness during rewind,\nbut increase CPU and memory usage.",
						 .default_value = 0, // 16ms
						 .value = 0,
						 .values = rewind_granularity_values,
						 .labels = rewind_granularity_labels,
					 },
					 [FE_OPT_REWIND_COMPRESSION] = {
						 .key = "minarch_rewind_compression",
						 .name = "Rewind Compression",
						 .desc = "Compress rewind snapshots to save memory at the cost of CPU.",
						 .default_value = 1,
						 .value = 1,
						 .values = onoff_labels,
						 .labels = onoff_labels,
					 },
					 [FE_OPT_REWIND_COMPRESSION_ACCEL] = {
						 .key = "minarch_rewind_compression_speed",
						 .name = "Rewind Compression Speed",
						 .desc = "LZ4 acceleration used for rewind snapshots.\nLower values compress more but use more CPU.",
						 .default_value = 1, // value 2
						 .value = 1,
						 .values = rewind_compression_accel_values,
						 .labels = rewind_compression_accel_labels,
					 },
					 [FE_OPT_REWIND_AUDIO] = {
						 .key = "minarch_rewind_audio",
						 .name = "Rewind audio",
						 .desc = "Play or mute audio when rewinding.",
						 .default_value = MINARCH_DEFAULT_REWIND_AUDIO ? 1 : 0,
						 .value = MINARCH_DEFAULT_REWIND_AUDIO ? 1 : 0,
						 .values = onoff_labels,
						 .labels = onoff_labels,
					 },
					 [FE_OPT_COUNT] = {NULL}}},
	.core = {
		// (OptionList)
		.count = 0,
		.options = (Option[]){
			{NULL},
		},
	},
	.shaders = {
		// (OptionList)
		.count = 18,
		.options = (Option[]){[SH_EXTRASETTINGS] = {
								  .key = "minarch_shaders_settings",
								  .name = "Shader settings",
								  .desc = "The settings of the shaders in use.",
								  .default_value = 1,
								  .value = 1,
								  .values = NULL,
								  .labels = NULL,
							  },
							  [SH_SHADERS_PRESET] = {
								  .key = "minarch_shaders_preset",
								  .name = "Shaders preset",
								  .desc = "A premade set of shaders and their settings; None turns the shaders off. To try one out, leave the game without saving settings.",
								  .default_value = 0,
								  .value = 0,
								  .values = NULL,
								  .labels = NULL,
							  },
							  [SH_NROFSHADERS] = {
								  .key = "minarch_nrofshaders",
								  .name = "Number of Shaders",
								  .desc = "Number of shaders 1 to 3",
								  .default_value = 0,
								  .value = 0,
								  .values = nrofshaders_labels,
								  .labels = nrofshaders_labels,
							  },

							  [SH_SHADER1] = {
								  .key = "minarch_shader1",
								  .name = "Shader 1",
								  .desc = "Shader 1 program to run",
								  .default_value = 1,
								  .value = 1,
								  .values = NULL,
								  .labels = NULL,
							  },
							  [SH_SHADER1_FILTER] = {
								  .key = "minarch_shader1_filter",
								  .name = "Shader 1 Filter",
								  .desc = "Method of upscaling, NEAREST or LINEAR",
								  .default_value = 1,
								  .value = 1,
								  .values = shfilter_labels,
								  .labels = shfilter_labels,
							  },
							  [SH_SRCTYPE1] = {
								  .key = "minarch_shader1_srctype",
								  .name = "Shader 1 Source type",
								  .desc = "This will choose resolution source to scale from",
								  .default_value = 0,
								  .value = 0,
								  .values = shscaletype_labels,
								  .labels = shscaletype_labels,
							  },
							  [SH_SCALETYPE1] = {
								  .key = "minarch_shader1_scaletype",
								  .name = "Shader 1 Texture Type",
								  .desc = "This will choose resolution source to scale from",
								  .default_value = 1,
								  .value = 1,
								  .values = shscaletype_labels,
								  .labels = shscaletype_labels,
							  },
							  [SH_UPSCALE1] = {
								  .key = "minarch_shader1_upscale",
								  .name = "Shader 1 Scale",
								  .desc = "This will scale images x times,\nscreen scales to screens resolution (can hit performance)",
								  .default_value = 1,
								  .value = 1,
								  .values = shupscale_labels,
								  .labels = shupscale_labels,
							  },
							  [SH_SHADER2] = {
								  .key = "minarch_shader2",
								  .name = "Shader 2",
								  .desc = "Shader 2 program to run",
								  .default_value = 0,
								  .value = 0,
								  .values = NULL,
								  .labels = NULL,

							  },
							  [SH_SHADER2_FILTER] = {
								  .key = "minarch_shader2_filter",
								  .name = "Shader 2 Filter",
								  .desc = "Method of upscaling, NEAREST or LINEAR",
								  .default_value = 0,
								  .value = 0,
								  .values = shfilter_labels,
								  .labels = shfilter_labels,
							  },
							  [SH_SRCTYPE2] = {
								  .key = "minarch_shader2_srctype",
								  .name = "Shader 2 Source type",
								  .desc = "This will choose resolution source to scale from",
								  .default_value = 0,
								  .value = 0,
								  .values = shscaletype_labels,
								  .labels = shscaletype_labels,
							  },
							  [SH_SCALETYPE2] = {
								  .key = "minarch_shader2_scaletype",
								  .name = "Shader 2 Texture Type",
								  .desc = "This will choose resolution source to scale from",
								  .default_value = 1,
								  .value = 1,
								  .values = shscaletype_labels,
								  .labels = shscaletype_labels,
							  },
							  [SH_UPSCALE2] = {
								  .key = "minarch_shader2_upscale",
								  .name = "Shader 2 Scale",
								  .desc = "This will scale images x times,\nscreen scales to screens resolution (can hit performance)",
								  .default_value = 0,
								  .value = 0,
								  .values = shupscale_labels,
								  .labels = shupscale_labels,
							  },
							  [SH_SHADER3] = {
								  .key = "minarch_shader3",
								  .name = "Shader 3",
								  .desc = "Shader 3 program to run",
								  .default_value = 2,
								  .value = 2,
								  .values = NULL,
								  .labels = NULL,

							  },
							  [SH_SHADER3_FILTER] = {
								  .key = "minarch_shader3_filter",
								  .name = "Shader 3 Filter",
								  .desc = "Method of upscaling, NEAREST or LINEAR",
								  .default_value = 0,
								  .value = 0,
								  .values = shfilter_labels,
								  .labels = shfilter_labels,
							  },
							  [SH_SRCTYPE3] = {
								  .key = "minarch_shader3_srctype",
								  .name = "Shader 3 Source type",
								  .desc = "This will choose resolution source to scale from",
								  .default_value = 0,
								  .value = 0,
								  .values = shscaletype_labels,
								  .labels = shscaletype_labels,
							  },
							  [SH_SCALETYPE3] = {
								  .key = "minarch_shader3_scaletype",
								  .name = "Shader 3 Texture Type",
								  .desc = "This will choose resolution source to scale from",
								  .default_value = 1,
								  .value = 1,
								  .values = shscaletype_labels,
								  .labels = shscaletype_labels,
							  },
							  [SH_UPSCALE3] = {
								  .key = "minarch_shader3_upscale",
								  .name = "Shader 3 Scale",
								  .desc = "This will scale images x times,\nscreen scales to screens resolution (can hit performance)",
								  .default_value = 0,
								  .value = 0,
								  .values = shupscale_labels,
								  .labels = shupscale_labels,
							  },
							  {NULL}},
	},
	.shaderpragmas = {{
		.count = 0,
		.options = NULL,
	}},
	.controls = default_button_mapping,
#define SHORTCUT_MAPPING_(id, name) [SHORTCUT_##id] = {name, -1, BTN_ID_NONE, 0},
	.shortcuts = (ButtonMapping[]){SHORTCUT_LIST(SHORTCUT_MAPPING_){NULL}},
#undef SHORTCUT_MAPPING_
};


void setOverclock(int i) {
	overclock = i;
	switch (i) {
	case 0:
		PWR_setCPUSpeed(CPU_SPEED_POWERSAVE);
		break;
	case 1:
		PWR_setCPUSpeed(CPU_SPEED_NORMAL);
		break;
	case 2:
		PWR_setCPUSpeed(CPU_SPEED_PERFORMANCE);
		break;
	case 3: {
		// "Auto" = the pak's measured range (default.cfg minarch_cpu_min/max),
		// or the full range when the pak ships none — exactly the old behaviour.
		// The hardware bounds span every online cpufreq policy, so a big-core cap
		// on tg5050 isn't truncated to the little cluster's ceiling.
		int hw_min, hw_max;
		if (!PLAT_getCPUHwRangeKhz(&hw_min, &hw_max)) { // no cpufreq
			PWR_setCPUSpeedAuto();
			break;
		}
		int lo, hi;
		CpuProfile_rangeKhz(cpu_profile_min_mhz, cpu_profile_max_mhz, hw_min, hw_max, &lo, &hi);
		// A pak whose launch.sh exports NX_SHADER_CPU_MAX holds the CPU at the top of the range
		// while a shader is on: the shader adds CPU work as well as GPU work, and schedutil
		// ramps too late for it (tg5050 mGBA, lcd-perfect on the little cluster: 34.5% of frames
		// late on schedutil, 5.4% held at 1416 MHz). Re-read on every menu exit, so a shader
		// turned on or off in the menu follows.
		const char* shader_cpu_max = getenv("NX_SHADER_CPU_MAX");
		if (shader_cpu_max && shader_cpu_max[0] == '1' && config.shaders.options[SH_NROFSHADERS].value > 0)
			lo = hi;
		PWR_setCPUSpeedRange(lo, hi);
		break;
	}
	}
}
void Config_syncFrontend(char* key, int value) {
	int i = -1;
	if (exactMatch(key, config.frontend.options[FE_OPT_SCALING].key)) {
		screen_scaling = value;

		renderer.dst_p = 0;
		i = FE_OPT_SCALING;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_RESAMPLING].key)) {
		resampling_quality = value;
		SND_setQuality(resampling_quality);
		i = FE_OPT_RESAMPLING;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_AMBIENT].key)) {
		// Config is re-read many times per session: touch the override
		// stack only on an on/off change so push and pop stay paired.
		if ((value > 0) != (ambient_mode > 0)) {
			if (value > 0)
				LEDS_pushProfileOverride(LIGHT_PROFILE_AMBIENT);
			else
				LEDS_popProfileOverride(LIGHT_PROFILE_AMBIENT);
		}
		ambient_mode = value;
		i = FE_OPT_AMBIENT;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_EFFECT].key)) {
		screen_effect = value;
		GFX_setEffect(value);
		renderer.dst_p = 0;
		i = FE_OPT_EFFECT;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_OVERLAY].key)) {
		char** overlayList = config.frontend.options[FE_OPT_OVERLAY].values;
		if (overlayList) {
			int count = 0;
			while (overlayList && overlayList[count])
				count++;
			if (value >= 0 && value < count) {
				GFX_setOverlay(overlayList[value], core.tag);
				overlay = value;
				renderer.dst_p = 0;
				i = FE_OPT_OVERLAY;
			}
		}
	} else if (exactMatch(key, config.frontend.options[FE_OPT_SCREENX].key)) {
		cfg_screenx = value;
		GFX_setOffsetX(value);
		i = FE_OPT_SCREENX;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_SCREENY].key)) {
		cfg_screeny = value;
		GFX_setOffsetY(value);
		i = FE_OPT_SCREENY;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_SHARPNESS].key)) {
		GFX_setSharpness(value);
		i = FE_OPT_SHARPNESS;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_SYNC_REFERENCE].key)) {
		sync_ref = value;
		i = FE_OPT_SYNC_REFERENCE;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_OVERCLOCK].key)) {
		overclock = value;
		i = FE_OPT_OVERCLOCK;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_DEBUG].key)) {
		show_debug = value;
		i = FE_OPT_DEBUG;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_MAXFF].key)) {
		max_ff_speed = value;
		i = FE_OPT_MAXFF;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_FF_AUDIO].key)) {
		ff_audio = value;
		i = FE_OPT_FF_AUDIO;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_REWIND_ENABLE].key)) {
		i = FE_OPT_REWIND_ENABLE;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_REWIND_BUFFER].key)) {
		i = FE_OPT_REWIND_BUFFER;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_REWIND_GRANULARITY].key)) {
		i = FE_OPT_REWIND_GRANULARITY;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_REWIND_AUDIO].key)) {
		i = FE_OPT_REWIND_AUDIO;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_REWIND_COMPRESSION].key)) {
		i = FE_OPT_REWIND_COMPRESSION;
	} else if (exactMatch(key, config.frontend.options[FE_OPT_REWIND_COMPRESSION_ACCEL].key)) {
		i = FE_OPT_REWIND_COMPRESSION_ACCEL;
	}
	if (i == -1)
		return;
	Option* option = &config.frontend.options[i];
	option->value = value;
	if (i == FE_OPT_REWIND_ENABLE || i == FE_OPT_REWIND_BUFFER || i == FE_OPT_REWIND_GRANULARITY || i == FE_OPT_REWIND_AUDIO || i == FE_OPT_REWIND_COMPRESSION || i == FE_OPT_REWIND_COMPRESSION_ACCEL) {
		const char* sval = option->values && option->values[value] ? option->values[value] : "0";
		int parsed = 0;
		if (i == FE_OPT_REWIND_ENABLE || i == FE_OPT_REWIND_AUDIO || i == FE_OPT_REWIND_COMPRESSION) {
			// use option index (Off/On)
			parsed = value;
		} else {
			parsed = strtol(sval, NULL, 10);
		}
		switch (i) {
		case FE_OPT_REWIND_ENABLE:
			rewind_cfg_enable = parsed;
			break;
		case FE_OPT_REWIND_BUFFER:
			rewind_cfg_buffer_mb = parsed;
			break;
		case FE_OPT_REWIND_GRANULARITY:
			rewind_cfg_granularity = parsed;
			break;
		case FE_OPT_REWIND_AUDIO:
			rewind_cfg_audio = parsed;
			break;
		case FE_OPT_REWIND_COMPRESSION:
			rewind_cfg_compress = parsed;
			break;
		case FE_OPT_REWIND_COMPRESSION_ACCEL:
			rewind_cfg_lz4_acceleration = parsed;
			break;
		}
		// Defer Rewind_init until after the explicit init in main(): early config
		// reads happen before the core can serialize, and gating on the flag (not
		// core.initialized) keeps startup reads from allocating the rewind buffers
		// once per rewind key
		if (rewind_init_ready) {
			Rewind_init(core.serialize_size ? core.serialize_size() : 0);
		}
		if (i == FE_OPT_REWIND_ENABLE) {
			// ensure runtime toggles don't linger when enabling/disabling feature
			rewind_toggle = 0;
			rewind_pressed = 0;
			Rewind_sync_encode_state();
			rewinding = 0;
			ff_paused_by_rewind_hold = 0;
		}
	}
}

// CONFIG_WRITE_ALL/CONFIG_WRITE_GAME live in ma_internal.h
void Config_getPath(char* filename, int override) {
	// filename is a MAX_PATH buffer in every caller
	char device_tag[64] = {0};
	if (config.device_tag)
		snprintf(device_tag, sizeof(device_tag), "-%s", config.device_tag);
	if (override)
		snprintf(filename, MAX_PATH, "%s/%s%s.cfg", core.config_dir, game.alt_name, device_tag);
	else
		snprintf(filename, MAX_PATH, "%s/minarch%s.cfg", core.config_dir, device_tag);
}
static int Config_isShortcut(const char* name) {
	return EmuShortcuts_find(name) >= 0;
}
static int Config_parseDefaultBinds(const char* cfg, int count) {
	return Config_parseBinds(cfg, count, RETRO_BUTTON_COUNT, core_button_mapping, button_label_mapping,
							 Config_isShortcut);
}
void Config_init(void) {
	if ((!config.default_cfg && !config.device_default_cfg) || config.initialized)
		return;

	int count = Config_parseDefaultBinds(config.default_cfg, 0);
	count = Config_parseDefaultBinds(config.device_default_cfg, count);
	if (count < RETRO_BUTTON_COUNT)
		core_button_mapping[count].name = NULL;

	// populate shader presets: None (no shaders) first, then the Shaders folder's presets
	int preset_filecount;
	char shaders_folder[MAX_PATH];
	snprintf(shaders_folder, sizeof(shaders_folder), "%s/Shaders", SDCARD_PATH);
	char** preset_filelist = list_files_in_folder(shaders_folder, &preset_filecount, "None", ".cfg");
	config.shaders.options[SH_SHADERS_PRESET].values = preset_filelist;
	// shown by name: the file names without ".cfg" (the values stay the file names the config saves)
	char** preset_labels = NULL;
	if (preset_filelist) {
		preset_labels = calloc((size_t)preset_filecount + 1, sizeof(char*));
		for (int k = 0; preset_labels && k < preset_filecount && preset_filelist[k]; k++) {
			preset_labels[k] = strdup(preset_filelist[k]);
			char* dot = preset_labels[k] ? strrchr(preset_labels[k], '.') : NULL;
			if (dot && strcasecmp(dot, ".cfg") == 0)
				*dot = '\0';
		}
	}
	config.shaders.options[SH_SHADERS_PRESET].labels = preset_labels ? preset_labels : preset_filelist;

	// populate shader options
	// TODO: None option?
	// TODO: Why do we do this twice? (see OptionShaders_openMenu)
	int filecount;
	char shaders_glsl_dir[MAX_PATH];
	snprintf(shaders_glsl_dir, sizeof(shaders_glsl_dir), "%s/Shaders/glsl", SDCARD_PATH);
	char** filelist = list_files_in_folder(shaders_glsl_dir, &filecount, NULL, NULL);

	config.shaders.options[SH_SHADER1].values = filelist;
	config.shaders.options[SH_SHADER1].labels = filelist;

	config.shaders.options[SH_SHADER2].values = filelist;
	config.shaders.options[SH_SHADER2].labels = filelist;

	config.shaders.options[SH_SHADER3].values = filelist;
	config.shaders.options[SH_SHADER3].labels = filelist;

	char overlaypath[MAX_PATH];
	snprintf(overlaypath, sizeof(overlaypath), "%s/Overlays/%s", SDCARD_PATH, core.tag);
	char** overlaylist = list_files_in_folder(overlaypath, &filecount, "None", NULL);

	if (overlaylist) {
		config.frontend.options[FE_OPT_OVERLAY].labels = overlaylist;
		config.frontend.options[FE_OPT_OVERLAY].values = overlaylist;
	}
	config.initialized = 1;
}
void Config_quit(void) {
	if (!config.initialized)
		return;
	for (int i = 0; core_button_mapping[i].name; i++) {
		free(core_button_mapping[i].name);
	}
}
static void Config_setGamepadType(int type);
void Config_readOptionsString(char* cfg) {
	if (!cfg)
		return;

	char value[256];
	for (int i = 0; config.frontend.options[i].key; i++) {
		Option* option = &config.frontend.options[i];
		if (!Config_getValue(cfg, option->key, value, &option->lock))
			continue;
		OptionList_setOptionValue(&config.frontend, option->key, value);
		Config_syncFrontend(option->key, option->value);
	}

	int locked = 0;
	if (has_custom_controllers && Config_getValue(cfg, "minarch_gamepad_type", value, &locked)) {
		// An index into gamepad_values[] from a user-editable file: clamp it
		int type = strtol(value, NULL, 0);
		Config_setGamepadType((type >= 0 && type < Config_gamepadTypeCount()) ? type : 0);
		if (locked)
			gamepad_type_locked = 1;
	}

	// Per-pak CPU range (ma_cpu_profile.h). Plain integers in MHz; a user's
	// minarch.cfg may override the pak's default.cfg like any other key.
	if (Config_getValue(cfg, "minarch_cpu_min", value, NULL))
		cpu_profile_min_mhz = atoi(value);
	if (Config_getValue(cfg, "minarch_cpu_max", value, NULL))
		cpu_profile_max_mhz = atoi(value);
	if (Config_getValue(cfg, "minarch_cpu_affinity", value, NULL))
		cpu_profile_affinity = CpuProfile_parseAffinity(value);
	// Per-pak face-button positions (ma_input.h)
	if (Config_getValue(cfg, "minarch_face_buttons", value, NULL))
		input_positional_faces = strcmp(value, "positional") == 0;
	// Per-pak left stick as D-pad (ma_input.h)
	if (Config_getValue(cfg, "minarch_stick_dpad", value, NULL))
		input_stick_dpad = strcmp(value, "off") != 0;
	for (int i = 0; config.core.options && config.core.options[i].key; i++) { // NULL: core has no options
		Option* option = &config.core.options[i];
		if (!Config_getValue(cfg, option->key, value, &option->lock))
			continue;
		OptionList_setOptionValue(&config.core, option->key, value);
	}
	for (int i = 0; config.shaders.options[i].key; i++) {
		Option* option = &config.shaders.options[i];
		if (!Config_getValue(cfg, option->key, value, &option->lock))
			continue;
		OptionList_setOptionValue(&config.shaders, option->key, value);
	}
	for (int y = 0; y < config.shaders.options[SH_NROFSHADERS].value; y++) {
		if (config.shaderpragmas[y].count > 0) {
			for (int i = 0; config.shaderpragmas[y].options[i].key; i++) {
				Option* option = &config.shaderpragmas[y].options[i];
				if (!Config_getValue(cfg, option->key, value, &option->lock))
					continue;
				OptionList_setOptionValue(&config.shaderpragmas[y], option->key, value);
			}
		}
	}
}
static void Config_readControlsString(char* cfg) {
	if (!cfg)
		return;

	char key[256];
	char value[256];
	char* tmp;
	for (int i = 0; config.controls[i].name; i++) {
		ButtonMapping* mapping = &config.controls[i];
		snprintf(key, sizeof(key), "bind %s", mapping->name); // name can be a core-supplied descriptor
		sprintf(value, "NONE");

		if (!Config_getValue(cfg, key, value, NULL))
			continue;
		if ((tmp = strrchr(value, ':')))
			*tmp = '\0'; // this is a binding artifact in default.cfg, ignore

		int id = -1;
		for (int j = 0; button_labels[j]; j++) {
			if (!strcmp(button_labels[j], value)) {
				id = j - 1;
				break;
			}
		}

		int mod = 0;
		if (id >= LOCAL_BUTTON_COUNT) {
			id -= LOCAL_BUTTON_COUNT;
			mod = 1;
		}

		mapping->local = id;
		mapping->mod = mod;
	}
}
void Config_load(void) {
	config.released = 0;
	config.device_tag = getenv("DEVICE");

	char system_path[MAX_PATH];
	snprintf(system_path, sizeof(system_path), "%s/system.cfg", SYSTEM_PATH);

	char device_system_path[MAX_PATH] = {0};
	if (config.device_tag)
		snprintf(device_system_path, sizeof(device_system_path), "%s/system-%s.cfg", SYSTEM_PATH, config.device_tag);

	config.system_cfg = exists(system_path) ? allocFile(system_path) : NULL;
	config.device_system_cfg = (config.device_tag && exists(device_system_path))
								   ? allocFile(device_system_path)
								   : NULL;

	char default_path[MAX_PATH];
	getEmuPath((char*)core.tag, default_path);
	char* tmp = strrchr(default_path, '/');
	strcpy(tmp, "/default.cfg");

	char device_default_path[MAX_PATH] = {0};
	if (config.device_tag) {
		getEmuPath((char*)core.tag, device_default_path);
		tmp = strrchr(device_default_path, '/');
		char filename[64];
		snprintf(filename, sizeof(filename), "/default-%s.cfg", config.device_tag); // DEVICE env value, unbounded
		strcpy(tmp, filename);
	}

	config.default_cfg = exists(default_path) ? allocFile(default_path) : NULL;
	config.device_default_cfg = (config.device_tag && exists(device_default_path))
									? allocFile(device_default_path)
									: NULL;

	// Per-game shipped presets: <pak>/presets.cfg (+ optional presets-<DEVICE>.cfg),
	// matched by canonical game/disc ID extracted from the ROM image.
	if (!config.game_id[0]) {
		const char* rom_for_id = game.tmp_path[0] ? game.tmp_path : game.path;
		if (GamePreset_detectId(rom_for_id, core.tag, config.game_id, sizeof(config.game_id)))
			LOG_info("Config: detected game ID %s\n", config.game_id);
	}
	config.preset_cfg = NULL;
	config.device_preset_cfg = NULL;
	if (config.game_id[0]) {
		char preset_path[MAX_PATH];
		getEmuPath((char*)core.tag, preset_path);
		tmp = strrchr(preset_path, '/');
		strcpy(tmp, "/presets.cfg");
		if (exists(preset_path)) {
			char* raw = allocFile(preset_path);
			if (raw) {
				config.preset_cfg = GamePreset_extract(raw, config.game_id);
				free(raw);
			}
		}
		if (config.device_tag) {
			char device_preset_path[MAX_PATH];
			getEmuPath((char*)core.tag, device_preset_path);
			tmp = strrchr(device_preset_path, '/');
			char filename[64];
			snprintf(filename, sizeof(filename), "/presets-%s.cfg", config.device_tag);
			strcpy(tmp, filename);
			if (exists(device_preset_path)) {
				char* raw = allocFile(device_preset_path);
				if (raw) {
					config.device_preset_cfg = GamePreset_extract(raw, config.game_id);
					free(raw);
				}
			}
		}
		if (config.preset_cfg || config.device_preset_cfg)
			LOG_info("Config: applied per-game preset for %s\n", config.game_id);
	}

	char path[MAX_PATH];
	config.loaded = CONFIG_NONE;
	int override = 0;
	Config_getPath(path, CONFIG_WRITE_GAME);
	if (exists(path))
		override = 1;
	if (!override)
		Config_getPath(path, CONFIG_WRITE_ALL);

	config.user_cfg = allocFile(path);
	if (!config.user_cfg)
		return;

	config.loaded = override ? CONFIG_GAME : CONFIG_CONSOLE;
}
void Config_free(void) {
	// NULL the pointers: cores can re-register options after startup, which
	// re-runs Config_readOptions over these buffers
	if (config.system_cfg)
		free(config.system_cfg);
	config.system_cfg = NULL;
	if (config.device_system_cfg)
		free(config.device_system_cfg);
	config.device_system_cfg = NULL;
	if (config.default_cfg)
		free(config.default_cfg);
	config.default_cfg = NULL;
	if (config.device_default_cfg)
		free(config.device_default_cfg);
	config.device_default_cfg = NULL;
	if (config.preset_cfg)
		free(config.preset_cfg);
	config.preset_cfg = NULL;
	if (config.device_preset_cfg)
		free(config.device_preset_cfg);
	config.device_preset_cfg = NULL;
	if (config.user_cfg)
		free(config.user_cfg);
	config.user_cfg = NULL;
	config.released = 1;
}
// Netplay pads: a lockstep session gives the game the same pad on every device,
// so a game that probes the pad takes one path on both sides; a 6-button probe
// against a 3-button pad desyncs (SF2' SCE, MK3, Comix Zone) and the state-size
// check can't catch it. A Mega Drive / Sega CD / 32X session whose two sides
// traded their Controller Type (pad=) plays the host's on both ports. Any other
// session plays the fixed pad: picodrive's 3-button (Controller "3-Button", the
// RETRO_DEVICE_JOYPAD it takes as its 3BTN), genesis_plus_gx's Auto (JOYPAD, the
// core's pick from the cart header). NX Redux Mobile does the same
// (NetplayPads.kt). Single player keeps the user's choice, and Config_write
// saves that choice, not the forced one.
static int np_gamepad_user = -1; // the user's Controller while a session forces one

void Config_useMegaDrivePads(unsigned six_button_id) {
	static char six_id[12];
	snprintf(six_id, sizeof(six_id), "%u", six_button_id);
	gamepad_labels[0] = "3-Button";
	gamepad_labels[1] = "6-Button";
	gamepad_values[0] = "1"; // RETRO_DEVICE_JOYPAD: picodrive's 3-button pad
	gamepad_values[1] = six_id;
	gamepad_digital = 1;
	has_custom_controllers = 1;
}
void Config_useGenesisPads(unsigned three_button_id, unsigned six_button_id) {
	static char three_id[12];
	static char six_id[12];
	snprintf(three_id, sizeof(three_id), "%u", three_button_id);
	snprintf(six_id, sizeof(six_id), "%u", six_button_id);
	gamepad_labels[0] = "Auto";
	gamepad_labels[1] = "3-Button";
	gamepad_labels[2] = "6-Button";
	gamepad_values[0] = "1"; // RETRO_DEVICE_JOYPAD: the core picks 3 or 6 from the cart header
	gamepad_values[1] = three_id;
	gamepad_values[2] = six_id;
	gamepad_digital = 1;
	has_custom_controllers = 1;
}
int Config_gamepadRowShown(void) {
	return has_custom_controllers && !gamepad_type_locked && np_gamepad_user < 0;
}
static void Config_setGamepadType(int type) {
	gamepad_type = type;
	int device = strtol(gamepad_values[type], NULL, 0);
	core.set_controller_port_device(0, device);
	core.set_controller_port_device(1, device); // player 2 (netplay) gets the same pad
}

// Session option: a netplay joiner runs the host's link mode (gpsp_serial) for
// the session only, as NX Redux Mobile does (NetplayLinkOptions.forSession).
// Its own choice stays in its cfg, so the next launch is back on it.
static char session_key[64];
static char session_value[64];
static int session_user_value = -1; // the user's value of session_key while forced

// 1 + the user's value of each netplay_core_rules.c forced option, by its index
// there; 0 while that option is not forced
#define NP_FORCED_MAX 32
static int np_forced_user[NP_FORCED_MAX];

// The value Config_write saves for `option`: the user's own while a session
// forces it; -1 for a locked option, whose value belongs to its pak
static int Config_writeValue(Option* option) {
	if (session_user_value >= 0 && exactMatch(option->key, session_key))
		return session_user_value;
	size_t n = 0;
	const NetplayForcedOption* forced = NetplayRules_forcedOptions(core.name, &n);
	for (size_t i = 0; i < n && i < NP_FORCED_MAX; i++)
		if (np_forced_user[i] && exactMatch(option->key, (char*)forced[i].key))
			return np_forced_user[i] - 1;
	return option->lock ? -1 : option->value;
}
void Config_setSessionOption(const char* key, const char* value) {
	Option* option = OptionList_getOption(&config.core, key);
	if (!option)
		return;
	if (session_user_value < 0 || !exactMatch(session_key, (char*)key)) {
		snprintf(session_key, sizeof(session_key), "%s", key);
		session_user_value = option->value;
	}
	snprintf(session_value, sizeof(session_value), "%s", value);
	LOG_info("Netplay: %s = %s for the session (user: %s)\n", key, value,
			 option->values[session_user_value]);
	OptionList_setOptionValue(&config.core, key, value);
	option->lock = 1; // hidden from the menu: a change would need a reload and break the link
}
static void Config_forceSessionOption(void) {
	if (session_user_value < 0)
		return;
	Option* option = OptionList_getOption(&config.core, session_key);
	if (!option)
		return;
	// session_user_value stays as Config_setSessionOption recorded it: a re-read
	// leaves the forced value on a key no cfg names
	OptionList_setOptionValue(&config.core, session_key, session_value);
	option->lock = 1;
}
// Restore Defaults during a session: the defaults become the user's choice that
// Config_write saves, and the forced values stay on (the running core has them)
static void Config_restoreNetplayValues(void) {
	if (np_gamepad_user >= 0)
		np_gamepad_user = 0;
	Option* option = session_user_value >= 0 ? OptionList_getOption(&config.core, session_key) : NULL;
	if (option) {
		session_user_value = option->default_value;
		OptionList_setOptionValue(&config.core, session_key, session_value);
	}
	size_t n = 0;
	const NetplayForcedOption* forced = NetplayRules_forcedOptions(core.name, &n);
	for (size_t i = 0; i < n && i < NP_FORCED_MAX; i++) {
		option = np_forced_user[i] ? OptionList_getOption(&config.core, forced[i].key) : NULL;
		if (!option)
			continue;
		np_forced_user[i] = option->default_value + 1;
		OptionList_setOptionValue(&config.core, forced[i].key, forced[i].value);
	}
}
// A session's Controller row for "auto"/"3"/"6" on this core; -1 when it has none.
static int Config_sessionPadType(const char* pad) {
	int picodrive = exactMatch((char*)core.name, "picodrive");
	if (exactMatch((char*)pad, "6"))
		return picodrive ? 1 : 2;
	if (exactMatch((char*)pad, "3"))
		return picodrive ? 0 : 1;
	// picodrive has no Auto: NX Redux Mobile's host settles it into 3 or 6
	return picodrive ? -1 : 0;
}
// netplay: the session's pad on both ports (see np_gamepad_user)
static void Config_forceNetplayPads(void) {
	const char* role = getenv("NETPLAY_ROLE"); // a wizard-launched session (minarch's boot-time engine)
	if (!role || !role[0] || !has_custom_controllers)
		return;
	if (!exactMatch((char*)core.name, "picodrive") && !exactMatch((char*)core.name, "genesis_plus_gx"))
		return;
	int type = 0;
	char pad[8];
	if (WizCaps_sessionPad(exactMatch((char*)role, "host"), getenv("NETPLAY_CAPS"), getenv("NETPLAY_PEER_CAPS"), pad,
						   sizeof(pad))) {
		int host_type = Config_sessionPadType(pad);
		if (host_type >= 0)
			type = host_type;
		else
			LOG_info("Netplay pads: the host's pad=%s has no row here; fixed pad\n", pad);
	}
	// the user's choice is what this read just left, when it read the user's cfg
	if (config.user_cfg || np_gamepad_user < 0) {
		if (gamepad_type != type)
			LOG_info("Netplay pads: Controller = %s for the session (user: %s)\n", gamepad_labels[type],
					 gamepad_labels[gamepad_type]);
		np_gamepad_user = gamepad_type;
	}
	Config_setGamepadType(type);
}

// netplay: the core's session options (netplay_core_rules.c), locked; Config_write
// keeps saving the user's values (np_forced_user)
static void Config_forceNetplayOptions(void) {
	const char* role = getenv("NETPLAY_ROLE");
	if (!role || !role[0])
		return;
	size_t n = 0;
	const NetplayForcedOption* forced = NetplayRules_forcedOptions(core.name, &n);
	for (size_t i = 0; i < n; i++) {
		Option* option = OptionList_getOption(&config.core, forced[i].key);
		if (!option)
			continue;
		// recorded once: a re-read leaves the forced value on a key no cfg names,
		// and the user cannot change a forced option (Restore Defaults resets it)
		static int untracked_logged = 0;
		if (i >= NP_FORCED_MAX) {
			if (!untracked_logged++)
				LOG_warn("Netplay: more than %d forced options; Save drops the rest\n", NP_FORCED_MAX);
		} else if (!np_forced_user[i])
			np_forced_user[i] = option->value + 1;
		OptionList_setOptionValue(&config.core, forced[i].key, forced[i].value);
		option->lock = 1;
	}
}

// Apply a (base, device-override) cfg pair as one tier: keys absent from
// dev_cfg inherit both value and lock from base_cfg, while a key explicitly set
// without '-' in dev_cfg unlocks a base_cfg '-' lock (e.g. VB.pak unlocking
// vb_right_analog_to_digital on brickpro). Earlier tiers' locks remain sticky.
static void Config_readOptionListTier(OptionList* list, const char* base_cfg, const char* dev_cfg, bool sync_fe) {
	if (!list->options)
		return;
	char value[256];
	for (int i = 0; list->options[i].key; i++) {
		Option* option = &list->options[i];
		int tier_lock = 0;
		bool matched = false;
		if (base_cfg && Config_getValue(base_cfg, option->key, value, &tier_lock)) {
			OptionList_setOptionValue(list, option->key, value);
			matched = true;
		}
		int dev_lock = 0;
		if (dev_cfg && Config_getValue(dev_cfg, option->key, value, &dev_lock)) {
			OptionList_setOptionValue(list, option->key, value);
			tier_lock = dev_lock;
			matched = true;
		}
		if (matched) {
			if (tier_lock)
				option->lock = 1;
			if (sync_fe)
				Config_syncFrontend(option->key, option->value);
		}
	}
}
static void Config_readTierScalarExtras(const char* base_cfg, const char* dev_cfg) {
	char value[256];
	const char* layers[2] = {base_cfg, dev_cfg};
	int gp_tier_lock = 0;
	bool gp_seen = false;
	for (int l = 0; l < 2; l++) {
		const char* cfg = layers[l];
		if (!cfg)
			continue;
		int locked = 0;
		if (has_custom_controllers && Config_getValue(cfg, "minarch_gamepad_type", value, &locked)) {
			int type = strtol(value, NULL, 0);
			Config_setGamepadType((type >= 0 && type < Config_gamepadTypeCount()) ? type : 0);
			gp_tier_lock = locked;
			gp_seen = true;
		}
		if (Config_getValue(cfg, "minarch_cpu_min", value, NULL))
			cpu_profile_min_mhz = atoi(value);
		if (Config_getValue(cfg, "minarch_cpu_max", value, NULL))
			cpu_profile_max_mhz = atoi(value);
		if (Config_getValue(cfg, "minarch_cpu_affinity", value, NULL))
			cpu_profile_affinity = CpuProfile_parseAffinity(value);
		if (Config_getValue(cfg, "minarch_face_buttons", value, NULL))
			input_positional_faces = strcmp(value, "positional") == 0;
		if (Config_getValue(cfg, "minarch_stick_dpad", value, NULL))
			input_stick_dpad = strcmp(value, "off") != 0;
	}
	if (gp_seen && gp_tier_lock)
		gamepad_type_locked = 1;
}
static void Config_readTierOptions(char* base_cfg, char* dev_cfg) {
	if (!base_cfg && !dev_cfg)
		return;
	Config_readOptionListTier(&config.frontend, base_cfg, dev_cfg, true);
	Config_readTierScalarExtras(base_cfg, dev_cfg);
	Config_readOptionListTier(&config.core, base_cfg, dev_cfg, false);
	Config_readOptionListTier(&config.shaders, base_cfg, dev_cfg, false);
	for (int y = 0; y < config.shaders.options[SH_NROFSHADERS].value; y++) {
		if (config.shaderpragmas[y].count > 0)
			Config_readOptionListTier(&config.shaderpragmas[y], base_cfg, dev_cfg, false);
	}
}
void Config_readOptions(void) {
	Config_readTierOptions(config.system_cfg, config.device_system_cfg);
	Config_readTierOptions(config.default_cfg, config.device_default_cfg);
	if (config.loaded == CONFIG_CONSOLE)
		Config_readOptionsString(config.user_cfg);
	Config_readTierOptions(config.preset_cfg, config.device_preset_cfg);
	if (config.loaded == CONFIG_GAME)
		Config_readOptionsString(config.user_cfg);
	Config_forceNetplayPads(); // after the user's cfg: a session overrides it
	Config_forceNetplayOptions();
	Config_forceSessionOption();
}
void Config_reapplyOptions(void) {
	// Cores can re-register their option list mid-game (eg. after a disc
	// swap); once startup has released the cfg buffers the plain re-read
	// is a no-op and every option silently reverts to its default, so
	// bring the files back for the duration of the read.
	if (config.released) {
		Config_load();
		Config_readOptions();
		Config_free();
	} else {
		Config_readOptions();
	}
}
// Emulator shortcuts: the global file the Settings app writes
// (common/emu_shortcuts.h), with the console/game cfg's own binds (in-game
// Options > Shortcuts, Save Changes) on top. default.cfg binds are ignored.
int shortcut_global[SHORTCUT_COUNT];
int shortcut_override[SHORTCUT_COUNT];
void Config_applyShortcuts(void) {
	int labels[SHORTCUT_COUNT];
	EmuShortcuts_merge(shortcut_global, shortcut_override, labels);
	for (int i = 0; i < SHORTCUT_COUNT; i++)
		EmuShortcuts_fromLabel(labels[i], &config.shortcuts[i].local, &config.shortcuts[i].mod);
}
static void Config_readShortcuts(void) {
	char path[MAX_PATH];
	for (int i = 0; i < SHORTCUT_COUNT; i++) {
		shortcut_global[i] = 0;
		shortcut_override[i] = 0;
	}
	if (EmuShortcuts_getPath(path, sizeof(path), USERDATA_PATH, getenv("DEVICE")))
		EmuShortcuts_read(path, shortcut_global);
	EmuShortcuts_parse(config.user_cfg, shortcut_override);
	Config_applyShortcuts();
}
void Config_readControls(void) {
	Config_readControlsString(config.default_cfg);
	Config_readControlsString(config.device_default_cfg);
	if (config.loaded == CONFIG_CONSOLE)
		Config_readControlsString(config.user_cfg);
	Config_readControlsString(config.preset_cfg);
	Config_readControlsString(config.device_preset_cfg);
	if (config.loaded == CONFIG_GAME)
		Config_readControlsString(config.user_cfg);
	Config_readShortcuts();
}
static void writeOption(FILE* file, Option* option) {
	int count = Option_valueCount(option);
	int value = Config_writeValue(option);
	if (value >= 0 && value < count) {
		fprintf(file, "%s = %s\n", option->key, option->values[value]);
	}
}
int Config_write(int override) {
	char path[MAX_PATH];
	Config_getPath(path, override ? CONFIG_WRITE_GAME : CONFIG_WRITE_ALL);

	// write "<path>.tmp" and rename it over, so a full card or a power cut
	// leaves the old cfg in place
	char tmp[MAX_PATH + 8];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE* file = fopen(tmp, "wb");
	if (!file)
		return -1;

	for (int i = 0; config.frontend.options[i].key; i++) {
		writeOption(file, &config.frontend.options[i]);
	}
	for (int i = 0; config.core.options && config.core.options[i].key; i++) { // NULL: core has no options
		writeOption(file, &config.core.options[i]);
	}
	for (int i = 0; config.shaders.options[i].key; i++) {
		writeOption(file, &config.shaders.options[i]);
	}
	for (int y = 0; y < config.shaders.options[SH_NROFSHADERS].value; y++) {
		for (int i = 0; config.shaderpragmas[y].options[i].key; i++) {
			writeOption(file, &config.shaderpragmas[y].options[i]);
		}
	}

	if (has_custom_controllers && !gamepad_type_locked)
		fprintf(file, "%s = %i\n", "minarch_gamepad_type", np_gamepad_user >= 0 ? np_gamepad_user : gamepad_type);

	for (int i = 0; config.controls[i].name; i++) {
		ButtonMapping* mapping = &config.controls[i];
		int j = mapping->local + 1;
		if (mapping->mod)
			j += LOCAL_BUTTON_COUNT;
		fprintf(file, "bind %s = %s\n", mapping->name, button_labels[j]);
	}
	// only the shortcuts set for this console/game; the rest follow the global file
	for (int i = 0; i < SHORTCUT_COUNT; i++)
		if (shortcut_override[i] > 0 && shortcut_override[i] < SHORTCUT_LABEL_COUNT)
			fprintf(file, "bind %s = %s\n", shortcut_names[i], button_labels[shortcut_override[i]]);

	// on the card before the rename, or a power cut can leave an empty cfg (vfat)
	int ok = !ferror(file) && fflush(file) == 0 && fsync(fileno(file)) == 0;
	if (fclose(file) != 0)
		ok = 0;
	if (ok && rename(tmp, path) != 0)
		ok = 0;
	if (!ok) {
		remove(tmp);
		return -1;
	}
	// a console save replaces the game cfg only once it is on the card
	if (!override && config.loaded == CONFIG_GAME) {
		Config_getPath(path, CONFIG_WRITE_GAME);
		unlink(path);
	}
	config.loaded = override ? CONFIG_GAME : CONFIG_CONSOLE;
	sync();
	return 0;
}
void Config_restore(void) {
	if (config.loaded != CONFIG_NONE) {
		char path[MAX_PATH];
		Config_getPath(path, config.loaded == CONFIG_GAME);
		unlink(path);
	}
	config.loaded = CONFIG_NONE;

	for (int i = 0; config.frontend.options[i].key; i++) {
		Option* option = &config.frontend.options[i];
		option->value = option->default_value;
		option->lock = 0;
		Config_syncFrontend(option->key, option->value);
	}
	for (int i = 0; config.core.options && config.core.options[i].key; i++) { // NULL: core has no options
		Option* option = &config.core.options[i];
		option->value = option->default_value;
		option->lock = 0;
	}
	Config_restoreNetplayValues();
	for (int i = 0; config.shaders.options[i].key; i++) {
		Option* option = &config.shaders.options[i];
		option->value = option->default_value;
		option->lock = 0;
	}
	config.core.changed = 1; // let the core know

	if (has_custom_controllers && !gamepad_type_locked)
		Config_setGamepadType(0);

	for (int i = 0; config.controls[i].name; i++) {
		ButtonMapping* mapping = &config.controls[i];
		mapping->local = mapping->default_;
		mapping->mod = 0;
	}
	// startup's order: the shaders load their own parameter defaults, which the
	// second read then overrides from the cfgs
	Config_load();
	Config_readOptions();
	initShaders();
	Config_readOptions();
	applyShaderSettings();
	Config_readControls();
	Config_free();

	renderer.dst_p = 0;
}
