/*
 * Host test for ma_save_settle.c: when the save RAM is written during play.
 *   cc -std=gnu99 -Wall -Werror -fsanitize=address -g -I workspace/all/minarch \
 *      workspace/all/minarch/ma_save_settle.c workspace/all/minarch/tests/test_save_settle.c \
 *      -o /tmp/test_save_settle && /tmp/test_save_settle
 */
#include <stdio.h>
#include "ma_save_settle.h"

static int fails = 0;
#define CHECK(cond, msg)               \
	do {                               \
		if (cond) {                    \
			printf("PASS: %s\n", msg); \
		} else {                       \
			printf("FAIL: %s\n", msg); \
			fails++;                   \
		}                              \
	} while (0)

// Contents by hash; the wait is spelled out as 10 s, not taken from the header.
enum { LAUNCH = 100,
	   SAVE_1 = 200,
	   SAVE_2 = 300 };

int main(void) {
	SaveSettle s = {0};
	bool due = SaveSettle_due(&s, LAUNCH, 5000, false);
	due |= SaveSettle_due(&s, LAUNCH, 20000, false);
	due |= SaveSettle_due(&s, LAUNCH, 3600000, false);
	CHECK(!due, "a save the game never changed is not due, even when it is not on the card");

	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 1000, true);
	due = SaveSettle_due(&s, SAVE_1, 3000, false);
	due |= SaveSettle_due(&s, SAVE_1, 12999, false);
	CHECK(!due, "not due 1 ms before 10 s after the change");
	CHECK(SaveSettle_due(&s, SAVE_1, 13000, false), "due 10 s after the change");
	CHECK(!SaveSettle_due(&s, SAVE_1, 13000, true), "not due when it is on the card");

	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 0, true);
	SaveSettle_due(&s, SAVE_1, 2000, false);
	due = SaveSettle_due(&s, SAVE_2, 10000, false);
	due |= SaveSettle_due(&s, SAVE_2, 12000, false);
	due |= SaveSettle_due(&s, SAVE_2, 19999, false);
	CHECK(!due && SaveSettle_due(&s, SAVE_2, 20000, false), "a change inside the wait restarts it");

	s = (SaveSettle){0};
	due = false;
	for (uint32_t i = 0; i < 300; i++)
		due |= SaveSettle_due(&s, 1000 + i, i * 2000, false);
	CHECK(!due, "10 minutes of content that differs at every check: never due, the wait has no upper limit");

	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 0, true);
	SaveSettle_due(&s, SAVE_1, 2000, false);
	due = SaveSettle_due(&s, LAUNCH, 4000, true);
	CHECK(!due && !SaveSettle_due(&s, LAUNCH, 14000, true), "back to the launch content, on the card: not due");
	CHECK(SaveSettle_due(&s, LAUNCH, 14000, false), "back to the launch content, not on the card: due");

	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 0, true);
	SaveSettle_due(&s, SAVE_1, 2000, false);
	due = SaveSettle_due(&s, SAVE_1, 12000, false);
	SaveSettle_failed(&s, SAVE_1);
	CHECK(due && !SaveSettle_due(&s, SAVE_1, 14000, false) && !SaveSettle_due(&s, SAVE_1, 500000, false),
		  "content whose write failed is not due again");
	due = SaveSettle_due(&s, SAVE_2, 502000, false);
	CHECK(!due && SaveSettle_due(&s, SAVE_2, 512000, false), "new content after a failed write is due once it settles");
	// the game saved again while the older content was being written
	SaveSettle_failed(&s, SAVE_1);
	CHECK(SaveSettle_due(&s, SAVE_2, 514000, false), "a failed write of older content does not hold back the new one");

	// a state loaded while the game's save was waiting
	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 0, true);
	SaveSettle_due(&s, SAVE_1, 2000, false);
	SaveSettle_rebase(&s, SAVE_2, 5000);
	due = SaveSettle_due(&s, SAVE_2, 6000, false);
	due |= SaveSettle_due(&s, SAVE_2, 60000, false);
	CHECK(!due, "content the frontend loaded is not due");
	due = SaveSettle_due(&s, SAVE_1, 62000, false);
	CHECK(!due && SaveSettle_due(&s, SAVE_1, 72000, false), "a change by the game after a load is due once it settles");

	// a resume at launch loads its state before the first check
	s = (SaveSettle){0};
	SaveSettle_rebase(&s, LAUNCH, 1000);
	due = SaveSettle_due(&s, SAVE_1, 3000, false);
	CHECK(!due && SaveSettle_due(&s, SAVE_1, 13000, false), "a first change after a resume at launch is due once it settles");

	// a core may report no save RAM (hash 0) until the game first saves
	s = (SaveSettle){0};
	SaveSettle_due(&s, 0, 0, true);
	SaveSettle_due(&s, 0, 2000, true);
	due = SaveSettle_due(&s, SAVE_1, 4000, false);
	CHECK(!due && SaveSettle_due(&s, SAVE_1, 14000, false), "save RAM that appears later is due once it settles");

	// checks 2 s apart, then the game is frozen for a minute
	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 0, true);
	SaveSettle_gap(&s, 2000, 2000);
	SaveSettle_due(&s, SAVE_1, 2000, false);
	SaveSettle_gap(&s, 60000, 62000);
	due = SaveSettle_due(&s, SAVE_1, 62000, false);
	for (uint32_t now = 64000; now < 72000; now += 2000) {
		SaveSettle_gap(&s, 2000, now);
		due |= SaveSettle_due(&s, SAVE_1, now, false);
	}
	CHECK(!due, "time the game was frozen does not count as settled");
	SaveSettle_gap(&s, 2000, 72000);
	CHECK(SaveSettle_due(&s, SAVE_1, 72000, false), "due 10 s after the game runs again, checks at their usual pace");

	// the change is seen 4 s before the counter wraps
	s = (SaveSettle){0};
	SaveSettle_due(&s, LAUNCH, 4294961296u, true);
	SaveSettle_due(&s, SAVE_1, 4294963296u, false);
	due = SaveSettle_due(&s, SAVE_1, 4294967295u, false);
	due |= SaveSettle_due(&s, SAVE_1, 5999, false);
	CHECK(!due && SaveSettle_due(&s, SAVE_1, 6000, false), "the 10 s are right across a tick counter wrap");

	printf("%s\n", fails ? "SOME TESTS FAILED" : "ALL TESTS PASSED");
	return fails ? 1 : 0;
}
