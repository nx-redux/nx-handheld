#ifndef SETTINGS_AUDIO_H
#define SETTINGS_AUDIO_H

#include "settings_menu.h"

#define VOLUME_LABEL_COUNT 21
extern const char* volume_labels[VOLUME_LABEL_COUNT]; // by volume level (0-20)

SettingsPage* audio_page_create(void);

#endif
