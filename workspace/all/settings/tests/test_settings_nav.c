// Host-compiled unit test for settings_page.c: the cursor never lands on a group label row (ITEM_SECTION), and a value
// row changes through settings_item_set_index / settings_item_step.
// Built by workspace/all/common/tests/run_tests.sh (and settings/tests/run_tests.sh).
#include <assert.h>
#include <stdio.h>
#include "../settings_page.h"

static SettingsPage make_page(SettingItem* items, int count) {
	SettingsPage p = {0};
	p.items = items;
	p.item_count = count;
	p.dynamic_start = -1;
	return p;
}

// A value row's setter and getter (settings_item_set_index / settings_item_step): the stored value, how many times the
// setter ran, and a value the setter refuses (it then keeps the old one, as a cancelled PIN setup does).
static int stored = 0, set_calls = 0, refuse = -999;
static int get_stored(void) {
	return stored;
}
static void set_stored(int v) {
	set_calls++;
	if (v != refuse)
		stored = v;
}

static void test_item_values(void) {
	static const char* labels[] = {"Off", "Low", "Mid", "High"};
	static int values[] = {0, 10, 20, 30};
	SettingItem it = ITEM_CYCLE_INIT("Level", NULL, labels, 4, values, get_stored, set_stored, NULL);

	stored = 20;
	settings_item_sync(&it);
	assert(it.current_idx == 2);

	// the picker's choice: the label's value through the setter, then the getter's word
	set_calls = 0;
	settings_item_set_index(&it, 3);
	assert(stored == 30 && it.current_idx == 3 && set_calls == 1);
	// out of range / no item: nothing
	settings_item_set_index(&it, 4);
	settings_item_set_index(&it, -1);
	settings_item_set_index(NULL, 0);
	assert(stored == 30 && it.current_idx == 3 && set_calls == 1);
	// a refused value: the row shows what the setter kept
	refuse = 0;
	settings_item_set_index(&it, 0);
	assert(stored == 30 && it.current_idx == 3 && set_calls == 2);
	refuse = -999;

	// steps wrap both ways (A's flip +1, LEFT/RIGHT +-1, L1/R1 +-10)
	settings_item_step(&it, +1);
	assert(it.current_idx == 0 && stored == 0);
	settings_item_step(&it, -1);
	assert(it.current_idx == 3 && stored == 30);
	settings_item_step(&it, +10); // 3 + 10 = 13 -> 1
	assert(it.current_idx == 1 && stored == 10);
	settings_item_step(&it, -10); // 1 - 10 = -9 -> 3
	assert(it.current_idx == 3 && stored == 30);

	// without values the index is the value; a COLOR steps the same way
	SettingItem c = ITEM_COLOR_INIT("Colour", NULL, labels, 4, NULL, get_stored, set_stored, NULL);
	stored = 1;
	settings_item_sync(&c);
	assert(c.current_idx == 1);
	settings_item_step(&c, +1);
	assert(c.current_idx == 2 && stored == 2);

	// a two-label switch flips with +1 either way round
	static const char* onoff[] = {"Off", "On"};
	SettingItem sw = ITEM_CYCLE_INIT("Switch", NULL, onoff, 2, NULL, get_stored, set_stored, NULL);
	stored = 0;
	settings_item_sync(&sw);
	settings_item_step(&sw, 1);
	assert(sw.current_idx == 1 && stored == 1);
	settings_item_step(&sw, 1);
	assert(sw.current_idx == 0 && stored == 0);

	// editing stops at the ends (no wrap), L1/R1's 10 clamps
	assert(settings_index_step_clamped(0, -1, 4) == 0);
	assert(settings_index_step_clamped(3, +1, 4) == 3);
	assert(settings_index_step_clamped(1, +10, 4) == 3);
	assert(settings_index_step_clamped(2, -10, 4) == 0);
	assert(settings_index_step_clamped(1, +1, 4) == 2);
	assert(settings_index_step_clamped(9, -1, 4) == 2); // out of range: clamped first
	assert(settings_index_step_clamped(0, 1, 0) == 0);
	stored = 30;
	settings_item_sync(&it); // index 3, the last
	set_calls = 0;
	assert(settings_item_step_clamped(&it, +1) == 0 && it.current_idx == 3 && set_calls == 0);
	assert(settings_item_step_clamped(&it, -10) == 1 && it.current_idx == 0 && stored == 0 && set_calls == 1);
	assert(settings_item_step_clamped(&it, -1) == 0 && it.current_idx == 0 && set_calls == 1);
	assert(settings_item_step_clamped(&it, +2) == 1 && it.current_idx == 2 && stored == 20);

	// not a value row: untouched
	SettingItem b = ITEM_BUTTON_INIT("B", NULL, NULL);
	set_calls = 0;
	settings_item_step(&b, 1);
	settings_item_set_index(&b, 0);
	assert(set_calls == 0 && b.current_idx == 0);
}

