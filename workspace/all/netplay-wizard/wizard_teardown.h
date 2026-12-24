// Undoing the network state a session set up: the in-wizard cancel, the start-up heal and --cleanup.
#ifndef WIZARD_TEARDOWN_H
#define WIZARD_TEARDOWN_H

#include <stdbool.h>
#include <stdint.h>

#include "wizard.h"

// Hard ceiling on ONE teardown episode, measured from the entry point that
// started it (--cleanup, the start-up heal, or a cancel arm) and covering
// everything that follows, orphan AP stop included. The arithmetic in
// wiz_teardown()'s header lands under this on every path; this is what makes
// the bound hold anyway when a step overruns the estimate.
#define WIZ_TEARDOWN_BUDGET_MS 19000

uint32_t wiz_now_ms(void);
bool wiz_orphan_ap_present(void);
void wiz_stop_hotspot_orphan(void);
void wiz_teardown(const WizSession* s, bool interactive, uint32_t deadline);
void wiz_reclaim_session(const char* path, uint32_t deadline);
int run_cleanup(const WizArgs* a);

#endif
