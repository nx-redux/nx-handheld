#ifndef __AUDIO_MANAGER_H__
#define __AUDIO_MANAGER_H__

#include <stdbool.h>

// Initialize audio manager: detect sink, start device watcher, init HID
void AudioMgr_init(void);

// Shutdown audio manager: stop watcher, close HID, reset state
void AudioMgr_quit(void);

bool AudioMgr_isBluetoothActive(void);
bool AudioMgr_isUSBDACActive(void);

// True only while the music owner has a live process and an open SDL audio
// device. Global mixer mute paths use this to avoid silencing music.
bool AudioMgr_isMusicAudioOpen(void);

// Pick the shared active mixer rate published by audiomon
// (/tmp/nx_audio_sink). The desired rate is ignored: concurrent streams must
// consume the same active rate.
int AudioMgr_pickRate(int desired);
// True when audiomon's published sink is the built-in speaker (its dmix).
// Reads the state file, so it works before AudioMgr_init.
bool AudioMgr_publishedSinkIsSpeaker(void);

// Human-readable "sink - rate" line for the settings Output row. Static buffer.
const char* AudioMgr_getSinkDescription(void);

// Callback invoked on main thread when audio sink changes, with the msettings AUDIO_SINK_* value
typedef void (*AudioMgrCallback)(int sink_type);
void AudioMgr_setCallback(AudioMgrCallback cb);

// Poll for pending audio device changes (call from main thread).
// Re-detects sink, invokes callback if changed.
// Returns true if a change was processed.
bool AudioMgr_pollEvents(void);

// HID media button events (from USB earphone/BT AVRCP buttons)
typedef enum {
	AUDIOMGR_HID_NONE = 0,
	AUDIOMGR_HID_VOLUME_UP,
	AUDIOMGR_HID_VOLUME_DOWN,
	AUDIOMGR_HID_NEXT_TRACK,
	AUDIOMGR_HID_PLAY_PAUSE,
	AUDIOMGR_HID_PREV_TRACK
} AudioMgrHIDEvent;

// Poll for HID media button events (call from main thread)
AudioMgrHIDEvent AudioMgr_pollHID(void);

#endif
