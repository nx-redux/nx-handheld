#ifndef __ALSA_CONFIG_WATCHER_H__
#define __ALSA_CONFIG_WATCHER_H__

// Linux inotify watcher for $HOME/.asoundrc, notifying audio_manager.c when
// ALSA sink routing changes (e.g. Bluetooth / USB DAC attach or detach).
void PLAT_audioDeviceWatchRegister(void (*cb)(void));
void PLAT_audioDeviceWatchUnregister(void);

#endif // __ALSA_CONFIG_WATCHER_H__
