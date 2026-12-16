// Host-side tests for opts_rows.c: an emulator option's choices as a Settings row shows them, and the choice behind a
// value. Run via run_tests.sh.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "emu_overlay_cfg.h"
#include "opts_rows.h"

static void test_bool(void) {
	EmuOvlItem it = {.type = EMU_OVL_TYPE_BOOL};
	OptsChoices c;
	assert(opts_choices(&it, &c));
	assert(c.count == 2);
	assert(strcmp(c.labels[0], "Off") == 0 && strcmp(c.labels[1], "On") == 0); // a switch
	assert(c.values[0] == 0 && c.values[1] == 1);
	assert(opts_choice_index(&c, 1) == 1);
	opts_choices_free(&c);
	assert(c.count == 0 && c.labels == NULL);
}

// A schema label where there is one, the formatted value where it is ""
static void test_cycle_labels(void) {
	int values[] = {0, 2, 4};
	char l0[] = "Low", l1[] = "", l2[] = "High";
	char* labels[] = {l0, l1, l2};
	EmuOvlItem it = {.type = EMU_OVL_TYPE_CYCLE, .values = values, .labels = labels, .value_count = 3};
	OptsChoices c;
	assert(opts_choices(&it, &c));
	assert(c.count == 3);
	assert(strcmp(c.labels[0], "Low") == 0);
	assert(strcmp(c.labels[1], "2") == 0); // formatted
	assert(strcmp(c.labels[2], "High") == 0);
	assert(c.values[1] == 2);
	assert(opts_choice_index(&c, 4) == 2);
	assert(opts_choice_index(&c, 3) == 1 || opts_choice_index(&c, 3) == 2); // not listed: the nearest
	assert(opts_choice_index(&c, -10) == 0);
	opts_choices_free(&c);
}

// Every step from min to max
static void test_int_range(void) {
	EmuOvlItem it = {.type = EMU_OVL_TYPE_INT, .int_min = -4, .int_max = 5, .int_step = 1};
	OptsChoices c;
	assert(opts_choices(&it, &c));
	assert(c.count == 10);
	assert(c.values[0] == -4 && c.values[9] == 5);
	assert(strcmp(c.labels[4], "0") == 0);
	assert(opts_choice_index(&c, 0) == 4);
	opts_choices_free(&c);

	EmuOvlItem stepped = {.type = EMU_OVL_TYPE_INT, .int_min = 0, .int_max = 100, .int_step = 25};
	assert(opts_choices(&stepped, &c));
	assert(c.count == 5 && c.values[4] == 100);
	assert(opts_choice_index(&c, 60) == 2); // between steps: the nearest (50)
	opts_choices_free(&c);
}

static void test_nothing(void) {
	OptsChoices c;
	EmuOvlItem empty = {.type = EMU_OVL_TYPE_ENUM, .value_count = 0};
	assert(!opts_choices(&empty, &c));
	assert(c.count == 0);
	EmuOvlItem backwards = {.type = EMU_OVL_TYPE_INT, .int_min = 5, .int_max = 1, .int_step = 1};
	assert(!opts_choices(&backwards, &c));
	assert(!opts_choices(NULL, &c));
	assert(opts_choice_index(&c, 3) == -1);
	opts_choices_free(&c); // safe on empty
}

int main(void) {
	test_bool();
	test_cycle_labels();
	test_int_range();
	test_nothing();
	printf("test_opts_rows: all passed\n");
	return 0;
}
