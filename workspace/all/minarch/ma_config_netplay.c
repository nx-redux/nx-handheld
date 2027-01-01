// What a netplay session forces over the user's cfg: the pads and the core options both sides must share.

#include "ma_internal.h"
#include "ma_config_netplay.h"
#include "ma_config.h"
#include "ma_options.h"
#include "ma_option_list.h"
#include "netplay_core_rules.h"
#include "gblink.h" // GBLINK_OPTION_PREFIX
#include "utils.h"
#include "wiz_caps.h" // WizCaps_sessionPad

// Netplay pads: a lockstep session gives the game the same pad on every device,
// so a game that probes the pad takes one path on both sides; a 6-button probe
// against a 3-button pad desyncs (SF2' SCE, MK3, Comix Zone) and the state-size
// check can't catch it. A Mega Drive / Sega CD / 32X session whose two sides
// traded their Controller Type (pad=) plays the host's on both ports. Any other
// session plays the fixed pad: picodrive's 3-button (Controller "3-Button", the
// RETRO_DEVICE_JOYPAD it takes as its 3BTN), genesis_plus_gx's Auto (JOYPAD, the
// core's pick from the cart header), DualShock on PlayStation. NX Redux Mobile does the same
// (NetplayPads.kt). Single player keeps the user's choice, and Config_write
// saves that choice, not the forced one.
int np_gamepad_user = -1; // the user's Controller while a session forces one

// Session option: a netplay joiner runs the host's link mode (gpsp_serial) for
// the session only, as NX Redux Mobile does (NetplayLinkOptions.forSession).
// Its own choice stays in its cfg, so the next launch is back on it.
static char session_key[64];
static char session_value[64];
static int session_user_value = -1; // the user's value of session_key while forced

// The player's own value of each option a lockstep session fixes (netplay_core_rules.c), by key: a core can register
// its options again in the middle of a game.
typedef struct {
	char* key;
	int user;
	int lock; // the pak's own lock, not the session's
} ForcedOption;
static ForcedOption* np_forced;
static int np_forced_count;

static ForcedOption* Config_findForced(const char* key) {
	for (int i = 0; i < np_forced_count; i++)
		if (strcmp(np_forced[i].key, key) == 0)
			return &np_forced[i];
	return NULL;
}

// Saved by an older version, or by hand: a cfg's "Not Connected" would cut the session at its first frame, and a
// "Network Client" would dial out in every plain launch.
bool Config_isLinkOption(const char* key) {
	return prefixMatch(GBLINK_OPTION_PREFIX, (char*)key);
}

// The value Config_write saves for `option`: the user's own while a session
// forces it; -1 for one that is not saved: a locked option, whose value belongs
// to its pak, or a session's link option
int Config_writeValue(Option* option) {
	if (Config_isLinkOption(option->key))
		return -1;
	if (session_user_value >= 0 && exactMatch(option->key, session_key))
		return session_user_value;
	ForcedOption* forced = Config_findForced(option->key);
	if (forced)
		return forced->lock ? -1 : forced->user;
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
void Config_forceSessionOption(void) {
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
void Config_restoreNetplayValues(void) {
	if (np_gamepad_user >= 0)
		np_gamepad_user = 0;
	Option* option = session_user_value >= 0 ? OptionList_getOption(&config.core, session_key) : NULL;
	if (option) {
		session_user_value = option->default_value;
		OptionList_setOptionValue(&config.core, session_key, session_value);
	}
	for (int i = 0; i < np_forced_count; i++) {
		option = OptionList_getOption(&config.core, np_forced[i].key);
		if (option) {
			np_forced[i].user = option->default_value;
			np_forced[i].lock = 0; // the read that follows puts the pak's back
		}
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
void Config_forceNetplayPads(void) {
	const char* role = getenv("NETPLAY_ROLE"); // a wizard-launched session (minarch's boot-time engine)
	if (!role || !role[0] || !has_custom_controllers)
		return;
	bool playstation = exactMatch((char*)core.name, "pcsx_rearmed") || exactMatch((char*)core.name, "swanstation");
	if (!playstation && !exactMatch((char*)core.name, "picodrive") && !exactMatch((char*)core.name, "genesis_plus_gx"))
		return;
	int type = playstation ? 1 : 0; // DualShock, the paks' own default: a game reads the pad's ID
	char pad[8];
	if (!playstation && WizCaps_sessionPad(exactMatch((char*)role, "host"), getenv("NETPLAY_CAPS"), getenv("NETPLAY_PEER_CAPS"), pad,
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

// Before the cfgs are read: the options go back to the player's values, so what the
// read leaves is again the player's choice, also for a key no cfg names.
void Config_releaseNetplayOptions(void) {
	for (int i = 0; i < np_forced_count; i++) {
		Option* option = OptionList_getOption(&config.core, np_forced[i].key);
		if (option && np_forced[i].user < Option_valueCount(option)) {
			option->value = np_forced[i].user;
			option->lock = np_forced[i].lock;
		}
	}
}

// netplay: the core's session options (netplay_core_rules.c), locked; Config_write
// keeps saving the player's values (np_forced)
void Config_forceNetplayOptions(void) {
	const char* role = getenv("NETPLAY_ROLE");
	if (!role || !role[0] || !config.core.options)
		return;
	const char* saves = getenv("NETPLAY_SAVES_DIR");
	bool joiner = saves && saves[0];
	for (Option* option = config.core.options; option->key; option++) {
		const char* value;
		if (!NetplayRules_forcedOption(core.name, option->key, joiner, &value))
			continue;
		ForcedOption* forced = Config_findForced(option->key);
		if (!forced) {
			ForcedOption* grown = realloc(np_forced, (np_forced_count + 1) * sizeof(*np_forced));
			char* key = strdup(option->key);
			if (grown)
				np_forced = grown;
			if (!grown || !key) {
				free(key);
				continue;
			}
			forced = &np_forced[np_forced_count++];
			forced->key = key;
		}
		forced->user = option->value;
		forced->lock = option->lock;
		if (value && Option_getValueIndex(option, value) < 0)
			LOG_error("Netplay: %s has no value %s, the players may differ\n", option->key, value);
		OptionList_setOptionValue(&config.core, option->key, value ? value : option->values[option->default_value]);
		if (option->value != forced->user)
			LOG_info("Netplay: %s = %s for the session (user: %s)\n", option->key, option->values[option->value],
					 option->values[forced->user]);
		option->lock = 1;
	}
}
