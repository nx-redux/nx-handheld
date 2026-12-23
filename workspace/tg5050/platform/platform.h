// tg5050

#ifndef PLATFORM_H
#define PLATFORM_H

///////////////////////////////

#ifdef SDL
#include "sdl.h"
#endif
#include "ui_scale.h"

///////////////////////////////

// The device's UI scale (ui_scale.h UIScale_forDevice, or a hand-added uiscale_dev= tuning
// override), resolved in GFX_init; 0 before then, which FIXED_SCALE reads as the device's.
extern float ui_scale;
#define UI_DEVICE_NAME "smartpros"

///////////////////////////////
// Unspecified BUTTON_*, CODE_*, JOY_*, and AXIS_* macros default to *_NA in defines.h.

#define BUTTON_POWER 116

#define CODE_HOME 269 // SDL_SCANCODE_AC_HOME (Linux KEY_HOMEPAGE 172 → SDL 269)
#define CODE_POWER 102
#define CODE_PLUS 128
#define CODE_MINUS 129

///////////////////////////////
// HATS (JOY_UP..JOY_RIGHT default to JOY_NA)

#define JOY_SELECT 6
#define JOY_START 7

// A/B and X/Y are swapped in the stock firmware's joystick numbering
#define JOY_A 1
#define JOY_B 0
#define JOY_X 3
#define JOY_Y 2

#define JOY_L1 4
#define JOY_R1 5
#define JOY_L3 9
#define JOY_R3 10

#define JOY_MENU 8
#define JOY_POWER 102
#define JOY_PLUS 128
#define JOY_MINUS 129

///////////////////////////////

#define AXIS_L2 2 // ABSZ
#define AXIS_R2 5 // RABSZ

#define HAS_JOYSTICK 1

#define AXIS_LX 0 // ABS_X, -30k (left) to 30k (right)
#define AXIS_LY 1 // ABS_Y, -30k (up) to 30k (down)
#define AXIS_RX 3 // ABS_RX, -30k (left) to 30k (right)
#define AXIS_RY 4 // ABS_RY, -30k (up) to 30k (down)

///////////////////////////////

#define BTN_RESUME BTN_X
#define BTN_SLEEP BTN_POWER
#define BTN_WAKE BTN_POWER
#define BTN_MOD_VOLUME BTN_NONE
#define BTN_MOD_BRIGHTNESS BTN_SELECT
#define BTN_MOD_COLORTEMP BTN_NONE
#define BTN_MOD_PLUS BTN_PLUS
#define BTN_MOD_MINUS BTN_MINUS

///////////////////////////////

#define FIXED_SCALE (ui_scale > 0 ? ui_scale : UIScale_forDevice(UI_DEVICE_NAME))
#define FIXED_WIDTH 1280
#define FIXED_HEIGHT 720
#define FIXED_BPP 2
#define FIXED_DEPTH (FIXED_BPP * 8)
#define FIXED_PITCH (FIXED_WIDTH * FIXED_BPP)
#define FIXED_SIZE (FIXED_PITCH * FIXED_HEIGHT)

///////////////////////////////

#define SDCARD_PATH "/mnt/SDCARD"
// cpufreq policy that PLAT_setCPUSpeed caps and GFX_init's startup boost lifts.
// cpu4 = the big cluster (policy4): the little cluster (cpu0-3) already runs
// at its ceiling, so capping/boosting cpu0 would do nothing on this SoC.
#define CPU_FREQ_BASE "/sys/devices/system/cpu/cpu4/cpufreq"
#define MUTE_VOLUME_RAW 0

// modetest -v -s 147@100:1280x720
#define SCREEN_FPS 62.948

// Rumble motor sysfs. Shared with poweroff_next, which pulses the motor
// right before the power cut without linking the SDL-backed VIB_ layer.
#define RUMBLE_PATH "/sys/class/gpio/gpio236/value"
#define RUMBLE_LEVEL_PATH "/sys/class/motor/level" // PWM level 0-0xFFFF

#define MAX_LIGHTS 4

///////////////////////////////

#endif
