#include "defines.h"
#include "api.h"
#include "config.h"
#include "button_layout.h"
#include "pad_tap.h"
#include "utils.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

LID_Context lid = {
	.has_lid = 0,
	.is_open = 1,
};

PAD_Context pad = {0};

static void padPress(int btn, int id, uint32_t repeat_at) {
	pad.is_pressed |= btn;
	pad.just_pressed |= btn;
	pad.just_repeated |= btn;
	pad.repeat_at[id] = repeat_at;
}

static void padRelease(int btn) {
	pad.is_pressed &= ~btn;
	pad.just_repeated &= ~btn;
	pad.just_released |= btn;
}

#define AXIS_DEADZONE 0x4000
void PAD_setAnalog(int neg_id, int pos_id, int value, int repeat_at) {
	int neg = 1 << neg_id;
	int pos = 1 << pos_id;
	if (value > AXIS_DEADZONE) {
		if (!(pad.is_pressed & pos)) {
			padPress(pos, pos_id, repeat_at);
			if (pad.is_pressed & neg)
				padRelease(neg);
		}
	} else if (value < -AXIS_DEADZONE) {
		if (!(pad.is_pressed & neg)) {
			padPress(neg, neg_id, repeat_at);
			if (pad.is_pressed & pos)
				padRelease(pos);
		}
	} else {
		if (pad.is_pressed & neg)
			padRelease(neg);
		if (pad.is_pressed & pos)
			padRelease(pos);
	}
}

void PAD_reset(void) {
	pad.just_pressed = BTN_NONE;
	pad.is_pressed = BTN_NONE;
	pad.just_released = BTN_NONE;
	pad.just_repeated = BTN_NONE;
}
// Present iff the on-screen OSD is visible (created/removed by trimui_osdd; the same
// flag keymon toggles). See the gate in PLAT_pollInput below.
#define OSD_SHOW_FLAG "/tmp/trimui_osd/osdd_show_up"

bool PLAT_isOSDShown(void) {
	return access(OSD_SHOW_FLAG, F_OK) == 0;
}


// "Button layout" / "Hint labels" (Settings > System). Read once, lazily, on
// the first poll of the process — every app calls GFX_init (which runs
// CFG_init) before it polls — and never again, so a change applies at the
// next boot like the Settings row says. -1 = not read yet.
static int pad_layout_xbox = -1;
static int pad_hint_physical = -1;

static void PAD_loadLayout(void) {
	if (pad_layout_xbox >= 0)
		return;
	pad_layout_xbox = CFG_getButtonLayout() == BUTTON_LAYOUT_XBOX;
	pad_hint_physical = pad_layout_xbox && CFG_getHintLabels();
}

int PAD_layoutIsXbox(void) {
	PAD_loadLayout();
	return pad_layout_xbox;
}

// Re-read only the "Hint labels" flag so a running app (Settings) can update
// its hint glyphs the moment the user toggles the row. The layout flag is
// deliberately NOT re-read: the app's own confirm/back must stay put until
// it is relaunched.
void PAD_reloadHintLabels(void) {
	PAD_loadLayout(); // init pad_layout_xbox if it was not read yet
	pad_hint_physical = pad_layout_xbox && CFG_getHintLabels();
}

const char* PAD_buttonLabel(const char* logical) {
	PAD_loadLayout();
	return ButtonLayout_displayLabel(logical, pad_hint_physical);
}

