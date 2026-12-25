#ifndef __DEFINES_H__
#define __DEFINES_H__

#include <math.h>
#include "platform.h"
#include "nx_edge.h"

#define VOLUME_MIN 0
#define VOLUME_MAX 20
#define BRIGHTNESS_MIN 0
#define BRIGHTNESS_MAX 10
#define COLORTEMP_MIN 0
#define COLORTEMP_MAX 40

#define STR_MAX 256
#define MAX_PATH 512
// Pak-launch request consumed by nextui's main loop: the file holds one pak
// directory; nextui launches it in place (as the F1/F2 shortcuts do). Written
// by the OSD Music widget (workspace/all/osdmusic) to open the Music Player.
#define OPEN_PAK_REQUEST_PATH "/tmp/nextui_open"

#define ROMS_PATH SDCARD_PATH "/Roms"
#define ROOT_SYSTEM_PATH SDCARD_PATH "/.system/"
#define SYSTEM_PATH SDCARD_PATH "/.system"
#define RES_PATH SDCARD_PATH "/.system/res"
#define SHARED_SYSTEM_PATH SDCARD_PATH "/.system/shared"
#define SHARED_BIN_PATH SHARED_SYSTEM_PATH "/bin"
#define USERDATA_PATH SDCARD_PATH "/.userdata/" PLATFORM
#define SHARED_USERDATA_PATH SDCARD_PATH "/.userdata/shared"
#define PAKS_PATH SYSTEM_PATH "/paks"
#define BIN_PATH SYSTEM_PATH "/bin"
#define TOOLS_PATH SDCARD_PATH "/Tools"
#define SCREENSHOTS_PATH SDCARD_PATH "/Images/Screenshots" // screenshot.elf (L2+R2) and minarch's Screenshot shortcut
#define RECENT_PATH SHARED_USERDATA_PATH "/.minui/recent.txt"
#define SHORTCUTS_PATH SHARED_USERDATA_PATH "/.minui/shortcuts.txt"
#define SIMPLE_MODE_PATH SHARED_USERDATA_PATH "/enable-simple-mode"
#define AUTO_RESUME_PATH SHARED_USERDATA_PATH "/.minui/auto_resume.txt"
#define GAME_SWITCHER_PERSIST_PATH SHARED_USERDATA_PATH "/.minui/game_switcher.txt"
// A quit that leaves its last frame up (MENU+SELECT into the switcher, Quit
// from the in-game menu): the path of that picture, which nextui starts on,
// for no black between the two
#define HELD_FRAME_PATH "/tmp/nx_held_frame"
#define HELD_FRAME_BMP "/tmp/nx_held_frame.bmp" // the in-game menu's screen, uncompressed (fast to write)
#define FAUX_RECENT_PATH SDCARD_PATH "/Recently Played"
// Search's results, a game list over the root (Search_open); Directory_new runs the query again (a refresh)
#define FAUX_SEARCH_PATH SDCARD_PATH "/.search"
// The Games tab's list: every game of every console (Content_allGames, the ROM index Search searches), sorted
#define FAUX_GAMES_PATH SDCARD_PATH "/.games"
#define COLLECTIONS_PATH SDCARD_PATH "/Collections"
#define EMULIST_CACHE_PATH USERDATA_PATH "/emulist_cache.txt"
#define ROMINDEX_CACHE_PATH USERDATA_PATH "/romindex_cache.txt"

#define RESUME_SLOT_DEFAULT 8
#define AUTO_RESUME_SLOT 9

