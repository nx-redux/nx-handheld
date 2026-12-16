// Host unit test for ui_layout_profile.h (pure, no SDL): each device's layout choices. Run via run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include "../ui_layout_profile.h"

static void test_small_screen(void) {
	assert(UILayout_profile(UI_DEVICE_BRICK).small_screen == true);
	assert(UILayout_profile(UI_DEVICE_BRICKPRO).small_screen == false);
	assert(UILayout_profile(UI_DEVICE_SMARTPRO).small_screen == false);
}

static void test_panel_width(void) {
	assert(UILayout_profile(UI_DEVICE_BRICK).layout_panel_w_dp == 300);
	assert(UILayout_profile(UI_DEVICE_BRICKPRO).layout_panel_w_dp == 300);
	assert(UILayout_profile(UI_DEVICE_SMARTPRO).layout_panel_w_dp == 300);
}

static void test_menu_rows(void) {
	assert(UILayout_profile(UI_DEVICE_BRICK).menu_rows_one_column == 9);
	assert(UILayout_profile(UI_DEVICE_BRICKPRO).menu_rows_one_column == 11);
	assert(UILayout_profile(UI_DEVICE_SMARTPRO).menu_rows_one_column == 11);
}

static void test_home_grid_cols(void) {
	assert(UILayout_profile(UI_DEVICE_BRICK).home_grid_cols == 4);
	assert(UILayout_profile(UI_DEVICE_BRICKPRO).home_grid_cols == 0);
	assert(UILayout_profile(UI_DEVICE_SMARTPRO).home_grid_cols == 0);
}

int main(void) {
	test_small_screen();
	test_panel_width();
	test_menu_rows();
	test_home_grid_cols();
	printf("test_layout_profile: all passed\n");
	return 0;
}