// Map a freshly translated face button (btn/id in BTN_*/BTN_ID_* terms) to
// the logical one under the active layout. Non-face buttons pass through.
static void PAD_applyLayout(int* btn, int* id) {
	if (pad_layout_xbox <= 0) // -1 = not yet loaded, 0 = nintendo; both mean no swap
		return;
	ButtonLayoutFace f = BL_FACE_NONE;
	switch (*id) {
	case BTN_ID_A:
		f = BL_FACE_A;
		break;
	case BTN_ID_B:
		f = BL_FACE_B;
		break;
	case BTN_ID_X:
		f = BL_FACE_X;
		break;
	case BTN_ID_Y:
		f = BL_FACE_Y;
		break;
	default:
		return;
	}
	switch (ButtonLayout_swapFace(f, 1)) {
	case BL_FACE_A:
		*btn = BTN_A;
		*id = BTN_ID_A;
		break;
	case BL_FACE_B:
		*btn = BTN_B;
		*id = BTN_ID_B;
		break;
	case BL_FACE_X:
		*btn = BTN_X;
		*id = BTN_ID_X;
		break;
	case BL_FACE_Y:
		*btn = BTN_Y;
		*id = BTN_ID_Y;
		break;
	default:
		break;
	}
}

FALLBACK_IMPLEMENTATION void PLAT_pollInput(void) {
	// Dirty-flag apps can idle for minutes without a flip; this is the one
	// spot every main loop passes through, so let the capture system publish
	// a frame when the OSD screenshot/recorder toggles turn on mid-idle.
	PLAT_pokeCapture();

	PAD_loadLayout();

	// reset transient state
	pad.just_pressed = BTN_NONE;
	pad.just_released = BTN_NONE;
	pad.just_repeated = BTN_NONE;

	// While the OSD is up it owns the pad: it reads the same evdev node we do and is
	// meant to grab it exclusively, but wherever the grab misses, input would leak
	// through to the foreground app. Gate every redux UI here so nothing navigates
	// behind the OSD: neutralize the pad, drain queued SDL events, and skip repeat
	// generation.
	if (PLAT_isOSDShown()) {
		pad.is_pressed = BTN_NONE;
		SDL_Event drain;
		while (SDL_PollEvent(&drain))
			// SDL_QUIT must not be swallowed by the drain: SDL synthesizes it
			// from SIGTERM exactly once, and the OSD's power widget kills us
			// while its show-flag still exists (the hide is asynchronous).
			// Dropping it here leaves the app running until the widget's
			// 10 s fallback kills it, with nothing saved.
			if (drain.type == SDL_QUIT)
				PWR_terminate();
		return;
	}

	uint32_t tick = SDL_GetTicks();
	for (int i = 0; i < BTN_ID_COUNT; i++) {
		int btn = 1 << i;
		if ((pad.is_pressed & btn) && (tick >= pad.repeat_at[i])) {
			pad.just_repeated |= btn; // set
			pad.repeat_at[i] += PAD_REPEAT_INTERVAL;
		}
	}

	// the actual poll
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		int btn = BTN_NONE;
		int pressed = 0; // 0=up,1=down
		int id = -1;
		if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
			int code = event.key.keysym.scancode;
			pressed = event.type == SDL_KEYDOWN;
			if (code == CODE_UP) {
				btn = BTN_DPAD_UP;
				id = BTN_ID_DPAD_UP;
			} else if (code == CODE_DOWN) {
				btn = BTN_DPAD_DOWN;
				id = BTN_ID_DPAD_DOWN;
			} else if (code == CODE_LEFT) {
				btn = BTN_DPAD_LEFT;
				id = BTN_ID_DPAD_LEFT;
			} else if (code == CODE_RIGHT) {
				btn = BTN_DPAD_RIGHT;
				id = BTN_ID_DPAD_RIGHT;
			} else if (code == CODE_A) {
				btn = BTN_A;
				id = BTN_ID_A;
			} else if (code == CODE_B) {
				btn = BTN_B;
				id = BTN_ID_B;
			} else if (code == CODE_X) {
				btn = BTN_X;
				id = BTN_ID_X;
			} else if (code == CODE_Y) {
				btn = BTN_Y;
				id = BTN_ID_Y;
			} else if (code == CODE_START) {
				btn = BTN_START;
				id = BTN_ID_START;
			} else if (code == CODE_SELECT) {
				btn = BTN_SELECT;
				id = BTN_ID_SELECT;
			} else if (code == CODE_MENU) {
				btn = BTN_MENU;
				id = BTN_ID_MENU;
			} else if (code == CODE_MENU_ALT) {
				btn = BTN_MENU;
				id = BTN_ID_MENU;
			} else if (code == CODE_L1) {
				btn = BTN_L1;
				id = BTN_ID_L1;
			} else if (code == CODE_L2) {
				btn = BTN_L2;
				id = BTN_ID_L2;
			} else if (code == CODE_L3) {
				btn = BTN_L3;
				id = BTN_ID_L3;
			} else if (code == CODE_L4) {
				btn = BTN_L4;
				id = BTN_ID_L4;
			} else if (code == CODE_R1) {
				btn = BTN_R1;
				id = BTN_ID_R1;
			} else if (code == CODE_R2) {
				btn = BTN_R2;
				id = BTN_ID_R2;
			} else if (code == CODE_R3) {
				btn = BTN_R3;
				id = BTN_ID_R3;
			} else if (code == CODE_R4) {
				btn = BTN_R4;
				id = BTN_ID_R4;
			} else if (code == CODE_PLUS) {
				btn = BTN_PLUS;
				id = BTN_ID_PLUS;
			} else if (code == CODE_MINUS) {
				btn = BTN_MINUS;
				id = BTN_ID_MINUS;
			} else if (code == CODE_POWER) {
				btn = BTN_POWER;
				id = BTN_ID_POWER;
			} else if (code == CODE_POWEROFF) {
				btn = BTN_POWEROFF;
				id = BTN_ID_POWEROFF;
			} else if (code == CODE_HOME) {
				btn = BTN_HOME;
				id = BTN_ID_HOME;
			}
		} else if (event.type == SDL_JOYBUTTONDOWN || event.type == SDL_JOYBUTTONUP) {
			int joy = event.jbutton.button;
			pressed = event.type == SDL_JOYBUTTONDOWN;
			if (joy == JOY_UP) {
				btn = BTN_DPAD_UP;
				id = BTN_ID_DPAD_UP;
			} else if (joy == JOY_DOWN) {
				btn = BTN_DPAD_DOWN;
				id = BTN_ID_DPAD_DOWN;
			} else if (joy == JOY_LEFT) {
				btn = BTN_DPAD_LEFT;
				id = BTN_ID_DPAD_LEFT;
			} else if (joy == JOY_RIGHT) {
				btn = BTN_DPAD_RIGHT;
				id = BTN_ID_DPAD_RIGHT;
			} else if (joy == JOY_A) {
				btn = BTN_A;
				id = BTN_ID_A;
			} else if (joy == JOY_B) {
				btn = BTN_B;
				id = BTN_ID_B;
			} else if (joy == JOY_X) {
				btn = BTN_X;
				id = BTN_ID_X;
			} else if (joy == JOY_Y) {
				btn = BTN_Y;
				id = BTN_ID_Y;
			} else if (joy == JOY_START) {
				btn = BTN_START;
				id = BTN_ID_START;
			} else if (joy == JOY_SELECT) {
				btn = BTN_SELECT;
				id = BTN_ID_SELECT;
			} else if (joy == JOY_MENU) {
				btn = BTN_MENU;
				id = BTN_ID_MENU;
			} else if (joy == JOY_MENU_ALT) {
				btn = BTN_MENU;
				id = BTN_ID_MENU;
			} else if (joy == JOY_MENU_ALT2) {
				btn = BTN_MENU;
				id = BTN_ID_MENU;
			} else if (joy == JOY_L1) {
				btn = BTN_L1;
				id = BTN_ID_L1;
			} else if (joy == JOY_L2) {
				btn = BTN_L2;
				id = BTN_ID_L2;
			} else if (joy == JOY_L3) {
				btn = BTN_L3;
				id = BTN_ID_L3;
			} else if (joy == JOY_L4) {
				btn = BTN_L4;
				id = BTN_ID_L4;
			} else if (joy == JOY_R1) {
				btn = BTN_R1;
				id = BTN_ID_R1;
			} else if (joy == JOY_R2) {
				btn = BTN_R2;
				id = BTN_ID_R2;
			} else if (joy == JOY_R3) {
				btn = BTN_R3;
				id = BTN_ID_R3;
			} else if (joy == JOY_R4) {
				btn = BTN_R4;
				id = BTN_ID_R4;
			} else if (joy == JOY_PLUS) {
				btn = BTN_PLUS;
				id = BTN_ID_PLUS;
			} else if (joy == JOY_MINUS) {
				btn = BTN_MINUS;
				id = BTN_ID_MINUS;
			} else if (joy == JOY_POWER) {
				btn = BTN_POWER;
				id = BTN_ID_POWER;
			} else if (joy == JOY_HOME) {
				btn = BTN_HOME;
				id = BTN_ID_HOME;
			}
		} else if (event.type == SDL_JOYHATMOTION) {
			// SDL hat bits in BTN_ID_DPAD_UP..RIGHT order
			static const Uint8 hat_bits[4] = {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT};
			int hat = event.jhat.value;
			for (id = 0; id < 4; id++) {
				btn = 1 << id;
				if (!(hat & hat_bits[id])) {
					if (pad.is_pressed & btn)
						padRelease(btn);
				} else if ((pad.is_pressed & btn) == BTN_NONE) {
					padPress(btn, id, tick + PAD_REPEAT_DELAY);
				}
			}
			btn = BTN_NONE; // already handled, force continue
		} else if (event.type == SDL_JOYAXISMOTION) {
			int axis = event.jaxis.axis;
			int val = event.jaxis.value;

			// triggers on tg5040
			if (axis == AXIS_L2) {
				btn = BTN_L2;
				id = BTN_ID_L2;
				pressed = val > 0;
			} else if (axis == AXIS_R2) {
				btn = BTN_R2;
				id = BTN_ID_R2;
				pressed = val > 0;
			}

			else if (axis == AXIS_LX) {
				pad.laxis.x = val;
				PAD_setAnalog(BTN_ID_ANALOG_LEFT, BTN_ID_ANALOG_RIGHT, val, tick + PAD_REPEAT_DELAY);
			} else if (axis == AXIS_LY) {
				pad.laxis.y = val;
				PAD_setAnalog(BTN_ID_ANALOG_UP, BTN_ID_ANALOG_DOWN, val, tick + PAD_REPEAT_DELAY);
			} else if (axis == AXIS_RX)
				pad.raxis.x = val;
			else if (axis == AXIS_RY)
				pad.raxis.y = val;

			// axis will fire off what looks like a release
			// before the first press but you can't release
			// a button that wasn't pressed
			if (!pressed && btn != BTN_NONE && !(pad.is_pressed & btn)) {
				btn = BTN_NONE;
			}
		} else if (event.type == SDL_QUIT) {
			PWR_terminate();
		} else if (event.type == SDL_JOYDEVICEADDED || event.type == SDL_JOYDEVICEREMOVED) {
			PAD_update(&event);
		}

		if (btn == BTN_NONE)
			continue;

		// One place both translation branches (keyboard CODE_*, joystick
		// JOY_*) converge to apply btn/id to the pad,
		// so a single swap here covers them all. Placed after the BTN_NONE guard
		// so the hat branch — which exits its loop with id == BTN_ID_A and forces
		// btn = BTN_NONE — can't be resurrected into a phantom face press.
		PAD_applyLayout(&btn, &id);

		if (!pressed)
			padRelease(btn);
		else if ((pad.is_pressed & btn) == BTN_NONE)
			padPress(btn, id, tick + PAD_REPEAT_DELAY);
	}

	if (lid.has_lid && PLAT_lidChanged(NULL))
		pad.just_released |= BTN_SLEEP;
}
FALLBACK_IMPLEMENTATION int PLAT_shouldWake(void) {
	int lid_open = 1; // assume open by default
	if (lid.has_lid && PLAT_lidChanged(&lid_open) && lid_open)
		return 1;

	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		if (event.type == SDL_KEYUP) {
			int code = event.key.keysym.scancode;
			if ((BTN_WAKE == BTN_POWER && code == CODE_POWER) || (BTN_WAKE == BTN_MENU && (code == CODE_MENU || code == CODE_MENU_ALT))) {
				// ignore input while lid is closed
				if (lid.has_lid && !lid.is_open)
					return 0; // do it here so we eat the input
				return 1;
			}
		} else if (event.type == SDL_JOYBUTTONUP) {
			int joy = event.jbutton.button;
			if ((BTN_WAKE == BTN_POWER && joy == JOY_POWER) || (BTN_WAKE == BTN_MENU && (joy == JOY_MENU || joy == JOY_MENU_ALT))) {
				// ignore input while lid is closed
				if (lid.has_lid && !lid.is_open)
					return 0; // do it here so we eat the input
				return 1;
			}
		}
	}
	return 0;
}

