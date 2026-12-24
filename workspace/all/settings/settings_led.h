#ifndef SETTINGS_LED_H
#define SETTINGS_LED_H

#include "ui_settings_menu.h"

// The colour presets (0xRRGGBB) and their labels, defined in settings_appearance_display.c
#define COLOR_COUNT 110
extern const int color_values[COLOR_COUNT];
extern const char* color_labels[COLOR_COUNT];

// NULL on a device without LEDs
SettingsPage* led_page_create(void);

#endif // SETTINGS_LED_H