#define LAST_PATH "/tmp/last.txt"		 // transient
#define MENU_TAB_PATH "/tmp/menutab.txt" // transient, next to LAST_PATH
#define CHANGE_DISC_PATH "/tmp/change_disc.txt"
#define RESUME_SLOT_PATH "/tmp/resume_slot.txt"
#define NETPLAY_LAUNCH_PATH "/tmp/netplay_launch"
// Launch Options hand-off: a pak's launch_options.sh writes the ROM's absolute path here when the user picks
// Launch; the next nextui start consumes it (pendingLaunch) and launches that ROM as an A press would.
#define PENDING_LAUNCH_PATH "/tmp/nextui_launch"
#define NOUI_PATH "/tmp/noui"
// Owned by the OSD LED toggle (osd/widgets/toggle_led/set.sh): while this file
// exists, LEDS_setProfile forces LIGHT_PROFILE_OFF so app startup and profile
// changes (charging, sleep, ambient) don't relight LEDs the user switched off.
#define LEDS_DISABLED_PATH "/tmp/leds_disabled" // transient
// While this file exists keymon swallows the MENU long-press instead of
// popping the OSD; minarch holds it during button-bind capture. keymon
// doesn't include this header — its copy of the literal must match.
#define OSD_SUPPRESS_PATH "/tmp/osd_suppress" // transient
// Holds the pid of an app doing work a power cut would damage (PWR_beginCritical).
// The OSD power tile (osd/common/widgets/toggle_power/set.sh) refuses while that
// process is alive; its copy of the literal must match.
#define POWEROFF_BLOCKED_PATH "/tmp/nx_poweroff_blocked" // transient

#define TRIAD_WHITE 0xff, 0xff, 0xff
#define TRIAD_BLACK 0x00, 0x00, 0x00
#define TRIAD_LIGHT_GRAY 0x7f, 0x7f, 0x7f
#define TRIAD_GRAY 0x99, 0x99, 0x99
#define TRIAD_DARK_GRAY 0x26, 0x26, 0x26

#define TRIAD_LIGHT_TEXT 0xcc, 0xcc, 0xcc
#define TRIAD_DARK_TEXT 0x66, 0x66, 0x66

#define COLOR_WHITE \
	(SDL_Color){    \
		TRIAD_WHITE, 0xff}
#define COLOR_GRAY \
	(SDL_Color){   \
		TRIAD_GRAY, 0xff}
#define COLOR_BLACK \
	(SDL_Color){    \
		TRIAD_BLACK, 0xff}
#define COLOR_LIGHT_TEXT \
	(SDL_Color){         \
		TRIAD_LIGHT_TEXT, 0xff}
#define COLOR_DARK_TEXT \
	(SDL_Color){        \
		TRIAD_DARK_TEXT, 0xff}
#define COLOR_BUTTON_TEXT \
	(SDL_Color){          \
		TRIAD_GRAY, 0xff}

// all before scale
#define PILL_SIZE 30
#define BUTTON_SIZE 16
#define BUTTON_MARGIN 6
#define BUTTON_PADDING 10
#define SETTINGS_SIZE 4
#define SETTINGS_WIDTH 80
#define HW_INDICATOR_WIDTH (PILL_SIZE + SETTINGS_WIDTH + 10 + 4) // pill drawn by GFX_blitHardwareIndicator

#ifndef PADDING
#define PADDING UI_PADDING_UNITS // ui_scale.h: the Brick's 15 px at 3.0, one physical size on every device
#endif

#define FONT_XLARGE 36 // extra large heading
#define FONT_TITLE 28  // title / heading
#define FONT_LARGE 16  // menu
#define FONT_MEDIUM 14 // single char button label
#define FONT_SMALL 12  // button hint
#define FONT_TINY 10   // multi char button label
#define FONT_MICRO 7   // icon overlay text

#ifndef MAX_LIGHTS
#define MAX_LIGHTS 0
#endif
#ifndef MAXSHADERS
#define MAXSHADERS 3
#endif
enum {
	GFX_SCALE_FULLSCREEN = 0,
	GFX_SCALE_FIT,
	GFX_SCALE_FILL,
	GFX_SCALE_NUM_OPTIONS // do not use
};

///////////////////////////////

#define STR_HELPER(x) #x
#define STR(x) STR_HELPER(x)

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define CEIL_DIV(a, b) (((a) + (b) - 1) / (b))

