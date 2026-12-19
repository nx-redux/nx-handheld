// home_carousel_layout.c — Home's Carousel items and D-pad (home_carousel_layout.h). SDL-free.
#include "home_carousel_layout.h"

static void push(HomeCarRow* out, int* n, int cap, HomeCarKind kind, int ref) {
	if (*n < cap)
		out[(*n)++] = (HomeCarRow){kind, ref};
}

int HomeCar_rows(const HomeCarIn* in, HomeCarRow* out, int cap) {
	int n = 0;
	bool cards = in->stats && in->has_continue;
	push(out, &n, cap, HOMECAR_ALL, 0);
	if (cards && in->most_has_time)
		push(out, &n, cap, HOMECAR_MOST, 0);
	if (cards)
		push(out, &n, cap, HOMECAR_MONTH, 0);
	push(out, &n, cap, in->has_continue ? HOMECAR_CONTINUE : HOMECAR_PICK, 0);
	for (int i = 0; i < in->npins; i++)
		push(out, &n, cap, HOMECAR_PIN, i);
	for (int i = 0; i < in->nshelf; i++)
		push(out, &n, cap, HOMECAR_SHELF, i);
	return n;
}

int HomeCar_initial(const HomeCarRow* rows, int n) {
	for (int i = 0; i < n; i++)
		if (rows[i].kind == HOMECAR_CONTINUE || rows[i].kind == HOMECAR_PICK)
			return i;
	return 0;
}

static HomeCarMove stay(void) {
	return (HomeCarMove){HOMECAR_STAY, 0, 0};
}
static HomeCarMove to(int index) {
	return (HomeCarMove){HOMECAR_TO, index, 0};
}
static HomeCarMove tab(int dir) {
	return (HomeCarMove){HOMECAR_SWITCH_TAB, 0, dir};
}

// The item the tools were entered from, kept in the row.
static HomeCarMove backTo(int back, int count) {
	if (back > count - 1)
		back = count - 1;
	return to(back < 0 ? 0 : back);
}

HomeCarMove HomeCar_step(int index, int count, HomeDir dir, int strip_first, int strip_last, int back, bool vertical) {
	bool strip = strip_first <= strip_last;
	if (strip && index >= strip_first && index <= strip_last) {
		switch (dir) {
		case HOME_DIR_LEFT:
			return index > strip_first ? to(index - 1) : tab(-1);
		case HOME_DIR_RIGHT:
			return index < strip_last ? to(index + 1) : tab(1);
		case HOME_DIR_UP:
			return backTo(back, count);
		case HOME_DIR_DOWN:
			return vertical ? stay() : backTo(back, count);
		}
		return stay();
	}
	if (vertical) {
		switch (dir) {
		case HOME_DIR_UP:
			return index > 0 ? to(index - 1) : stay();
		case HOME_DIR_DOWN:
			if (index < count - 1)
				return to(index + 1);
			return strip ? to(strip_first) : stay();
		case HOME_DIR_LEFT:
			return tab(-1);
		case HOME_DIR_RIGHT:
			return tab(1);
		}
		return stay();
	}
	switch (dir) {
	case HOME_DIR_LEFT:
		return index > 0 ? to(index - 1) : tab(-1);
	case HOME_DIR_RIGHT:
		return index < count - 1 ? to(index + 1) : tab(1);
	case HOME_DIR_UP:
	case HOME_DIR_DOWN:
		return strip ? to(strip_first + (strip_last - strip_first) / 2) : stay();
	}
	return stay();
}
