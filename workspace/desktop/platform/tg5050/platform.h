// Desktop build: the real tg5050 platform.h with the SD card at a fixed host path (the
// desktop app points /tmp/nxdesktop/SDCARD at the chosen folder) and keyboard CODE_*
// values. Put -I workspace/desktop/platform/tg5050 before the real platform dir.
// The device platform.h is not edited.
#ifndef NX_DESKTOP_PLATFORM_H
#define NX_DESKTOP_PLATFORM_H

#include "../../../tg5050/platform/platform.h"

#undef SDCARD_PATH
#define SDCARD_PATH "/tmp/nxdesktop/SDCARD"

#include "../desktop_keys.h"

#endif
