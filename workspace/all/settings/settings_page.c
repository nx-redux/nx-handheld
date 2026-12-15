#include <stddef.h>

#include "settings_page.h"

// ============================================
// Visible Item Helpers
// ============================================

int settings_page_visible_count(SettingsPage* page) {
	int count = 0;
	for (int i = 0; i < page->item_count; i++) {
		if (page->items[i].visible)
			count++;
	}
	return count;
}

SettingItem* settings_page_visible_item(SettingsPage* page, int visible_idx) {
	int count = 0;
	for (int i = 0; i < page->item_count; i++) {
		if (!page->items[i].visible)
			continue;
		if (count == visible_idx)
			return &page->items[i];
		count++;
	}
	return NULL;
}

int settings_page_actual_to_visible(SettingsPage* page, int actual_idx) {
	int count = 0;
	for (int i = 0; i < page->item_count; i++) {
		if (!page->items[i].visible)
			continue;
		if (i == actual_idx)
			return count;
		count++;
	}
	return -1;
}

// ============================================
// The cursor (never on a group label)
// ============================================

static int selectable(SettingsPage* page, int visible_idx) {
	SettingItem* item = settings_page_visible_item(page, visible_idx);
	return item && item->type != ITEM_SECTION;
}

int settings_page_step(SettingsPage* page, int visible_idx, int dir) {
	int n = settings_page_visible_count(page);
	if (n <= 0)
		return -1;
	dir = dir < 0 ? -1 : 1;
	if (visible_idx < 0 || visible_idx >= n)
		visible_idx = dir > 0 ? -1 : n; // no selection: from the top going down, the bottom going up
	// every row once, the start itself last (the only selectable row stays put); never more
	for (int k = 1; k <= n; k++) {
		int i = ((visible_idx + k * dir) % n + n) % n;
		if (selectable(page, i))
			return i;
	}
	return -1;
}

int settings_page_settle(SettingsPage* page) {
	int n = settings_page_visible_count(page);
	if (n <= 0)
		return -1;
	if (page->selected >= n)
		page->selected = n - 1;
	if (page->selected < 0)
		page->selected = 0;
	if (selectable(page, page->selected))
		return page->selected;
	for (int i = page->selected + 1; i < n; i++) { // a label: the rows it names follow it
		if (selectable(page, i))
			return page->selected = i;
	}
	for (int i = page->selected - 1; i >= 0; i--) {
		if (selectable(page, i))
			return page->selected = i;
	}
	return -1;
}

// ============================================
// A value row's value
// ============================================

void settings_item_sync(SettingItem* item) {
	if (!item || (item->type != ITEM_CYCLE && item->type != ITEM_COLOR) || !item->get_value)
		return;

	int val = item->get_value();

	if (item->values) {
		// Find matching value in values array
		for (int i = 0; i < item->label_count; i++) {
			if (item->values[i] == val) {
				item->current_idx = i;
				return;
			}
		}
	} else {
		// Direct mapping: idx = value
		if (val >= 0 && val < item->label_count)
			item->current_idx = val;
	}
}

void settings_item_set_index(SettingItem* item, int idx) {
	if (!item || (item->type != ITEM_CYCLE && item->type != ITEM_COLOR) || item->label_count <= 0 || idx < 0 ||
		idx >= item->label_count)
		return;
	item->current_idx = idx;
	int val = item->values ? item->values[idx] : idx;
	if (item->set_value)
		item->set_value(val);
	settings_item_sync(item); // setter may refuse (e.g. cancelled PIN setup)
}

void settings_item_step(SettingItem* item, int delta) {
	if (!item || (item->type != ITEM_CYCLE && item->type != ITEM_COLOR) || item->label_count <= 0)
		return;
	int n = item->label_count;
	settings_item_set_index(item, ((item->current_idx + delta) % n + n) % n);
}

int settings_index_step_clamped(int cur, int delta, int count) {
	if (count < 1)
		return 0;
	if (cur < 0)
		cur = 0;
	if (cur > count - 1)
		cur = count - 1;
	long next = (long)cur + delta;
	if (next < 0)
		next = 0;
	if (next > count - 1)
		next = count - 1;
	return (int)next;
}

int settings_item_step_clamped(SettingItem* item, int delta) {
	if (!item || (item->type != ITEM_CYCLE && item->type != ITEM_COLOR) || item->label_count <= 0)
		return 0;
	int next = settings_index_step_clamped(item->current_idx, delta, item->label_count);
	if (next == item->current_idx)
		return 0;
	settings_item_set_index(item, next);
	return 1;
}
