#ifndef __SETTINGS_H__
#define __SETTINGS_H__

#include <stdbool.h>

// Music Player app-specific settings
// These are separate from the global NextUI settings (CFG_*)

// Initialize settings (loads from file if exists)
void Settings_init(void);
void Settings_setOwnerMode(bool owner);
void Settings_setAudioValues(int bass_filter_hz, float soft_limiter_threshold,
							 int rate_mode_follow, int resampler_quality, int buffer_frames);

// Cleanup settings (saves and frees resources)
void Settings_quit(void);

// Screen off timeout setting (in seconds)
// Values: 60, 90, 120, 0 (off)
int Settings_getScreenOffTimeout(void);

// Lyrics enabled setting
bool Settings_getLyricsEnabled(void);
void Settings_toggleLyrics(void);

// Speaker bass filter (high-pass cutoff in Hz, 0 = off)
int Settings_getBassFilterHz(void);

// Speaker soft limiter (0 = off, 1=mild, 2=medium, 3=strong)
float Settings_getSoftLimiterThreshold(void);

// Output sample-rate mode (0 = fixed device-default pipeline, 1 = follow source rate)
int Settings_getRateModeFollowSource(void);

// Resampler quality: 0=Fast (SRC_SINC_FASTEST), 1=Medium, 2=Best
int Settings_getResamplerQuality(void);

// SDL audio buffer size in frames (1024/2048/4096)
int Settings_getBufferFrames(void);

// Direct setters for the Settings rows (a value not in the setting's list is ignored); each saves on a change
void Settings_setScreenOffTimeout(int seconds);
void Settings_setBassFilterHz(int hz);
int Settings_getSoftLimiterIndex(void);
void Settings_setSoftLimiterIndex(int index);
void Settings_setRateModeFollowSource(int follow);
void Settings_setResamplerQuality(int quality);
void Settings_setBufferFrames(int frames);

// Save settings to file (auto-called on change)
void Settings_save(void);

#endif
