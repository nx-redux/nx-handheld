#ifndef __PLATFORM_INTERNAL_H__
#define __PLATFORM_INTERNAL_H__

// Private cross-TU interface shared between workspace/all/common/platform_common.c
// and workspace/<platform>/platform/platform.c (tg5040, tg5050).

#include <sched.h>
#include <stdbool.h>
#include <stddef.h>

#include "defines.h"
#include "api.h"

// Zone display name paired with the sysfs node suffix it drives
// (/sys/class/led_anim/*_<filename>).
typedef struct {
	const char* name;
	const char* filename;
} LedZone;

// Shared 3-zone Smart Pro / Smart Pro S table.
extern const LedZone plat_led_zones_smartpro[3];

// Per-platform hooks implemented by workspace/<platform>/platform/platform.c.
void PLAT_coreSetMask(int set, cpu_set_t* mask);
const LedZone* PLAT_getLedZones(int* count);

// Shared helpers implemented by workspace/all/common/platform_common.c.
void PLAT_setGovernor(const char* governor);
void PLAT_setFreqRange(int min_khz, int max_khz);
void PLAT_initDefaultLeds(void);
void PLAT_loadLedSettings(LightSettings* lights, const char* settings_file);

#define ZONE_PATH "/usr/share/zoneinfo"
extern char plat_cached_timezones[MAX_TIMEZONES][MAX_TZ_LENGTH];
extern int plat_cached_tz_count;
void PLAT_loadTimezones(void);

#endif // __PLATFORM_INTERNAL_H__
