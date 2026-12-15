#include "opts_rows.h"

#include <stdlib.h>
#include <string.h>

static const char* opts_off_on[] = {"Off", "On"};

static bool opts_alloc(OptsChoices* c, int n) {
	c->labels = calloc((size_t)n, sizeof(*c->labels));
	c->values = calloc((size_t)n, sizeof(*c->values));
	c->owned = calloc((size_t)n, sizeof(*c->owned));
	if (!c->labels || !c->values || !c->owned) {
		opts_choices_free(c);
		return false;
	}
	c->count = n;
	return true;
}

// A formatted label for value, owned by c at slot k.
static bool opts_format(OptsChoices* c, int k, const EmuOvlItem* item, int value) {
	char buf[64];
	emu_ovl_cfg_format_value(item, value, buf, sizeof(buf));
	c->owned[k] = strdup(buf);
	if (!c->owned[k])
		return false;
	c->labels[k] = c->owned[k];
	return true;
}

bool opts_choices(const EmuOvlItem* item, OptsChoices* out) {
	memset(out, 0, sizeof(*out));
	if (!item)
		return false;
	switch (item->type) {
	case EMU_OVL_TYPE_BOOL:
		if (!opts_alloc(out, 2))
			return false;
		for (int k = 0; k < 2; k++) {
			out->labels[k] = opts_off_on[k];
			out->values[k] = k;
		}
		return true;
	case EMU_OVL_TYPE_CYCLE:
	case EMU_OVL_TYPE_ENUM:
		if (item->value_count <= 0 || !opts_alloc(out, item->value_count))
			return false;
		for (int k = 0; k < item->value_count; k++) {
			out->values[k] = item->values[k];
			if (item->labels[k] && item->labels[k][0])
				out->labels[k] = item->labels[k];
			else if (!opts_format(out, k, item, item->values[k])) {
				opts_choices_free(out);
				return false;
			}
		}
		return true;
	case EMU_OVL_TYPE_INT: {
		int step = item->int_step > 0 ? item->int_step : 1;
		if (item->int_max < item->int_min)
			return false;
		long span = ((long)item->int_max - item->int_min) / step + 1;
		int n = span > OPTS_ROWS_MAX_INT_CHOICES ? OPTS_ROWS_MAX_INT_CHOICES : (int)span;
		if (!opts_alloc(out, n))
			return false;
		for (int k = 0; k < n; k++) {
			out->values[k] = item->int_min + k * step;
			if (!opts_format(out, k, item, out->values[k])) {
				opts_choices_free(out);
				return false;
			}
		}
		return true;
	}
	}
	return false;
}

void opts_choices_free(OptsChoices* c) {
	if (!c)
		return;
	if (c->owned)
		for (int k = 0; k < c->count; k++)
			free(c->owned[k]);
	free(c->owned);
	free(c->labels);
	free(c->values);
	memset(c, 0, sizeof(*c));
}

int opts_choice_index(const OptsChoices* c, int value) {
	if (!c || c->count <= 0)
		return -1;
	int best = 0;
	long best_d = -1;
	for (int k = 0; k < c->count; k++) {
		long d = labs((long)c->values[k] - value);
		if (d == 0)
			return k;
		if (best_d < 0 || d < best_d) {
			best_d = d;
			best = k;
		}
	}
	return best;
}
