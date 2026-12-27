#ifndef THEME_H_
#define THEME_H_

#include <SDL.h>

// The colours of the app. Files.pak/launch.sh passes the launcher's theme
// (Settings > Appearance) through the cfg file as theme_* keys (0xRRGGBBAA);
// a missing key keeps the built-in dark colour. The colours are used as the
// user picked them, with no readability correction.
struct ThemeColors {
    // Main color: folder and up icons, names and edge strip of marked files.
    bool has_main;
    SDL_Color main;
    // Primary accent color: cursor row in the focused panel, menus, keyboard.
    SDL_Color cursor;
    // Secondary accent color: cursor row of the panel without the focus.
    SDL_Color cursor_inactive;
    // List text color: file names, menu entries, viewer text.
    SDL_Color text;
    // List text selected: text on the cursor row.
    SDL_Color text_on_cursor;
    // Hint info color: path bar, size bar, keyboard hint line.
    SDL_Color hint;
    // Background (always black: Settings has no colour for it), and three
    // shades between it and the text colour: every other list row, the bars,
    // borders.
    SDL_Color bg;
    SDL_Color bg_alt;
    SDL_Color bar;
    SDL_Color border;
};

namespace Theme {

// Loaded on first use; call only after the config has been loaded.
const ThemeColors &get();

} // namespace Theme

#endif // THEME_H_
