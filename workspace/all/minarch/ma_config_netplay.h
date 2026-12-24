#pragma once

#include "ma_option_types.h"

// What a netplay session forces over the user's cfg, shared with ma_config.c only.

extern int np_gamepad_user; // the user's Controller while a session forces one, else -1
int Config_writeValue(Option* option);
void Config_forceSessionOption(void);
void Config_restoreNetplayValues(void);
void Config_forceNetplayPads(void);
void Config_forceNetplayOptions(void);