// One UI scale per device (ui_scale.h), fractional on the Brick Pro and the 720p panels: each size rounds to whole
// pixels on its own, so two summed SCALE1s can sit 1 px off one SCALE1 of the sum.
#define SCALE1(a) ((int)lroundf((a) * FIXED_SCALE))
#define SCALE2(a, b) SCALE1(a), SCALE1(b)
#define SCALE4(a, b, c, d) SCALE1(a), SCALE1(b), SCALE1(c), SCALE1(d)
// The top bar's and the hint bar's height.
#define BAR_HEIGHT SCALE1(BUTTON_SIZE + BUTTON_MARGIN * 2)
// The volume / brightness / colour-temperature indicator: two thirds of the UI scale on 1/16 (2 on the Brick, 1.6875 on
// the Brick Pro, 1.5 on the Smart Pro family), so its PILL_SIZE pill fits inside the top bar. Its sheets: assets@2x.png
// and the baked assets@1.6875x.png and assets@1.5x.png (scripts/gen-chrome-assets.py).
#define INDICATOR_SCALE (roundf(FIXED_SCALE * 2.0f / 3.0f * 16.0f) / 16.0f)
// mobile dp -> pixels (a 42 dp row is one 30-unit PILL_SIZE row)
#define NX_DP(x) ((int)((x) * FIXED_SCALE * 30.0f / 42.0f + 0.5f))
// dp float -> pixels, rounded (layout math stays in dp floats until drawing)
#define NX_DPF(x) ((int)((x) * FIXED_SCALE * 30.0f / 42.0f + 0.5f))
// mobile sp -> text pixels (14 sp body text is the 12-unit text size)
#define NX_SP(x) ((int)((x) * FIXED_SCALE * 12.0f / 14.0f + 0.5f))
#define NX_RICH_LIST_GAP_DP 14 // a rich list's thumbnail to its text
// The main menu's side margin (nx_edge.h NX_EDGE_DP, 20 dp): the tab row, Home, the Grid, the Carousel captions,
// Minimal's names, and game-list page titles (a List's rows, title, hints and tab labels start at UI_listTextX, the
// same margin).
#define NX_MENU_GUTTER_DP NX_EDGE_DP
// The bottom button hints (GFX_blitButton): the same physical size on every device, smaller and dimmer than the page's
// own text so the selection is what stands out. A hint is an 18 dp glyph box, its disc the middle 14 dp (2 dp of room
// round it), then its 11 dp label, 3 dp past the box; 18 dp between two hints' boxes. Every size is whole dp, so the
// measures are the same dp on every device. The disc is drawn from its edge (no room before the first one, so it sits
// on the page's text edge), the box's room going into the gaps instead. The row keeps BAR_HEIGHT and its BUTTON_SIZE
// slot, each hint centred in it.
#define HINT_BOX_DP 18.0f
#define HINT_DISC_DP 14.0f
#define HINT_ROOM_DP ((HINT_BOX_DP - HINT_DISC_DP) / 2)
#define HINT_LABEL_DP 11.0f						// the main menu's tab words too
#define HINT_LABEL_GAP_DP (HINT_ROOM_DP + 3.0f) // the disc to its label
#define HINT_GAP_DP (HINT_ROOM_DP + 18.0f)		// a label to the next hint's disc
#define HINT_BADGE_DP 8.0f						// the letters on a drawn disc or pill (a button with no glyph art)
// The disc white at 38% over the bar's ground, its letter cut through to the ground; the label the user's Hint info
// colour (THEME_COLOR6) at 55%.
#define HINT_GLYPH_ALPHA 97
#define HINT_LABEL_ALPHA 140

///////////////////////////////

#define BUTTON_NA -1
#define CODE_NA -1
#define JOY_NA -1
#define AXIS_NA -1

