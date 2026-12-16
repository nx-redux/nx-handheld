#ifndef OPTS_ROWS_H
#define OPTS_ROWS_H

#include <stdbool.h>

#include "emu_overlay_cfg.h"

// An emulator option as a Settings row's choices (no SDL): the labels the row shows and the internal value behind
// each, in order. BOOL: Off / On (a switch). CYCLE / ENUM: the schema's values, each named by its label, or by the
// formatted value when the schema gives none. INT: every value from int_min to int_max by int_step (at most
// OPTS_ROWS_MAX_INT_CHOICES), formatted. The strings and arrays are heap-owned: opts_choices_free.
#define OPTS_ROWS_MAX_INT_CHOICES 4096

typedef struct {
	const char** labels;
	int* values;
	int count;
	char** owned; // the formatted labels this owns (count entries, NULL where the label is the schema's)
} OptsChoices;

// Fills *out for item; false (and *out empty) when there is nothing to choose or memory ran out.
bool opts_choices(const EmuOvlItem* item, OptsChoices* out);
void opts_choices_free(OptsChoices* c);

// The choice showing `value`: its index, else the nearest value's (an INT between steps, a value the schema doesn't
// list), else 0. -1 for no choices.
int opts_choice_index(const OptsChoices* c, int value);

#endif
