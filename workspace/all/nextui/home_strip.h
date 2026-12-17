#ifndef HOME_STRIP_H
#define HOME_STRIP_H

// A game title as Home's Most played card and name line show it. SDL-free, host-tested by
// common/tests/test_home_strip.c.

#include <stddef.h>

// A title without its region, version and dump tags: every (…) and […] group goes, then the spaces are squeezed.
void HomeStrip_cleanTitle(const char* in, char* out, size_t size);

#endif
