# Developer Guide

NX-Redux is built with Docker cross-toolchains for two device platforms
(`tg5040`, `tg5050`) and is developed against real TrimUI hardware over adb. The developer documentation lives in
[`.dev/`](.dev/), organized by topic:

| Doc | Covers |
|---|---|
| [.dev/BUILD.md](.dev/BUILD.md) | Build targets, full & per-component builds, deploy, IDE/clangd, formatting, build gotchas |
| [.dev/DEVICES.md](.dev/DEVICES.md) | Per-device hardware facts: platforms, panels/scaling, display topology, CPU tables, firmware minimums, filesystem & shell quirks |
| [.dev/ARCHITECTURE.md](.dev/ARCHITECTURE.md) | Launch loop, dirty-flag rendering, config system, UI conventions, storage formats, RetroAchievements |
| [.dev/TESTING.md](.dev/TESTING.md) | adb deploy rules, headless launch & input injection, screenshots, CPU profiling |
| [workspace/desktop/README.md](workspace/desktop/README.md) | macOS desktop build of nextui and the tools + NX Redux Desktop.app: UI work without a device |
| [.dev/CAPTURE.md](.dev/CAPTURE.md) | Screenshot/screen-recorder stack: DRM readback, GPU mirror protocol, VFR recording, status indicators |
| [.dev/AUDIO.md](.dev/AUDIO.md) | Output routing (audiomon), rate negotiation, resampling traps, libmsettings divergence |
| [.dev/OSD.md](.dev/OSD.md) | The `trimui_osdd` overlay: architecture, layered skeleton source, overlay mount, widgets, IPC |
| [.dev/PAKS.md](.dev/PAKS.md) | Making emulator/tool paks, plus NX-Redux pak resolution and the Xtras catalog contract |
| [.dev/INPUT_MAPPING.md](.dev/INPUT_MAPPING.md) | Per-device button/axis/event-node mappings |
| [.dev/DEV_TODO.md](.dev/DEV_TODO.md) | Planned work, not yet built |
| [.dev/DEV_CHECKLIST.md](.dev/DEV_CHECKLIST.md) | Built work awaiting hardware verification |

## Desktop UI testing (macOS, no device)

nextui and the tools also build for macOS, so layout, menus, art, fonts, scale and
navigation can be tested without a device:

```sh
xcode-select --install
brew install pkg-config sdl2-compat sdl2_image sdl2_ttf libsamplerate libzip cmake
make -C workspace/desktop
open "workspace/desktop/build/NX Redux Desktop.app"
```

In the app, pick a device (Brick, Brick Pro, Smart Pro S), press **Prepare SD card**
(or **Import from card…**), then **Launch**. After a code change: `make -C
workspace/desktop`, then **Relaunch**. Games, performance and hardware still need
the device. Full guide: [workspace/desktop/README.md](workspace/desktop/README.md).
