// make -C workspace/desktop test
// The desktop keyboard CODE_* values (desktop_keys.h) against the real device headers'
// availability. Built twice: against the tg5040 wrapper (-DTEST_TG5040) and the tg5050
// wrapper (-DTEST_TG5050).
#include <assert.h>
#include <stdio.h>

#include <SDL_scancode.h>

#include "defines.h"

int is_brick = 0;
int is_brickpro = 0;

// every CODE_* value the keyboard branch of PAD_poll compares against, so one key can't
// match two buttons in its if/else chain
static void assert_no_duplicates(void) {
	int codes[] = {CODE_UP, CODE_DOWN, CODE_LEFT, CODE_RIGHT, CODE_A, CODE_B, CODE_X, CODE_Y,
				   CODE_START, CODE_SELECT, CODE_MENU, CODE_MENU_ALT, CODE_L1, CODE_L2, CODE_L3, CODE_L4,
				   CODE_R1, CODE_R2, CODE_R3, CODE_R4, CODE_PLUS, CODE_MINUS, CODE_POWER, CODE_POWEROFF,
				   CODE_HOME};
	int n = sizeof(codes) / sizeof(codes[0]);
	for (int i = 0; i < n; i++) {
		if (codes[i] == CODE_NA)
			continue;
		for (int j = i + 1; j < n; j++)
			assert(codes[i] != codes[j]);
	}
}

// the buttons every device has
static void assert_common(void) {
	assert(CODE_UP == SDL_SCANCODE_UP);
	assert(CODE_DOWN == SDL_SCANCODE_DOWN);
	assert(CODE_LEFT == SDL_SCANCODE_LEFT);
	assert(CODE_RIGHT == SDL_SCANCODE_RIGHT);
	assert(CODE_A == SDL_SCANCODE_X);
	assert(CODE_B == SDL_SCANCODE_Z);
	assert(CODE_X == SDL_SCANCODE_S);
	assert(CODE_Y == SDL_SCANCODE_A);
	assert(CODE_L1 == SDL_SCANCODE_Q);
	assert(CODE_R1 == SDL_SCANCODE_W);
	assert(CODE_L2 == SDL_SCANCODE_1);
	assert(CODE_R2 == SDL_SCANCODE_2);
	assert(CODE_SELECT == SDL_SCANCODE_RSHIFT);
	assert(CODE_START == SDL_SCANCODE_RETURN);
	assert(CODE_MENU == SDL_SCANCODE_ESCAPE);
	assert(CODE_PLUS == SDL_SCANCODE_EQUALS);
	assert(CODE_MINUS == SDL_SCANCODE_MINUS);
	assert(CODE_POWER == SDL_SCANCODE_P);
	assert(CODE_MENU_ALT == CODE_NA);
	assert(CODE_POWEROFF == CODE_NA);
	assert(HAS_POWER_BUTTON);
	assert(HAS_MENU_BUTTON);
	assert_no_duplicates();
}

int main(void) {
#if defined(TEST_TG5040)
	// Brick: FN1/FN2 on L3/R3, no L4/R4, no Home
	is_brick = 1;
	is_brickpro = 0;
	assert_common();
	assert(CODE_L3 == SDL_SCANCODE_3);
	assert(CODE_R3 == SDL_SCANCODE_4);
	assert(CODE_L4 == CODE_NA);
	assert(CODE_R4 == CODE_NA);
	assert(CODE_HOME == CODE_NA);
	assert(HAS_HOME_BUTTON == 0);

	// Brick Pro: stick clicks on L3/R3, FN on L4/R4, Home
	is_brick = 0;
	is_brickpro = 1;
	assert_common();
	assert(CODE_L3 == SDL_SCANCODE_3);
	assert(CODE_R3 == SDL_SCANCODE_4);
	assert(CODE_L4 == SDL_SCANCODE_5);
	assert(CODE_R4 == SDL_SCANCODE_6);
	assert(CODE_HOME == SDL_SCANCODE_H);
	assert(HAS_HOME_BUTTON == 1);

	// Smart Pro (tg5040, neither flag; not a desktop target): the device header gives it
	// no L3/R3/L4/R4/Home joystick buttons, so neither does the keyboard
	is_brick = 0;
	is_brickpro = 0;
	assert_common();
	assert(CODE_L3 == CODE_NA);
	assert(CODE_R3 == CODE_NA);
	assert(CODE_L4 == CODE_NA);
	assert(CODE_R4 == CODE_NA);
	assert(CODE_HOME == CODE_NA);
	assert(HAS_HOME_BUTTON == 0);
	printf("test_keys (tg5040): ok\n");
#elif defined(TEST_TG5050)
	// Smart Pro S: L3/R3 stick clicks and a Home key (the device's CODE_HOME), no L4/R4
	assert_common();
	assert(CODE_L3 == SDL_SCANCODE_3);
	assert(CODE_R3 == SDL_SCANCODE_4);
	assert(CODE_L4 == CODE_NA);
	assert(CODE_R4 == CODE_NA);
	assert(CODE_HOME == SDL_SCANCODE_H);
	assert(HAS_HOME_BUTTON == 1);
	printf("test_keys (tg5050): ok\n");
#else
#error "build with -DTEST_TG5040 or -DTEST_TG5050"
#endif
	return 0;
}