#ifndef BUTTON_UP
#define BUTTON_UP BUTTON_NA
#endif
#ifndef BUTTON_DOWN
#define BUTTON_DOWN BUTTON_NA
#endif
#ifndef BUTTON_LEFT
#define BUTTON_LEFT BUTTON_NA
#endif
#ifndef BUTTON_RIGHT
#define BUTTON_RIGHT BUTTON_NA
#endif
#ifndef BUTTON_SELECT
#define BUTTON_SELECT BUTTON_NA
#endif
#ifndef BUTTON_START
#define BUTTON_START BUTTON_NA
#endif
#ifndef BUTTON_A
#define BUTTON_A BUTTON_NA
#endif
#ifndef BUTTON_B
#define BUTTON_B BUTTON_NA
#endif
#ifndef BUTTON_X
#define BUTTON_X BUTTON_NA
#endif
#ifndef BUTTON_Y
#define BUTTON_Y BUTTON_NA
#endif
#ifndef BUTTON_L1
#define BUTTON_L1 BUTTON_NA
#endif
#ifndef BUTTON_R1
#define BUTTON_R1 BUTTON_NA
#endif
#ifndef BUTTON_L2
#define BUTTON_L2 BUTTON_NA
#endif
#ifndef BUTTON_R2
#define BUTTON_R2 BUTTON_NA
#endif
#ifndef BUTTON_L3
#define BUTTON_L3 BUTTON_NA
#endif
#ifndef BUTTON_R3
#define BUTTON_R3 BUTTON_NA
#endif
#ifndef BUTTON_L4
#define BUTTON_L4 BUTTON_NA
#endif
#ifndef BUTTON_R4
#define BUTTON_R4 BUTTON_NA
#endif
#ifndef BUTTON_MENU
#define BUTTON_MENU BUTTON_NA
#endif
#ifndef BUTTON_MENU_ALT
#define BUTTON_MENU_ALT BUTTON_NA
#endif
#ifndef BUTTON_HOME
#define BUTTON_HOME BUTTON_NA
#endif
#ifndef BUTTON_POWER
#define BUTTON_POWER BUTTON_NA
#endif
#ifndef BUTTON_POWEROFF
#define BUTTON_POWEROFF BUTTON_NA
#endif
#ifndef BUTTON_PLUS
#define BUTTON_PLUS BUTTON_NA
#endif
#ifndef BUTTON_MINUS
#define BUTTON_MINUS BUTTON_NA
#endif

#ifndef CODE_UP
#define CODE_UP CODE_NA
#endif
#ifndef CODE_DOWN
#define CODE_DOWN CODE_NA
#endif
#ifndef CODE_LEFT
#define CODE_LEFT CODE_NA
#endif
#ifndef CODE_RIGHT
#define CODE_RIGHT CODE_NA
#endif
#ifndef CODE_SELECT
#define CODE_SELECT CODE_NA
#endif
#ifndef CODE_START
#define CODE_START CODE_NA
#endif
#ifndef CODE_A
#define CODE_A CODE_NA
#endif
#ifndef CODE_B
#define CODE_B CODE_NA
#endif
#ifndef CODE_X
#define CODE_X CODE_NA
#endif
#ifndef CODE_Y
#define CODE_Y CODE_NA
#endif
#ifndef CODE_L1
#define CODE_L1 CODE_NA
#endif
#ifndef CODE_R1
#define CODE_R1 CODE_NA
#endif
#ifndef CODE_L2
#define CODE_L2 CODE_NA
#endif
#ifndef CODE_R2
#define CODE_R2 CODE_NA
#endif
#ifndef CODE_L3
#define CODE_L3 CODE_NA
#endif
#ifndef CODE_R3
#define CODE_R3 CODE_NA
#endif
#ifndef CODE_L4
#define CODE_L4 CODE_NA
#endif
#ifndef CODE_R4
#define CODE_R4 CODE_NA
#endif
#ifndef CODE_MENU
#define CODE_MENU CODE_NA
#endif
#ifndef CODE_MENU_ALT
#define CODE_MENU_ALT CODE_NA
#endif
#ifndef CODE_HOME
#define CODE_HOME CODE_NA
#endif
#ifndef CODE_POWER
#define CODE_POWER CODE_NA
#endif
#ifndef CODE_POWEROFF
#define CODE_POWEROFF CODE_NA
#endif
#ifndef CODE_PLUS
#define CODE_PLUS CODE_NA
#endif
#ifndef CODE_MINUS
#define CODE_MINUS CODE_NA
#endif

