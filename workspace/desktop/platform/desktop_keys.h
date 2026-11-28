// Desktop build: keyboard CODE_* values (SDL scancodes), included at the end of the
// desktop platform.h wrappers, after the real device platform.h.
//
// NXD_KEYS is the one key table: the desktop app's keymap.json is generated from it
// (tools/keymap_gen.c, run by make), so the keys nextui reads and the keys the app's
// controller panel shows can't drift apart.
//
// A key is live only on a device that has the button, read from the device header
// itself (its JOY_* / AXIS_* / CODE_* availability, some of it depending on the
// is_brick / is_brickpro run-time flags), so the keyboard mirrors the device exactly.
// Elsewhere the CODE_* is CODE_NA and the key does nothing.
//
// Everything here is a macro: JOY_NA, AXIS_NA, CODE_NA and the JOY_L4 / JOY_HOME
// fallbacks come from defines.h, which reads platform.h first and defines them after.
#ifndef NX_DESKTOP_KEYS_H
#define NX_DESKTOP_KEYS_H

#include <SDL_scancode.h>

// The device header's own CODE_HOME (tg5050: 269, its Home key) is replaced below; note
// whether it was a real key first. In #if the not-yet-defined CODE_NA would read as 0,
// so only a positive scancode counts.
#if defined(CODE_HOME) && (CODE_HOME + 0) > 0
#define NXD_DEVICE_CODE_HOME 1
#else
#define NXD_DEVICE_CODE_HOME 0
#endif

// KEY(button, scancode, key label): every keyboard key, in the order the app lists them
#define NXD_KEYS(KEY)                               \
	KEY(UP, SDL_SCANCODE_UP, "Up")                  \
	KEY(DOWN, SDL_SCANCODE_DOWN, "Down")            \
	KEY(LEFT, SDL_SCANCODE_LEFT, "Left")            \
	KEY(RIGHT, SDL_SCANCODE_RIGHT, "Right")         \
	KEY(A, SDL_SCANCODE_X, "X")                     \
	KEY(B, SDL_SCANCODE_Z, "Z")                     \
	KEY(X, SDL_SCANCODE_S, "S")                     \
	KEY(Y, SDL_SCANCODE_A, "A")                     \
	KEY(L1, SDL_SCANCODE_Q, "Q")                    \
	KEY(R1, SDL_SCANCODE_W, "W")                    \
	KEY(L2, SDL_SCANCODE_1, "1")                    \
	KEY(R2, SDL_SCANCODE_2, "2")                    \
	KEY(SELECT, SDL_SCANCODE_RSHIFT, "Right Shift") \
	KEY(START, SDL_SCANCODE_RETURN, "Return")       \
	KEY(MENU, SDL_SCANCODE_ESCAPE, "Esc")           \
	KEY(L3, SDL_SCANCODE_3, "3")                    \
	KEY(R3, SDL_SCANCODE_4, "4")                    \
	KEY(L4, SDL_SCANCODE_5, "5")                    \
	KEY(R4, SDL_SCANCODE_6, "6")                    \
	KEY(HOME, SDL_SCANCODE_H, "H")                  \
	KEY(PLUS, SDL_SCANCODE_EQUALS, "=")             \
	KEY(MINUS, SDL_SCANCODE_MINUS, "-")             \
	KEY(POWER, SDL_SCANCODE_P, "P")

// NXD_SC_<button>: the key's scancode
#define NXD_SC_ENUM(button, scancode, label) NXD_SC_##button = scancode,
enum { NXD_KEYS(NXD_SC_ENUM) };
#undef NXD_SC_ENUM