int main(void) {
	// visible: 0 SECTION, 1 A, 2 B, 3 SECTION, 4 C
	SettingItem items[] = {
		ITEM_SECTION_INIT("Tabs"),
		ITEM_BUTTON_INIT("A", NULL, NULL),
		ITEM_BUTTON_INIT("B", NULL, NULL),
		ITEM_SECTION_INIT("Every page"),
		ITEM_BUTTON_INIT("C", NULL, NULL),
	};
	SettingsPage page = make_page(items, 5);

	assert(items[0].type == ITEM_SECTION && items[0].visible == 1 && items[0].indent == 0);
	assert(settings_page_step(&page, 1, +1) == 2);	// A down -> B
	assert(settings_page_step(&page, 2, +1) == 4);	// B down -> C (over the label)
	assert(settings_page_step(&page, 4, +1) == 1);	// C down wraps -> A (over the first label)
	assert(settings_page_step(&page, 1, -1) == 4);	// A up wraps -> C
	assert(settings_page_step(&page, 4, -1) == 2);	// C up -> B (over the label)
	assert(settings_page_step(&page, -1, +1) == 1); // no selection yet: the first selectable row

	// page open: selection 0 (the label) settles on the first selectable row
	page.selected = 0;
	assert(settings_page_settle(&page) == 1 && page.selected == 1);
	// a selection left on a label (rows came and went) moves to the row under it
	page.selected = 3;
	assert(settings_page_settle(&page) == 4 && page.selected == 4);
	// past the end: clamped to the last row
	page.selected = 9;
	assert(settings_page_settle(&page) == 4 && page.selected == 4);
	page.selected = -3;
	assert(settings_page_settle(&page) == 1 && page.selected == 1);

	// hidden rows are skipped too: hide B -> visible 0 SECTION, 1 A, 2 SECTION, 3 C
	items[2].visible = 0;
	assert(settings_page_visible_count(&page) == 4);
	assert(settings_page_step(&page, 1, +1) == 3); // A down -> C
	assert(settings_page_step(&page, 3, -1) == 1); // C up -> A
	assert(settings_page_step(&page, 3, +1) == 1); // C down wraps -> A
	// a label with nothing after it but a label: the selection goes back up to the nearest row
	items[4].visible = 0; // visible: 0 SECTION, 1 A, 2 SECTION
	page.selected = 2;
	assert(settings_page_settle(&page) == 1 && page.selected == 1);
	// the only selectable row: stepping stays on it
	assert(settings_page_step(&page, 1, +1) == 1);
	assert(settings_page_step(&page, 1, -1) == 1);

	// only labels and hidden rows: no selectable row, no endless loop
	items[1].visible = 0; // visible: 0 SECTION, 1 SECTION
	assert(settings_page_step(&page, 0, +1) == -1);
	assert(settings_page_step(&page, 1, -1) == -1);
	assert(settings_page_step(&page, -1, +1) == -1);
	page.selected = 1;
	assert(settings_page_settle(&page) == -1);
	assert(page.selected >= 0 && page.selected < 2); // left in range for the renderer

	// an empty page
	SettingsPage empty = make_page(items, 0);
	assert(settings_page_step(&empty, 0, +1) == -1);
	empty.selected = 3; // e.g. a scanner page between scans: kept for when its rows come back
	assert(settings_page_settle(&empty) == -1 && empty.selected == 3);

	// a page without labels behaves as before: plain wrap
	SettingItem plain[] = {
		ITEM_BUTTON_INIT("X", NULL, NULL),
		ITEM_BUTTON_INIT("Y", NULL, NULL),
		ITEM_BUTTON_INIT("Z", NULL, NULL),
	};
	SettingsPage pp = make_page(plain, 3);
	assert(settings_page_step(&pp, 2, +1) == 0);
	assert(settings_page_step(&pp, 0, -1) == 2);
	assert(settings_page_step(&pp, 0, +1) == 1);
	pp.selected = 0;
	assert(settings_page_settle(&pp) == 0 && pp.selected == 0);

	test_item_values();

	printf("test_settings_nav: all passed\n");
	return 0;
}
