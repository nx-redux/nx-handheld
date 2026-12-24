#ifndef EMU_OVERLAY_CFG_INTERNAL_H
#define EMU_OVERLAY_CFG_INTERNAL_H

#include "emu_overlay_cfg.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

static inline void safe_strcpy(char* dst, size_t dst_size, const char* src) {
	if (!dst || dst_size == 0)
		return;
	if (!src) {
		dst[0] = '\0';
		return;
	}
	snprintf(dst, dst_size, "%s", src);
}

// Grow the item's parallel value/label/svalue arrays to hold at least `need`
// entries. On a partial realloc failure value_cap is left unchanged, so the
// arrays may disagree in capacity but every slot below value_cap stays valid.
static inline bool item_reserve_values(EmuOvlItem* item, int need) {
	if (need <= item->value_cap)
		return true;
	int cap = item->value_cap ? item->value_cap : 8;
	while (cap < need)
		cap *= 2;
	int* nv = realloc(item->values, (size_t)cap * sizeof(*nv));
	if (!nv)
		return false;
	item->values = nv;
	char** nl = realloc(item->labels, (size_t)cap * sizeof(*nl));
	if (!nl)
		return false;
	item->labels = nl;
	char** ns = realloc(item->svalues, (size_t)cap * sizeof(*ns));
	if (!ns)
		return false;
	item->svalues = ns;
	item->value_cap = cap;
	return true;
}

#endif // EMU_OVERLAY_CFG_INTERNAL_H
