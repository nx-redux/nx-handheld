#pragma once

#include <stdbool.h>
#include <stdint.h>

uint32_t normalize_vk_format(uint32_t vk_fmt);
void wait_slot(uint32_t idx);
void destroy_slots(void);
bool submit_copy_to_slot(uint32_t slot, unsigned w, unsigned h, int* out_sync_fd);
