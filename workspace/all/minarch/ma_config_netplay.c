// What a netplay session forces over the user's cfg: the pads and the core options both sides must share.

#include "ma_internal.h"
#include "ma_config_netplay.h"
#include "ma_config.h"
#include "ma_options.h"
#include "netplay_core_rules.h"
#include "utils.h"
#include "wiz_caps.h" // WizCaps_sessionPad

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
int np_gamepad_user = -1; // the user's Controller while a session forces one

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
int Config_writeValue(Option* option) {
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
void Config_forceNetplayPads(void) {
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
void Config_forceNetplayOptions(void) {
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
		if (i < NP_FORCED_MAX && !np_forced_user[i])
			np_forced_user[i] = option->value + 1;
		OptionList_setOptionValue(&config.core, forced[i].key, forced[i].value);
		option->lock = 1;
	}
}
