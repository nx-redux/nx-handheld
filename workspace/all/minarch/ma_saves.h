#pragma once

#include <stdbool.h>
#include <SDL2/SDL.h>

extern int state_slot;

void SRAM_read(void);
void SRAM_write(void);
// Writes the save RAM to the card in the background once the game has changed it.
// Call every frame on the main thread, never from inside core.run().
void SRAM_flushTick(void);
// Around a state load, which may bring its own save RAM: only a change by the game
// may start a background write. Pass SRAM_hash() from before the load.
uint64_t SRAM_hash(void); // 0 when the core has no save RAM
void SRAM_afterStateLoad(uint64_t before);
void RTC_read(void);
void RTC_write(void);
int State_getSlotPath(int slot, char* filename);
int State_read(void);
int State_readWithUndo(void);
int State_write(void);
int State_hasUndo(void);
int State_undoLoad(void);
void State_invalidateUndo(void);
void State_freeUndo(void);
int State_autosave(void); // to the auto-resume slot; 1 when the state was written
// 1 when the state was loaded now; 0 also when it is left to State_resumePending
int State_resume(void);
// After State_resume loaded a state: whether its cartridge save differs from the
// file SRAM_read read, which the next SRAM_write would then replace.
bool State_resumeReplacesSave(void);
void State_startFromSave(void); // drop the resumed state: restart the game on the card's save
// The screenshot of the state this launch resumes (nextui's resume slot),
// converted for the screen; NULL for a fresh start, netplay, or no picture.
SDL_Surface* State_loadResumePreview(const char* rom_path, const char* tag_name);
// Retries a resume the core refused before its first frame; call every frame.
void State_resumePending(void);
int State_isResumePending(void); // a resume the core refused at load, still being retried
