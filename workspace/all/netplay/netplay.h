/*
 * NXRedux Netplay Module
 * Based on RetroArch netplay architecture
 * Implements frame-synchronized multiplayer over WiFi
 */

#ifndef NETPLAY_H
#define NETPLAY_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "network_common.h"

#define NETPLAY_DEFAULT_PORT 55435

// Input history ring (power of 2 for efficient wraparound)
#define NETPLAY_FRAME_BUFFER_SIZE 64
#define NETPLAY_FRAME_MASK (NETPLAY_FRAME_BUFFER_SIZE - 1)

// How long the lockstep may wait for the peer's input before the link is
// treated as dead. Long enough for a lossy network and for a game that holds
// a frame for 2+ seconds (a Pokemon save).
#define NETPLAY_STALL_TIMEOUT_MS 3000
// The same while the peer's menu is open, counted from the last packet it
// sent: a paused peer sends a keepalive every interval, so only one that went
// silent (powered off, out of Wi-Fi range) runs this out.
#define NETPLAY_PAUSED_STALL_TIMEOUT_MS 30000
#define NETPLAY_KEEPALIVE_INTERVAL_MS 500

// Input latency frames (to hide network jitter)
#define NETPLAY_INPUT_LATENCY_FRAMES 2

// Whether a received input for `frame` can be kept while `run_frame` is the next
// frame to run: it must not be run already, and it must fit in the ring without
// landing on a slot an unrun frame still uses. Frame numbers wrap with uint32_t.
static inline bool Netplay_frameInWindow(uint32_t frame, uint32_t run_frame) {
	return (uint32_t)(frame - run_frame) < NETPLAY_FRAME_BUFFER_SIZE;
}

typedef enum {
	NETPLAY_OFF = 0,
	NETPLAY_HOST,
	NETPLAY_CLIENT
} NetplayMode;

typedef enum {
	NETPLAY_STATE_IDLE = 0,
	NETPLAY_STATE_WAITING,	  // Host waiting for client
	NETPLAY_STATE_CONNECTING, // Client connecting to host
	NETPLAY_STATE_SYNCING,	  // Exchanging initial state
	NETPLAY_STATE_PLAYING,	  // Active gameplay
	NETPLAY_STATE_STALLED,	  // Waiting for remote input
	NETPLAY_STATE_PAUSED,	  // Local or remote player has paused (menu open)
	NETPLAY_STATE_DISCONNECTED,
	NETPLAY_STATE_ERROR
} NetplayState;

// Why a session ended without this player asking for it
typedef enum {
	NETPLAY_END_NONE = 0,
	NETPLAY_END_GONE,	  // the other side left or went silent
	NETPLAY_END_SLEPT,	  // this device went to sleep
	NETPLAY_END_MISMATCH, // the two cores' states have different sizes
	NETPLAY_END_FAILED,	  // the first state could not be exchanged
} NetplayEnd;

// Initialize/cleanup
void Netplay_init(void);
void Netplay_quit(void);

// Check if a core supports netplay (frame-sync)
// core_name is derived from the .so filename (e.g., "fbneo" from "fbneo_libretro.so")
// Returns true if supported
bool Netplay_checkCoreSupport(const char* core_name);

// Connection management
// hotspot_ip: NULL in WiFi mode; otherwise Netplay_quit also stops the hotspot.
// peer_ip (the wizard's NETPLAY_PEER_IP) is the only address accepted; NULL or "" accepts anyone.
int Netplay_startHost(const char* hotspot_ip, const char* peer_ip);
int Netplay_stopHostFast(void);
int Netplay_connectToHost(const char* ip, uint16_t port);
void Netplay_disconnect(void);

// Status queries
bool Netplay_isConnected(void);
bool Netplay_isActive(void);

// Frame synchronization
// Called at the start of each frame - handles network polling and sync
bool Netplay_preFrame(void);

// Get inputs for a specific player (called by input_state_callback)
uint16_t Netplay_getInputState(unsigned port);

// Get player buttons with netplay handling
// Returns synchronized netplay input if connected, otherwise local_buttons for port 0
uint32_t Netplay_getPlayerButtons(unsigned port, uint32_t local_buttons);

// Set local player's input for current frame
void Netplay_setLocalInput(uint16_t input);

// Set local player's sticks for current frame: left X/Y, right X/Y
// (NETPLAY_ANALOG_AXES, netplay_ports.h). Call before Netplay_update.
void Netplay_setLocalAnalog(const int16_t axes[4]);

// Stick axis for a libretro port with netplay handling: the synchronized value
// while connected (host = port 0, client = port 1), otherwise local_value on
// port 0 and 0 elsewhere
int16_t Netplay_getPlayerAnalog(unsigned port, unsigned index, unsigned id, int16_t local_value);

// Called at end of each frame - sends data, advances frame counter
void Netplay_postFrame(void);

// Check if we should skip this frame (stalled waiting for input)
bool Netplay_shouldStall(void);

// State synchronization
bool Netplay_needsStateSync(void);
bool Netplay_isSyncDue(void);		// the next Netplay_update exchanges the state, or waits for the host's
bool Netplay_isStateIncoming(void); // joiner: the host is sending its state now
// Frames each side runs before the connect-time state sync (mupen64plus-next refuses a state until it ran)
void Netplay_setPresyncFrames(int frames);
void Netplay_completeStateSync(void);

// Pause/resume for menu (keeps connection alive)
void Netplay_pause(void);			// Called when entering menu
void Netplay_resume(void);			// Called when exiting menu
void Netplay_pollWhilePaused(void); // Call periodically during menu to maintain connection
bool Netplay_isPaused(void);		// Check if paused

NetplayEnd Netplay_takeEnd(void);	 // the reason of a session that just ended, once
void Netplay_endForSleep(void);		 // leave: a sleeping device cannot keep the link up
bool Netplay_isWaitingForPeer(void); // host: nobody is connected

// Main loop update - handles state sync and frame synchronization
// Returns: 1 = run frame, 0 = skip frame (stalled/syncing)
// Callbacks are for core serialization (can be NULL if netplay not active)
typedef size_t (*Netplay_SerializeSizeFn)(void);
typedef bool (*Netplay_SerializeFn)(void* data, size_t size);
typedef bool (*Netplay_UnserializeFn)(const void* data, size_t size);

int Netplay_update(uint16_t local_input,
				   Netplay_SerializeSizeFn serialize_size_fn,
				   Netplay_SerializeFn serialize_fn,
				   Netplay_UnserializeFn unserialize_fn);

#endif /* NETPLAY_H */
