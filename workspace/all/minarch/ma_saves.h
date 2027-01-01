#pragma once

#include <stdbool.h>
#include <SDL2/SDL.h>

struct nx_state_refused;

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
// The core's states vary in size by design: undo then trusts the core to check them
void State_setVariableSize(void);
// NX_ENVIRONMENT_STATE_REFUSED (nx_libretro.h): why the core did not take a state
bool State_refused(const struct nx_state_refused* why);
const char* State_refusalReason(void); // of the last load, for the player; NULL when it gave none
// Whether FBNeo is asked for its netplay state layout (GET_AUDIO_VIDEO_ENABLE). Set it
// only around the state calls that need it: the core keeps the mode of its last one.
void State_setNetplayLayout(bool on);
bool State_netplayLayout(void);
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
int State_isResumePending(void);	  // a resume the core refused at load, still being retried
void State_cancelPendingResume(void); // the game was reset, or another state loaded
// A pending resume waits: the core found other game data on the card than in the state,
// and newer. Ask from the main loop (never inside core.run()) and pass the answer on.
bool State_isOlderSaveFound(void);
void State_answerOlderSave(bool resume); // false: the game plays on without the state
