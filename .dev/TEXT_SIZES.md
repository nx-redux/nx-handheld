# Text sizes per device

Current per-device text and layout sizing decisions. Values live in
`workspace/all/common/ui_text_sizes.h` (`TextPx`: screen px or layout count per
device). Anything not listed there follows the device's UI scale (`ui_scale.h`)
or dp-based layout rules (`carousel_place.h`, `cutout_place.h`, `home_grid.h`,
`list_body.h`, `minimal_body.h`).

## Devices

| Device | Platform | Resolution | Screen | Density | UI scale |
|---|---|---|---|---|---|
| Brick | tg5040 | 1024×768 (4:3) | 3.2" | ~400 ppi | 3.0 |
| Brick Pro | tg5040 | 1024×768 (4:3) | 3.95" | ~324 ppi | 2.5 |
| Smart Pro / Smart Pro S | tg5040 / tg5050 | 1280×720 (16:9) | 4.96" | ~296 ppi | 2.25 |

Brick and Brick Pro share a 1024×768 resolution on different physical panel sizes,
so the same pixel height reads ~1.23× larger on the Brick Pro.

## Current `ui_text_sizes.h` values

Sizes are TTF point sizes in screen px unless noted otherwise.

| Entry | Brick (3.0×) | Brick Pro (2.5×) | Smart Pro / S (2.25×) | Used for |
|---|---|---|---|---|
| `TEXT_HOME_NAME` | 41 | 34 | 31 | Home / game-list / Tools Grid name line (16 sp via `NX_SP`) |
| `TEXT_HOME_REASON` | 31 | 26 | 23 | Home Grid second-line reason under the name on Brick (12 sp via `NX_SP`) |
| `TEXT_MENU_LIST` | 48 | 40 | 36 | Main-menu / app List row text (`font.large`) |
| `MENU_LIST_PITCH` | 90 | 75 | 68 | List row pitch in px (`SCALE1(PILL_SIZE)`) |
| `TEXT_LIST_NAME` | 52 | 43 | 39 | Framed List row names (20.15 sp via `NX_SP`) |
| `TEXT_LIST_TAG` | 37 | 31 | 28 | List outlined reason/console tag (14.5 sp via `NX_SP`) |
| `MENU_LIST_ROWS` | 0 | 0 | 0 | App main-list row cap (`0` = as many `SCALE1(PILL_SIZE)` rows as fit) |
| `TEXT_LIST_INFO` | 33 | 28 | 26 | Game Switcher List info line (play time / achievements when hints are hidden) |
| `GRID_MENU_TABS_COLS` | 2 | 2 | 0 | Consoles & Collections Grid columns (`0` = fit by tile shape with `GRID_ROOT_SHRINK`) |
| `MUSIC_LYRICS_WRAP_W` | 0 | 0.8 | 0.8 | Music Player Now Playing lyric wrap width share (`0` = single-line truncated) |

## Other sizing & layout decisions

- **Top row & button hints**: tab words, game-list titles (all caps), and button hint labels share `font.hint` (11 dp); hint glyphs are 14 dp discs (`HINT_DISC_DP`) at 38% alpha with labels at 55% of the hint info colour.
- **Game Switcher Full screen**: subtitle (`<console>   i / n`) is `GS_SUBTITLE_SP = 14 sp` under the 18 sp title.
- **Carousels (Home, game lists, tabs)**: card, cut-out, and caption sizes are computed in dp per layout profile (`carousel_place.h`, `cutout_place.h`, `ui_layout_profile.h`).
- **Options pages (Settings, Wi-Fi, Bluetooth)**: rows are top-aligned (`UI_optionsBlock`) with descriptions above the hint bar and true-capsule selection pills (`GFX_blitPillColor`).
- **Vertical lists**: smoothstep scroll fades at overflowing edges (no scroll arrows).