// NXD_HAS_<button>: whether the current device has the button
#define NXD_HAS_UP 1 // the D-pad is a hat on every device (hence the header's JOY_UP..RIGHT = JOY_NA)
#define NXD_HAS_DOWN 1
#define NXD_HAS_LEFT 1
#define NXD_HAS_RIGHT 1
#define NXD_HAS_A (JOY_A != JOY_NA)
#define NXD_HAS_B (JOY_B != JOY_NA)
#define NXD_HAS_X (JOY_X != JOY_NA)
#define NXD_HAS_Y (JOY_Y != JOY_NA)
#define NXD_HAS_L1 (JOY_L1 != JOY_NA)
#define NXD_HAS_R1 (JOY_R1 != JOY_NA)
#define NXD_HAS_L2 (JOY_L2 != JOY_NA || AXIS_L2 != AXIS_NA) // analog triggers on both platforms
#define NXD_HAS_R2 (JOY_R2 != JOY_NA || AXIS_R2 != AXIS_NA)
#define NXD_HAS_SELECT (JOY_SELECT != JOY_NA)
#define NXD_HAS_START (JOY_START != JOY_NA)
#define NXD_HAS_MENU (JOY_MENU != JOY_NA)
#define NXD_HAS_L3 (JOY_L3 != JOY_NA) // tg5040: Brick / Brick Pro only
#define NXD_HAS_R3 (JOY_R3 != JOY_NA)
#define NXD_HAS_L4 (JOY_L4 != JOY_NA) // tg5040 Brick Pro only
#define NXD_HAS_R4 (JOY_R4 != JOY_NA)
#define NXD_HAS_HOME (JOY_HOME != JOY_NA || NXD_DEVICE_CODE_HOME) // Brick Pro, Smart Pro S
#define NXD_HAS_PLUS (JOY_PLUS != JOY_NA)
#define NXD_HAS_MINUS (JOY_MINUS != JOY_NA)
#define NXD_HAS_POWER (JOY_POWER != JOY_NA)

// the key's scancode where the device has the button, else CODE_NA
#define NXD_CODE(button) (NXD_HAS_##button ? NXD_SC_##button : CODE_NA)

#undef CODE_UP
#undef CODE_DOWN
#undef CODE_LEFT
#undef CODE_RIGHT
#undef CODE_SELECT
#undef CODE_START
#undef CODE_A
#undef CODE_B
#undef CODE_X
#undef CODE_Y
#undef CODE_L1
#undef CODE_R1
#undef CODE_L2
#undef CODE_R2
#undef CODE_L3
#undef CODE_R3
#undef CODE_L4
#undef CODE_R4
#undef CODE_MENU
#undef CODE_MENU_ALT
#undef CODE_HOME
#undef CODE_POWER
#undef CODE_POWEROFF
#undef CODE_PLUS
#undef CODE_MINUS

#define CODE_UP NXD_CODE(UP)
#define CODE_DOWN NXD_CODE(DOWN)
#define CODE_LEFT NXD_CODE(LEFT)
#define CODE_RIGHT NXD_CODE(RIGHT)
#define CODE_SELECT NXD_CODE(SELECT)
#define CODE_START NXD_CODE(START)
#define CODE_A NXD_CODE(A)
#define CODE_B NXD_CODE(B)
#define CODE_X NXD_CODE(X)
#define CODE_Y NXD_CODE(Y)
#define CODE_L1 NXD_CODE(L1)
#define CODE_R1 NXD_CODE(R1)
#define CODE_L2 NXD_CODE(L2)
#define CODE_R2 NXD_CODE(R2)
#define CODE_L3 NXD_CODE(L3)
#define CODE_R3 NXD_CODE(R3)
#define CODE_L4 NXD_CODE(L4)
#define CODE_R4 NXD_CODE(R4)
#define CODE_MENU NXD_CODE(MENU)
#define CODE_HOME NXD_CODE(HOME)
#define CODE_POWER NXD_CODE(POWER)
#define CODE_PLUS NXD_CODE(PLUS)
#define CODE_MINUS NXD_CODE(MINUS)
// no device has a second Menu key or a separate power-off key
#define CODE_MENU_ALT CODE_NA
#define CODE_POWEROFF CODE_NA

#endif
