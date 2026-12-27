# Files

The file manager behind the Files tool (`Files.pak`): two panels side by side, copy, move,
rename, delete, a text viewer and editor, and an image viewer.

It is based on [OD Commander](https://github.com/od-contrib/commander) by Gleb Mazovetskiy,
copied at commit `a6ef30eb3bd6ef80a031744aae0f5b9cd974c182` (2025-10-25) and maintained here
since. OD Commander is under the MIT license, see `LICENSE.txt`; our changes carry the same
license. `third_party/SDL2_gfx-1.0.4` is the rotozoom part of SDL2_gfx (zlib license, see its
`COPYING`). The icons in `res/` are OD Commander's; the Source Code Pro fonts are under the
SIL Open Font License (`licenses/source-code-pro.txt` at the repo root).

## Build

Built by the workspace makefile inside the platform toolchain:

    cd workspace/all/files && make

The result is `build/<platform>/files.elf`, which `Files.pak/launch.sh` runs.

## Settings

`Files.pak` passes a cfg file with `--config`. `disp_*` keys set the screen size and scale.
`key_*` keys are joystick button numbers of the built-in pad: `key_open`, `key_parent`,
`key_operation`, `key_system`, `key_pageup`, `key_pagedown`, `key_select`, `key_transfer`
and `key_menu`.
`theme_*` keys (0xRRGGBBAA) carry the launcher's colours from Settings > Appearance;
`launch.sh` writes them and `theme.h` says which item uses which:

| Setting | cfg key | Used for |
| --- | --- | --- |
| Main color | `theme_main` | folder and up icons; names and left-edge strip of marked files |
| Primary accent color | `theme_accent` | cursor row in the focused panel, menus, keyboard |
| Secondary accent color | `theme_accent2` | cursor row of the panel without the focus (List text on it) |
| List text color | `theme_text` | file names, menu entries, viewer text |
| List text selected | `theme_text_selected` | text on the Primary accent cursor (a marked file keeps Main color) |
| Hint info color | `theme_hint` | path bar, size bar, keyboard hint line |

The background stays black (Settings has no colour for it). The colours are used as picked, with no readability correction.
