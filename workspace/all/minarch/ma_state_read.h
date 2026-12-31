#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Reading and taking a save state's data: plain C, host-tested by tests/test_state_read.c.

#define RASTATE_HEADER_SIZE 16
#define STATE_READ_MAX (256u << 20)

// Reads up to len bytes into buf: the count read, 0 at the end, -1 on error.
typedef int64_t (*StateReadFn)(void* stream, void* buf, size_t len);

// The size of a RASTATE file's MEM block (header "RASTATE<ver>MEM <le32>"), 0
// for raw core data. header is RASTATE_HEADER_SIZE bytes.
size_t State_memSize(const uint8_t* header);

// Reads the state data: [want] bytes when known, else to the end. The buffer is at least
// [min_size] (the core's serialize_size, zero-filled past the data) but grows past it, up
// to STATE_READ_MAX. *out_size is what to pass to unserialize: the data's own size, so a core
// that checks it refuses a state from another version instead of reading zero padding.
// NULL on a read error or a state over STATE_READ_MAX; free() the result.
void* State_readData(StateReadFn rd, void* stream, size_t min_size, size_t want, size_t* out_size);

// Takes a state with the core's retro_serialize_size and retro_serialize. A state can
// outgrow the size the core gave a moment before (native PICO-8 answers while a frame
// still runs): one that did not fit is taken once more at the new size. *out_size is
// the last size asked for, 0 when the core has no states. NULL on failure; free() the
// result.
void* State_snapshot(size_t (*size_of)(void), bool (*serialize)(void* data, size_t size), size_t* out_size);
