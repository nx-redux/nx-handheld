#pragma once

#include <stddef.h>
#include <stdint.h>
#include "libretro.h"

// the GPU cores' HUD buffer, freed by Video_cleanup
extern uint32_t* hwr_hud;
extern size_t hwr_hud_len;

void drawDebugHud(const void* data, unsigned width, unsigned height, size_t pitch, enum retro_pixel_format fmt);
int video_hw_hud_prepare(unsigned width, unsigned height, unsigned present,
						 const void** out_rgba, int* out_w, int* out_h);
void video_hw_hud(unsigned width, unsigned height, unsigned present);