#ifndef JOY_UP
#define JOY_UP JOY_NA
#endif
#ifndef JOY_DOWN
#define JOY_DOWN JOY_NA
#endif
#ifndef JOY_LEFT
#define JOY_LEFT JOY_NA
#endif
#ifndef JOY_RIGHT
#define JOY_RIGHT JOY_NA
#endif
#ifndef JOY_SELECT
#define JOY_SELECT JOY_NA
#endif
#ifndef JOY_START
#define JOY_START JOY_NA
#endif
#ifndef JOY_A
#define JOY_A JOY_NA
#endif
#ifndef JOY_B
#define JOY_B JOY_NA
#endif
#ifndef JOY_X
#define JOY_X JOY_NA
#endif
#ifndef JOY_Y
#define JOY_Y JOY_NA
#endif
#ifndef JOY_L1
#define JOY_L1 JOY_NA
#endif
#ifndef JOY_R1
#define JOY_R1 JOY_NA
#endif
#ifndef JOY_L2
#define JOY_L2 JOY_NA
#endif
#ifndef JOY_R2
#define JOY_R2 JOY_NA
#endif
#ifndef JOY_L3
#define JOY_L3 JOY_NA
#endif
#ifndef JOY_R3
#define JOY_R3 JOY_NA
#endif
#ifndef JOY_L4
#define JOY_L4 JOY_NA
#endif
#ifndef JOY_R4
#define JOY_R4 JOY_NA
#endif
#ifndef JOY_MENU
#define JOY_MENU JOY_NA
#endif
#ifndef JOY_MENU_ALT
#define JOY_MENU_ALT JOY_NA
#endif
#ifndef JOY_MENU_ALT2
#define JOY_MENU_ALT2 JOY_NA
#endif
#ifndef JOY_HOME
#define JOY_HOME JOY_NA
#endif
#ifndef JOY_POWER
#define JOY_POWER JOY_NA
#endif
#ifndef JOY_PLUS
#define JOY_PLUS JOY_NA
#endif
#ifndef JOY_MINUS
#define JOY_MINUS JOY_NA
#endif

#ifndef AXIS_L2
#define AXIS_L2 AXIS_NA
#endif
#ifndef AXIS_R2
#define AXIS_R2 AXIS_NA
#endif
#ifndef AXIS_LX
#define AXIS_LX AXIS_NA
#endif
#ifndef AXIS_LY
#define AXIS_LY AXIS_NA
#endif
#ifndef AXIS_RX
#define AXIS_RX AXIS_NA
#endif
#ifndef AXIS_RY
#define AXIS_RY AXIS_NA
#endif

///////////////////////////////

#define HAS_POWER_BUTTON (BUTTON_POWER != BUTTON_NA || CODE_POWER != CODE_NA || JOY_POWER != JOY_NA)
#define HAS_POWEROFF_BUTTON (BUTTON_POWEROFF != BUTTON_NA)
#define HAS_MENU_BUTTON (BUTTON_MENU != BUTTON_NA || CODE_MENU != CODE_NA || JOY_MENU != JOY_NA)
#define HAS_HOME_BUTTON (BUTTON_HOME != BUTTON_NA || CODE_HOME != CODE_NA || JOY_HOME != JOY_NA)
// F1/F2 "function" keys default to the L3/R3 joystick buttons — correct on every device
// except the Brick Pro, whose platform header remaps them to L4/R4 (its sticks own L3/R3).
#ifndef BTN_FN1
#define BTN_FN1 BTN_L3
#define BTN_FN2 BTN_R3
#endif
// Devices without dedicated F1/F2 keys (e.g. Smart Pro/S) fall those actions back onto the
// stick-click buttons, so the hint shows the L3/R3 index name rather than a printed F-key.
#ifndef BTN_FN1_NAME
#define BTN_FN1_NAME "L3"
#define BTN_FN2_NAME "R3"
#endif
// True only where BTN_FN1/BTN_FN2 are dedicated physical F1/F2 keys (Brick family).
// Features that hijack the FN buttons outside a game must key off this — on other
// devices BTN_FN1/2 alias the stick-click (or nonexistent) L3/R3.
#ifndef HAS_FN_KEYS
#define HAS_FN_KEYS 0
#endif

#ifndef AXIS_L2
#define AXIS_L2 AXIS_NA
#define AXIS_R2 AXIS_NA
#endif

