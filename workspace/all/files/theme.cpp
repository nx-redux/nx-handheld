#include "theme.h"

#include <string>

#include "config.h"

namespace {

// Sets `out` from a 0xRRGGBBAA string. False (out untouched) when the string
// is empty or not a number. The alpha byte is ignored.
bool parseColor(const std::string &value, SDL_Color &out)
{
    if (value.empty()) return false;
    unsigned long packed;
    try {
        packed = std::stoul(value, nullptr, 16);
    } catch (...) {
        return false;
    }
    out = SDL_Color { static_cast<Uint8>(packed >> 24),
        static_cast<Uint8>(packed >> 16), static_cast<Uint8>(packed >> 8), 255 };
    return true;
}

// `from` moved `percent` of the way to `to`.
SDL_Color mix(const SDL_Color &from, const SDL_Color &to, int percent)
{
    const auto channel = [percent](int a, int b) {
        return static_cast<Uint8>(a + (b - a) * percent / 100);
    };
    return SDL_Color { channel(from.r, to.r), channel(from.g, to.g),
        channel(from.b, to.b), 255 };
}

ThemeColors load()
{
    const auto &c = config();
    ThemeColors t;
    t.main = SDL_Color { 154, 247, 145, 255 };
    t.cursor = SDL_Color { 96, 96, 96, 255 };
    t.cursor_inactive = SDL_Color { 48, 48, 48, 255 };
    t.text = SDL_Color { 255, 255, 255, 255 };
    t.text_on_cursor = t.text;
    t.hint = t.text;
    t.bg = SDL_Color { 0, 0, 0, 255 };
    t.has_main = parseColor(c.theme_main, t.main);
    parseColor(c.theme_accent, t.cursor);
    parseColor(c.theme_accent2, t.cursor_inactive);
    parseColor(c.theme_text, t.text);
    parseColor(c.theme_text_selected, t.text_on_cursor);
    parseColor(c.theme_hint, t.hint);
    t.bg_alt = mix(t.bg, t.text, 5);
    t.bar = mix(t.bg, t.text, 6);
    t.border = t.bar;
    return t;
}

} // namespace

namespace Theme {

const ThemeColors &get()
{
    static const ThemeColors colors = load();
    return colors;
}

} // namespace Theme