int PAD_anyJustPressed(void) {
	return pad.just_pressed != BTN_NONE;
}
int PAD_anyPressed(void) {
	return pad.is_pressed != BTN_NONE;
}
int PAD_anyJustReleased(void) {
	return pad.just_released != BTN_NONE;
}

int PAD_justPressed(int btn) {
	return pad.just_pressed & btn;
}
int PAD_isPressed(int btn) {
	return pad.is_pressed & btn;
}
int PAD_justReleased(int btn) {
	return pad.just_released & btn;
}
int PAD_justRepeated(int btn) {
	return pad.just_repeated & btn;
}

// Per-button tap state is passed in by each wrapper so the buttons don't share
// statics — GameList_handleInput() tap-checks several in the same frame.
static int PAD_tappedBtn(int btn, uint32_t now, uint32_t* press_start, int* ignore) {
#define MENU_DELAY 250 // also in PWR_update()
	if (PAD_justPressed(btn)) {
		*ignore = 0;
		*press_start = now;
	}
	// A press of another key while this one is held (its press frame too) makes it a combo, so the eventual release is
	// not a "tap": a volume press under the brightness/colortemp modifier is an adjustment (disabled modifiers are
	// BTN_NONE == 0, which never equals a real button bit); LEFT / RIGHT under SELECT steps nextui's page layout, which
	// must not also open the Game Switcher.
	if (PAD_isPressed(btn) &&
		(((btn == BTN_MOD_BRIGHTNESS || btn == BTN_MOD_COLORTEMP) &&
		  (PAD_justPressed(BTN_MOD_PLUS) || PAD_justPressed(BTN_MOD_MINUS))) ||
		 (btn == BTN_SELECT && (PAD_justPressed(BTN_LEFT) || PAD_justPressed(BTN_RIGHT)))))
		*ignore = 1;
	return PAD_justReleased(btn) && PadTap_isTap(*press_start, now, *ignore, MENU_DELAY);
}

