#pragma once

#include <stdbool.h>

// The frontend's side of a netplay session: what starts, ends and is shown around it.

// Netplay_update for this frame. false: skip the frame, the other player is not there yet.
bool Lockstep_update(void);
// The menu is about to open: the game's screen must be back for it.
void Lockstep_beforeMenu(void);
// Whether this launch is a lockstep one, from its start to its end: cheats stay off, as only one side would have them.
bool Lockstep_isLaunch(void);
// Fast forward, rewind and the undo state belong to one player: off as a session starts.
void Session_dropSoloState(void);

// Link cable sessions (gbalink.c, gblink.c). Once per frame: tells the player when the partner is gone.
void Link_update(void);
// Sleep leaves the session: a silent partner freezes the other game. The save must be on the card already.
void Link_beforeSleep(void);
void Link_afterSleep(void);
