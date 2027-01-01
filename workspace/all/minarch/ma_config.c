#include <strings.h>

#include "ma_internal.h"
#include "utils.h"
#include "ma_config.h"
#include "ma_config_netplay.h"
#include "ma_input.h"
#include "ma_options.h"
#include "ma_rewind.h"
#include "ma_shaders.h"
#include "ma_cpu_profile.h"
#include "minarch_cfg.h"
#include "game_preset.h"

// The core's Controller rows: a cfg's minarch_gamepad_type indexes them
static int Config_gamepadTypeCount(void) {
	int count = 0;
	while (gamepad_labels[count])
		count++;
	return count;
}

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
		// or the full range when the pak ships none.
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
			while (overlayList[count])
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

void Config_getPath(char* filename, int override) {
	// filename is a MAX_PATH buffer in every caller
	(void)MinarchCfg_userPath(core.config_dir, override ? game.alt_name : NULL,
							  config.device_tag, filename, MAX_PATH);
}
static int Config_isShortcut(const char* name) {
	return EmuShortcuts_find(name) >= 0;
}
static int Config_parseDefaultBinds(const char* cfg, int count) {
	return Config_parseBinds(cfg, count, RETRO_BUTTON_COUNT, core_button_mapping, button_label_mapping,
							 Config_isShortcut);
}
void Config_init(void) {
	if (config.initialized)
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

		if (!MinarchCfg_getValue(cfg, key, value, sizeof(value), NULL))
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
	config.device_tag = (char*)MinarchCfg_deviceTag();
	if (exactMatch(config.device_tag, "brickpro")) {
		config.frontend.options[FE_OPT_AMBIENT].values = ambient_labels_brickpro;
		config.frontend.options[FE_OPT_AMBIENT].labels = ambient_labels_brickpro;
	}

	MinarchCfgTier sys_tier = {0};
	MinarchCfgTier_loadDir(&sys_tier, SYSTEM_PATH, "system", config.device_tag);
	config.system_cfg = sys_tier.base;
	config.device_system_cfg = sys_tier.dev;

	char pak_dir[MAX_PATH];
	getEmuPath((char*)core.tag, pak_dir);
	char* tmp = strrchr(pak_dir, '/');
	if (tmp)
		*tmp = '\0';

	MinarchCfgTier def_tier = {0};
	MinarchCfgTier_loadDir(&def_tier, pak_dir, "default", config.device_tag);
	config.default_cfg = def_tier.base;
	config.device_default_cfg = def_tier.dev;

	// Per-game shipped presets: <pak>/presets.cfg (+ optional presets-<DEVICE>.cfg),
	// matched by canonical game/disc ID extracted from the ROM image.
	if (!config.game_id[0]) {
		const char* rom_for_id = game.tmp_path[0] ? game.tmp_path : game.path;
		if (GamePreset_detectId(rom_for_id, core.tag, config.game_id, sizeof(config.game_id)))
			LOG_info("Config: detected game ID %s\n", config.game_id);
	}
	if (config.game_id[0]) {
		MinarchCfgTier preset_tier = {0};
		MinarchCfgTier_loadDir(&preset_tier, pak_dir, "presets", config.device_tag);
		MinarchCfgTier_extractPreset(&preset_tier, config.game_id);
		config.preset_cfg = preset_tier.base;
		config.device_preset_cfg = preset_tier.dev;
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
	free(config.system_cfg);
	config.system_cfg = NULL;
	free(config.device_system_cfg);
	config.device_system_cfg = NULL;
	free(config.default_cfg);
	config.default_cfg = NULL;
	free(config.device_default_cfg);
	config.device_default_cfg = NULL;
	free(config.preset_cfg);
	config.preset_cfg = NULL;
	free(config.device_preset_cfg);
	config.device_preset_cfg = NULL;
	free(config.user_cfg);
	config.user_cfg = NULL;
	config.released = 1;
}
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
void Config_setGamepadType(int type) {
	gamepad_type = type;
	int device = strtol(gamepad_values[type], NULL, 0);
	core.set_controller_port_device(0, device);
	core.set_controller_port_device(1, device); // player 2 (netplay) gets the same pad
}

// Apply a (base, device-override) cfg pair as one tier: keys absent from
// dev_cfg inherit both value and lock from base_cfg, while a key explicitly set
// without '-' in dev_cfg unlocks a base_cfg '-' lock (e.g. VB.pak unlocking
// vb_right_analog_to_digital on brickpro). Earlier tiers' locks remain sticky.
static void Config_readOptionListTier(OptionList* list, const char* base_cfg, const char* dev_cfg, bool sync_fe) {
	if (!list->options) // the core has no options
		return;
	MinarchCfgTier tier = {.base = (char*)base_cfg, .dev = (char*)dev_cfg};
	char value[256];
	for (int i = 0; list->options[i].key; i++) {
		Option* option = &list->options[i];
		if (Config_isLinkOption(option->key))
			continue;
		bool tier_lock = false;
		if (MinarchCfg_getTierValue(&tier, option->key, value, sizeof(value), &tier_lock)) {
			// The base value first, then the tier's (the device's when it has one): a device value this core
			// build does not know is ignored by the setter, and the base value must then still apply.
			char base_value[256];
			int base_lock = 0;
			if (base_cfg && MinarchCfg_getValue(base_cfg, option->key, base_value, sizeof(base_value), &base_lock))
				OptionList_setOptionValue(list, option->key, base_value);
			OptionList_setOptionValue(list, option->key, value);
			if (tier_lock)
				option->lock = 1;
			if (sync_fe)
				Config_syncFrontend(option->key, option->value);
		}
	}
}
static void Config_readTierScalarExtras(const char* base_cfg, const char* dev_cfg) {
	MinarchCfgTier tier = {.base = (char*)base_cfg, .dev = (char*)dev_cfg};
	char value[256];
	bool gp_tier_lock = false;
	if (has_custom_controllers &&
		MinarchCfg_getTierValue(&tier, "minarch_gamepad_type", value, sizeof(value), &gp_tier_lock)) {
		int type = strtol(value, NULL, 0);
		Config_setGamepadType((type >= 0 && type < Config_gamepadTypeCount()) ? type : 0);
		if (gp_tier_lock)
			gamepad_type_locked = 1;
	}
	if (MinarchCfg_getTierValue(&tier, "minarch_cpu_min", value, sizeof(value), NULL))
		cpu_profile_min_mhz = atoi(value);
	if (MinarchCfg_getTierValue(&tier, "minarch_cpu_max", value, sizeof(value), NULL))
		cpu_profile_max_mhz = atoi(value);
	if (MinarchCfg_getTierValue(&tier, "minarch_cpu_affinity", value, sizeof(value), NULL))
		cpu_profile_affinity = CpuProfile_parseAffinity(value);
	if (MinarchCfg_getTierValue(&tier, "minarch_face_buttons", value, sizeof(value), NULL))
		input_positional_faces = strcmp(value, "positional") == 0;
	if (MinarchCfg_getTierValue(&tier, "minarch_stick_dpad", value, sizeof(value), NULL))
		input_stick_dpad = strcmp(value, "off") != 0;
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
void Config_readOptionsString(char* cfg) {
	Config_readTierOptions(cfg, NULL);
}
void Config_readOptions(void) {
	Config_releaseNetplayOptions();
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
	char tmp[PATH_MAX + 8];
	FILE* file = file_atomic_open(path, tmp, sizeof(tmp));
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
	if (!file_atomic_finish(file, tmp, path, true))
		return -1;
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
