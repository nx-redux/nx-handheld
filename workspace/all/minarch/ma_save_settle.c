#include "ma_save_settle.h"

bool SaveSettle_due(SaveSettle* s, uint64_t hash, uint32_t now_ms, bool on_card) {
	if (!s->started || hash != s->hash) {
		s->changed = s->started;
		s->started = true;
		s->failed = false;
		s->hash = hash;
		s->since = now_ms;
		return false;
	}
	return s->changed && !s->failed && !on_card && now_ms - s->since >= SAVE_SETTLE_MS;
}

void SaveSettle_gap(SaveSettle* s, uint32_t gap_ms, uint32_t now_ms) {
	if (gap_ms > SAVE_SETTLE_GAP_MS)
		s->since = now_ms;
}

void SaveSettle_rebase(SaveSettle* s, uint64_t hash, uint32_t now_ms) {
	*s = (SaveSettle){.started = true, .hash = hash, .since = now_ms};
}

void SaveSettle_failed(SaveSettle* s, uint64_t hash) {
	if (hash == s->hash)
		s->failed = true;
}
