// Desktop build: nextui's side of the shared-memory screen + input bridge with the
// desktop app (layout in nxdesktop_shm.h). nx_desktop.h sends nextui's
// SDL_RenderPresent/SDL_PollEvent calls here.
#ifndef DESKTOP_BRIDGE_H
#define DESKTOP_BRIDGE_H

#include <SDL2/SDL.h>

#include "nxdesktop_shm.h"

// Copies the composed frame (renderer output size, ARGB8888) into the shm and bumps
// frame_seq, then calls the real SDL_RenderPresent. A frame over the shm's size is not
// copied. Without the shm: SDL_RenderPresent only.
void DesktopBridge_present(SDL_Renderer* r);
// Turns the app's pending button events into SDL_KEYDOWN/SDL_KEYUP (keysym.scancode)
// on SDL's queue, then calls the real SDL_PollEvent. Without the shm: SDL_PollEvent only.
int DesktopBridge_pollEvent(SDL_Event* e);

// The attached shm, or NULL. Attaches on the first call (once; later calls do not
// retry): shm_open(getenv("NXDESKTOP_SHM") ?: NXDS_NAME, O_RDWR), checked for size,
// magic and version, and nextui_pid set.
NXDSShared* DesktopBridge_shared(void);

#endif
