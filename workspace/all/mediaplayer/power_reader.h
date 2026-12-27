#ifndef __POWER_READER_H__
#define __POWER_READER_H__

#include "power_key.h"

// Reads the power button from the input devices while an external player owns
// the screen and nothing polls PAD.

// Open the devices there are now; presses within the next ignore_ms don't count.
// Opening again drops everything still unread.
void PowerReader_open(int ignore_ms);

// Never blocks.
PowerKeyAction PowerReader_poll(void);

void PowerReader_close(void);

#endif
