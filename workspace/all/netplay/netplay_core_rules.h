#ifndef NETPLAY_CORE_RULES_H
#define NETPLAY_CORE_RULES_H

#include <stdbool.h>

// Per-core rules of a lockstep session beyond input and state, the same on NX Redux Mobile (NetplayCores, NetplayPads)
// so a handheld and a phone run the same emulation. A change here needs the same change there.

// Frames each side runs on its own before the connect-time state sync: mupen64plus-next refuses a state until it ran.
int NetplayRules_presyncFrames(const char* core_name);

// Whether a lockstep session fixes this core option (the user's own value stays in the cfg). *value: what to, or NULL
// for the default the core gives it. joiner: this side plays on a copy of the host's save.
bool NetplayRules_forcedOption(const char* core_name, const char* key, bool joiner, const char** value);

#endif
