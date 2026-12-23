#include "grid_motion.h"

#include "ui_ease.h"

#include <math.h>

static bool running(const Tween* t, Uint32 ms) {
	return t->active && tweenProgress(t, ms) < 1.0f;
}

float GridMotion_scroll(const GridMotion* m) {
	if (!m->scroll.active)
		return m->to;
	return m->from + (m->to - m->from) * UI_easeStandard(tweenProgress(&m->scroll, m->scroll_ms));
}

float GridMotion_look(const GridMotion* m) {
	return tweenProgress(&m->look, GRIDMOTION_LOOK_MS);
}

void GridMotion_scrollTo(GridMotion* m, float target) {
	if (fabsf(target - m->to) <= 0.001f)
		return;
	m->scroll_again = running(&m->scroll, m->scroll_ms);
	m->from = GridMotion_scroll(m);
	m->to = target;
	tweenStart(&m->scroll);
	if (!m->scroll.active)
		m->from = m->to;
}

void GridMotion_startLook(GridMotion* m) {
	m->look_again = running(&m->look, GRIDMOTION_LOOK_MS);
	tweenStart(&m->look);
}

void GridMotion_focus(GridMotion* m, float target) {
	GridMotion_startLook(m);
	GridMotion_scrollTo(m, target);
}

void GridMotion_snap(GridMotion* m, float target) {
	m->scroll.active = m->look.active = false;
	m->from = m->to = target;
}

bool GridMotion_tick(GridMotion* m) {
	bool scrolled = tweenTick(&m->scroll, m->scroll_ms);
	bool looked = tweenTick(&m->look, GRIDMOTION_LOOK_MS);
	if (scrolled && !m->scroll.active)
		m->from = m->to;
	return scrolled || looked;
}