#ifndef AXIS_LX
#define AXIS_LX AXIS_NA
#define AXIS_LY AXIS_NA
#define AXIS_RX AXIS_NA
#define AXIS_RY AXIS_NA
#endif

#ifndef HAS_JOYSTICK
#define HAS_JOYSTICK 0
#endif

#ifndef BTN_A // prevent collisions with input.h in keymon
enum {
	BTN_ID_NONE = -1,
	BTN_ID_DPAD_UP,
	BTN_ID_DPAD_DOWN,
	BTN_ID_DPAD_LEFT,
	BTN_ID_DPAD_RIGHT,
	BTN_ID_A,
	BTN_ID_B,
	BTN_ID_X,
	BTN_ID_Y,
	BTN_ID_START,
	BTN_ID_SELECT,
	BTN_ID_L1,
	BTN_ID_R1,
	BTN_ID_L2,
	BTN_ID_R2,
	BTN_ID_L3,
	BTN_ID_R3,
	// NOTE: L4/R4 must stay inside the first LOCAL_BUTTON_COUNT ids (i.e. before
	// BTN_ID_MENU) — minarch's bind capture only scans that contiguous range.
	BTN_ID_L4,
	BTN_ID_R4,
	BTN_ID_MENU,
	BTN_ID_PLUS,
	BTN_ID_MINUS,
	BTN_ID_POWER,
	BTN_ID_POWEROFF,

	BTN_ID_ANALOG_UP,
	BTN_ID_ANALOG_DOWN,
	BTN_ID_ANALOG_LEFT,
	BTN_ID_ANALOG_RIGHT,

	BTN_ID_HOME,

	BTN_ID_COUNT,
};
enum {
	BTN_NONE = 0,
	BTN_DPAD_UP = 1 << BTN_ID_DPAD_UP,
	BTN_DPAD_DOWN = 1 << BTN_ID_DPAD_DOWN,
	BTN_DPAD_LEFT = 1 << BTN_ID_DPAD_LEFT,
	BTN_DPAD_RIGHT = 1 << BTN_ID_DPAD_RIGHT,
	BTN_A = 1 << BTN_ID_A,
	BTN_B = 1 << BTN_ID_B,
	BTN_X = 1 << BTN_ID_X,
	BTN_Y = 1 << BTN_ID_Y,
	BTN_START = 1 << BTN_ID_START,
	BTN_SELECT = 1 << BTN_ID_SELECT,
	BTN_L1 = 1 << BTN_ID_L1,
	BTN_R1 = 1 << BTN_ID_R1,
	BTN_L2 = 1 << BTN_ID_L2,
	BTN_R2 = 1 << BTN_ID_R2,
	BTN_L3 = 1 << BTN_ID_L3,
	BTN_R3 = 1 << BTN_ID_R3,
	BTN_L4 = 1 << BTN_ID_L4,
	BTN_R4 = 1 << BTN_ID_R4,
	BTN_MENU = 1 << BTN_ID_MENU,
	BTN_PLUS = 1 << BTN_ID_PLUS,
	BTN_MINUS = 1 << BTN_ID_MINUS,
	BTN_POWER = 1 << BTN_ID_POWER,
	BTN_POWEROFF = 1 << BTN_ID_POWEROFF,

	BTN_ANALOG_UP = 1 << BTN_ID_ANALOG_UP,
	BTN_ANALOG_DOWN = 1 << BTN_ID_ANALOG_DOWN,
	BTN_ANALOG_LEFT = 1 << BTN_ID_ANALOG_LEFT,
	BTN_ANALOG_RIGHT = 1 << BTN_ID_ANALOG_RIGHT,

	BTN_HOME = 1 << BTN_ID_HOME,

	BTN_UP = BTN_DPAD_UP | BTN_ANALOG_UP,
	BTN_DOWN = BTN_DPAD_DOWN | BTN_ANALOG_DOWN,
	BTN_LEFT = BTN_DPAD_LEFT | BTN_ANALOG_LEFT,
	BTN_RIGHT = BTN_DPAD_RIGHT | BTN_ANALOG_RIGHT,
};
#endif

#endif