int PAD_tappedMenu(uint32_t now) {
	static uint32_t press_start = 0;
	static int ignore = 0;
	return PAD_tappedBtn(BTN_MENU, now, &press_start, &ignore);
}

int PAD_tappedSelect(uint32_t now) {
	static uint32_t press_start = 0;
	static int ignore = 0;
	return PAD_tappedBtn(BTN_SELECT, now, &press_start, &ignore);
}

int PAD_tappedStart(uint32_t now) {
	static uint32_t press_start = 0;
	static int ignore = 0;
	return PAD_tappedBtn(BTN_START, now, &press_start, &ignore);
}

int PAD_longPressedMenu(uint32_t now) {
#define MENU_LONG_PRESS_DELAY 500
	static uint32_t press_start = 0;
	static int fired = 0;
	static int ignored = 0;

	if (PAD_justPressed(BTN_MENU)) {
		press_start = now;
		fired = 0;
		ignored = 0;
	}

	if (PAD_isPressed(BTN_MENU) && (PAD_isPressed(BTN_PLUS) || PAD_isPressed(BTN_MINUS))) {
		ignored = 1;
	}

	if (PAD_isPressed(BTN_MENU) && !fired && !ignored && now - press_start >= MENU_LONG_PRESS_DELAY) {
		fired = 1;
		return 1;
	}

	return 0;
}
