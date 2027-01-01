#pragma once

#include <stdbool.h>

bool environment_callback(unsigned cmd, void* data);
void Environment_beginRun(void); // before every retro_run
// The error a core reported (SET_MESSAGE_EXT) in the same call in which it asked to
// stop, for the player; NULL when it stopped without one, or did not
const char* Environment_stopReason(void);
