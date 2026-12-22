# NX Redux Desktop (macOS)

A Mac build of the real nextui launcher plus a small SwiftUI app, **NX Redux
Desktop.app**, that runs it and shows its screen. Use it to iterate on layout,
menus, art, fonts, scale and navigation in seconds instead of cross-building and
pushing to a device. It builds the same `workspace/all/nextui` and `common` sources
against the real `tg5040` / `tg5050` platform headers, so resolution, buttons,
feature flags and UI scale match the device.

It is a developer tool: arm64 macOS 14+, linked against Homebrew dylibs, not shipped.

## Build

```sh
xcode-select --install             # clang, swiftc, git (no Xcode needed)
brew install pkg-config sdl2-compat sdl2_image sdl2_ttf libsamplerate libzip cmake
make -C workspace/desktop          # nextui x2, the tools x2, keymap.json, paths dylib, shmprobe, the app
open "workspace/desktop/build/NX Redux Desktop.app"
```

Prerequisites:

- **Command Line Tools**: clang, `swiftc` (no Xcode), git, GNU make 3.81.
- **Homebrew**: `pkg-config`, `sdl2-compat` (SDL2 API), `sdl2_image`, `sdl2_ttf`,
  `libsamplerate`, `libzip` (RetroAchievements) and `cmake` (builds libchdr). sqlite3
  and zlib come from macOS (no `brew install sqlite`).
- **Network, first build**: three git-ignored source trees the device build also clones
  are fetched with git: `RetroAchievements/rcheevos` at `RCHEEVOS_VERSION`
  (`all/minarch/rcheevos.Makefile`) into `workspace/all/minarch/rcheevos/src`,
  `libretro/libretro-common` at `LIBRETRO_COMMON_COMMIT` (`all/minarch/Makefile`) into
  `workspace/all/minarch/libretro-common` (nextui's WebP/VP8 decoders and headers), and
  `rtissera/libchdr` into `workspace/all/minarch/libchdr` (RetroAchievements' CHD
  hashing). The device build clones libchdr's default branch unpinned; the desktop pins
  `LIBCHDR_COMMIT` (`workspace/desktop/Makefile`) and builds it static with host cmake
  into `build/libchdr.a`. `make -C workspace/desktop fetch` does only the fetches.
  Existing checkouts are reused; a libchdr checkout at another commit (eg. the device
  build's clone) is built as is, with a warning, and `build/libchdr.a` is rebuilt
  whenever that checkout's HEAD changes.
- **Network, first Prepare**: the MiSans fonts are fetched into `.cache/misans/`
  (`scripts/fetch-misans.py`, needs python3).

Output goes to `workspace/desktop/build/` (git-ignored):

| Target | Builds |
|---|---|
| `nextui` | `build/tg5040/nextui` (Brick, Brick Pro via `$DEVICE`) and `build/tg5050/nextui` (Smart Pro S) |
| `keymap` | `build/keymap.json`, generated from `platform/desktop_keys.h` (the same `CODE_*` nextui uses) |
| `paths` | `build/libnxdesktop_paths.dylib` (per-instance `/tmp` redirection, see below) |
| `shmprobe` | `build/shmprobe`, a headless stand-in for the app (frame grabs, key pushes) |
| `app` | `build/NX Redux Desktop.app` (everything above copied into `Contents/Resources`, ad-hoc signed) |
| `test` | C unit tests + `tests/*.sh` (shell allowlist, shm, keys, path mapper, SD scripts) |
| `app-test` | Swift core tests against fake nextui binaries |
| `app-real-test` | the real `build/tg5040/nextui` on `APP_REAL_SD` (default `$(getconf DARWIN_USER_TEMP_DIR)nxdesktop-prep-test`, a Prepare'd folder; not under `/tmp`, see Use) |
| `tools` | `build/<plat>/tools/<tool>`: the system Tools paks' programs (settings, imageviewer, gametime, emu-options, ratools, extras, scraper, sync, musicplayer, mediaplayer), run by the app in nextui's place |
| `fetch` | only the rcheevos / libretro-common / libchdr checkouts (see Prerequisites) |

Before `app-real-test`, prepare its folder once:
`bash workspace/desktop/sdcard.sh "$(getconf DARWIN_USER_TEMP_DIR)nxdesktop-prep-test" tg5040`.

The app bakes this checkout's path into `Contents/Resources/repo_root`, so Prepare
uses this worktree's `skeleton/`. Rebuild in each worktree you test.

## Use

1. Pick a **Device** (Brick, Brick Pro, Smart Pro S) and an SD folder (default
   `~/NXReduxDesktop/tg5040` for Brick and Brick Pro, `~/NXReduxDesktop/tg5050` for Smart Pro S; "Choose…" changes it for that platform and is remembered).
2. **Prepare SD card** once: creates the `skeleton/BASE` folders, syncs
   `skeleton/SYSTEM/{res,shared,<plat>}` into `.system/`, creates `.userdata/<plat>`
   and `.userdata/shared`, writes a `.nxdesktop` marker (with a `platform=<plat>` line
   per platform the folder was prepared for). The first run fetches the
   MiSans fonts into `.cache/misans/` (network, one time). It never deletes ROMs,
   saves, art or `.userdata`, and refuses folders under `/Volumes/` or with a
   `.system` it did not create.
3. **Launch** (⌘L). Launch (and Relaunch) refuse a folder that has no `.nxdesktop`
   marker, fails `sdcard.sh --check` (under `/Volumes/`, not on the boot volume, a
   `.system` Prepare did not make) or resolves under `/tmp` or `/private/tmp` (nextui's
   `/tmp` is remapped per instance, so such a folder would be mapped into the
   instance's own tmp); the log says to run Prepare SD card / Import first. Choose…
   warns about such a folder (an alert for a card, `/tmp` or a foreign `.system`).
   Launch only warns, in the log, when the folder was not prepared for the current
   device's platform, or was prepared for both (Prepare never deletes, so `.system`
   then mixes tg5040 and tg5050 files: use one folder per platform).
   Navigate with the keys below or the controller panel.
   **Display**: Device pixels (1 device pixel = 1 point) or True size (the screen
   measures the device's real diagonal on the current monitor).

Picking a game logs `would launch: <cmd>` and nextui comes back, like quitting a game
on the device. A power off stops the instance; a reboot relaunches it.

**Stop** (and closing the window, Relaunch, changing the device) sends SIGTERM to the
running nextui or tool and everything it started (each runs in its own process group,
so eg. a background download stops too), then SIGKILL 1 s later to whatever is left.
The Music Player's playback owner saves its resume state on the way out of a SIGTERM;
if that takes longer than the 1 s it is killed and the resume point may not be saved
(quit the tool with B to be sure).

### Edit loop

Edit nextui/common sources, run `make -C workspace/desktop`, press **Relaunch** (⌘R).
Relaunch picks up the rebuilt binary in the bundle. Changing the device while running
relaunches as the new device.

### Key map

Keys for buttons the device lacks do nothing, and the panel hides those buttons. The
app's **Keys** popover shows the current device's table.

| Button | Key | Brick | Brick Pro | Smart Pro S |
|---|---|---|---|---|
| D-pad | Arrow keys | yes | yes | yes |
| A / B / X / Y | X / Z / S / A | yes | yes | yes |
| L1 / R1 | Q / W | yes | yes | yes |
| L2 / R2 | 1 / 2 | yes | yes | yes |
| Select / Start | Right Shift / Return | yes | yes | yes |
| Menu | Esc | yes | yes | yes |
| L3 / R3 | 3 / 4 | FN1 / FN2 | stick clicks | yes |
| L4 / R4 | 5 / 6 | - | FN1 / FN2 | - |
| Home | H | - | yes | yes |
| Plus / Minus (Vol+ / Vol-) | = / - | yes | yes | yes |
| Power | P | yes | yes | yes |

Power: tap P to sleep / wake, hold it 1 s to power off. There is no idle auto-sleep
on the desktop.

Panel: mouse down = press, mouse up = release. Right-click (or Control-click) latches
a button; click it again to release. Latch one button and click another for combos
(e.g. latch Select, click Vol- for brightness on tg5040).

When the program on screen changes (nextui hands over to a tool, a tool exits back to
nextui, Emulator Settings' picker and editor take turns), the new one starts with no
input: keys and panel buttons still held then end without a release for it, and latches
show released. (So B that closes a tool never reaches nextui as held, and the A that
opened a tool never reaches the tool as a release.)

### Import from card

**Import from card…** mirrors a real card (or a copy of one) into the desktop folder,
then runs Prepare:

- `Roms/**`: same tree and names; ROMs become **zero-byte placeholders**, while
  `.media/**` and `*.png *.webp *.jpg *.txt *.cue *.m3u` are copied for real.
- `Collections/`, `Recently Played/`, `Favorites/`, `.userdata/shared/`,
  `.userdata/<plat>/` (minus `logs/`) are copied.
- Skipped: `Saves`, `Bios`, `Cheats`, `Music`, `Videos`, `.system`, cores and paks.

The source is only ever read. The desktop folder itself must not be under `/Volumes/`
(so it can't be a mounted card) and must not be inside the source or the other way
round. Re-running refreshes what changed. Features that read ROM contents (RA hashing,
cart-label probing) show their "unknown" state on placeholders.

### Several instances

⌘N opens another window (one nextui per window); `open -n` starts another app
process. Typical use: Brick and Brick Pro side by side on one SD folder. Each instance
has its own dir `/tmp/nxdesktop/<app pid>-<n>/` (`tmp/` + an `SDCARD` symlink), its
own shared memory, and `libnxdesktop_paths.dylib` (`DYLD_INSERT_LIBRARIES`,
`NXDESKTOP_ROOT`) rewrites nextui's `/tmp/nxdesktop/SDCARD…` (and the device's
`/mnt/SDCARD…`, which some tools hardcode) and `/tmp/…` paths into it. The redirection
covers nextui's own file calls only, not shell commands (those are skipped in the app,
except network fetches, whose paths `desktop_shell.c` maps itself; see below). Instances on the same folder share its
`.userdata`; the window shows a "Shared SD folder" badge then. Closing a window removes its dir; the app removes dirs of dead
app pids at start.

## Tools

The system Tools paks (`.system/paks/Tools/<X>.pak`) that have source in this repo are
built for the Mac (`make tools`, part of `all`) and run by the app in nextui's place, in
the same instance (window, shm, `/tmp` redirection), with the env their `launch.sh`
exports. When one exits, nextui comes back. The table is `app/Tools.swift`; a pak of the
same name in the SD card's own `Tools/<plat>/` is not run (`would launch`).

| Tool | On the desktop |
|---|---|
| Settings | Every page. Settings live in memory (from the defaults) for that process. Wi-Fi shows one connected stand-in network ("Desktop network"); its toggle lasts for the process, connect/forget change nothing; no Bluetooth. Updater: checks the latest release and downloads the zip into the SD folder (`.tmp_update.zip`), then stops with "Installing updates is skipped on the desktop" and deletes the zip: nothing is installed or rebooted (the hash check and the 7z extract are shell steps, skipped). |
| Image Viewer | Browses `Images/`. Y rotate works on PNG (in-process); on JPG it needs ffmpeg (forked on the device), so it shows "Couldn't save rotation" and leaves the file alone. |
| Game Tracker | Reads `.userdata/shared/game_logs.sqlite`. Nothing adds play time here: games do not run. |
| Emulator Settings | The picker, then the editor for the chosen emulator, looping back as `options.sh` does. The editor needs the options cache minarch writes on the device (`.userdata/<plat>/<tag>-<core>/options.json`; Import from card brings it): without one it shows "Settings unavailable" and the log says so. Changes are saved to the same cfg files as on the device. |
| Artwork Manager | Scans the ROM folders and queries ScreenScraper for real (needs `workspace/all/scraper/ss_credentials.h`, as a device build does; without it the service refuses and the rows show "Not Found"). Art lands in the SD folder. nextui's own game-list "Fetch Artwork" runs `fetchart.sh` on the device; here it runs `tools/scraper --fetch` instead (not built: skipped, and its modal waits until B or its timeout). |
| RetroAchievements | Login, the library and its per-console progress over the network; ROM hashing in-process (zip through libzip, CHD through libchdr). The 7z prefetch execs `7zzs`, which is skipped (7z ROMs stay unhashed). Placeholder ROMs from Import from card hash as unknown. |
| Xtras | The catalog, and each entry's latest release (fetched from GitHub). Install / Uninstall fail with "catalog scripts don't run on the desktop": the scripts are shell, skipped. The dialog points at the app's log pane, not `Xtras.txt`. |
| Device Sync | Wi-Fi: broadcasts and listens on the LAN (UDP 19999) and shows the Mac's address, so it can discover a peer; the transfer (rsyncd / rsync) is skipped. Cable: waits for a cable that never comes. |
| Music Player | Every screen (library, playlists, now playing, radio, podcasts, lyrics, album art, settings). The playback owner (`musicplayerd`, its own process on the device) runs on a thread inside the tool and stops with it (no background music in nextui). Silent: SDL's dummy audio driver plays at real-time pace and outputs nothing, AAC decodes as silence. Radio and podcast fetches are real. |
| Media Player | The library, resume positions, Online TV (iptv-org lists, channel probes). Playing shows a placeholder picture with ffplay's OSD and controls, a real-time clock and the container's duration (MP4/MOV, Matroska/WebM, AVI); nothing is decoded or heard, no subtitles. |
| Files | Not supported (a prebuilt third-party binary, no source here): logged as `would launch: … (Files.pak: no desktop build)`, nextui stays. |

Network, for every tool: only fetches that are exactly one `curl` or `wget` command run
(as `/usr/bin/curl`, see What is stubbed); tools that fetch through mbedtls sockets
in-process (music radio) connect directly. Wi-Fi is reported connected so they try.

Host prerequisites for the tools are the Build section's: libzip and cmake (libchdr)
for RetroAchievements, sqlite3 and zlib from macOS; nothing else is installed. ffmpeg,
7z and rsync are never run.

## What is stubbed

Under `-DNX_DESKTOP` (every desktop edit in `workspace/all/**` is behind it) and in
`platform/`:

- **Device commands** go through `desktop_shell.c`: `nx_desktop.h` (force-included)
  wraps `system`, `popen`, `execv`, `execve`, `execl`, `execlp`, `execle`, `execvp`,
  `posix_spawn` and `posix_spawnp`. In the app (which always sets `NXDESKTOP_ROOT`)
  every command **except a single `curl`/`wget` fetch** (rebuilt as `/usr/bin/curl`,
  its paths mapped; see Network fetches below) is skipped and logged as
  `[desktop] skipped: <cmd>`: they would run through `/bin/sh`, which SIP
  protects, so `DYLD_INSERT_LIBRARIES` is stripped and the `/tmp` redirection does not
  apply to them (they would touch the real `/tmp`, i.e. another instance's state or the
  shared SDCARD link). Headless, without `NXDESKTOP_ROOT`, only `mkdir/rm/cp/mv/touch/ln`
  on `/tmp/…` paths run (with `PATH=/bin:/usr/bin`); everything else (`killall`,
  `gametimectl.elf`, `musicplayerctl.elf`, `suspend`, `date -s`/`hwclock`, pak
  launches) is skipped. The exec family and `posix_spawn(p)` (pak/script launches,
  7zzs, ffmpeg, rsync) are skipped: an exec leaves the forked child with 127 like
  a failed exec, `posix_spawn` returns `EPERM`. The exception is Artwork Manager, whose
  scripts and `scraper.elf` have a native build: `fetchart.sh` becomes
  `tools/scraper --fetch`, and nextui's background artwork worker is started as
  `tools/scraper --worker` (`desktop_spawn_scraper_worker`).
  **Network fetches** run in both modes: a command that is exactly one `curl` or `wget`
  (the shapes `common/http.c`, `wget_fetch.c`, `scraper_api.c` and `stream_probe.c`
  build; the audit is at the top of `desktop_shell.c`) is rebuilt as `/usr/bin/curl`
  (wget's flags translated, `-S` as `-D /dev/stderr`), every argument quoted, `PATH`
  pinned, `SSLKEYLOGFILE`, `CURL_CA_BUNDLE`, `SSL_CERT_FILE` and `CURL_HOME` unset (proxy
  variables are kept, for a Mac behind a proxy), and every path (`-o`/`-O`, `-D`, output redirects, wget's background
  download pid/done files) mapped into the instance dir; a device CA bundle that does
  not exist there is dropped (macOS trust store). Anything else in the command (other
  segments, pipes, options that read or upload local files, non-http(s) URLs, a path
  that would land outside the instance dir) makes it a skip. Logged as
  `[desktop] net: curl -> <output>` (never the URL: it can carry credentials).
- `desktop_platform.c`: battery 100 % not charging, no USB, backlight/rumble/LEDs/CPU/
  turbo no-ops, Wi-Fi on and connected (one stand-in network, "Desktop network",
  127.0.0.1, strong signal: the Mac's own network carries the fetches; the Settings
  toggle lasts for that process, connect/forget/disconnect change nothing), Bluetooth
  absent, deep sleep unsupported, set date/time logged. `desktop_msettings.c`: settings in memory, from the defaults.
- Video: no GLES (shaders unavailable, the software or Metal renderer), hidden SDL
  window; each present is copied into the shared memory the app draws from.
- Games: minarch and cores are not built; a launch is only logged.
- Music Player (UI only, `platform/stubs/`): its playback owner (`musicplayerd.elf`, a
  separate process on the device) is compiled with `-fno-common` and prelinked into
  the tool with only `musicplayerd_main` global (the build checks), so its state stays
  apart from the UI's; it runs on a thread (`desktop_music.c`), socket in the
  instance tmp; SDL's dummy audio driver plays at real-time pace and outputs nothing;
  libfdk-aac is a silent decoder (`fdk_aac_stub.c`). The owner stops when the tool exits
  (no background playback in nextui).
- Media Player (UI only, `platform/stubs/`): the device's `ffplay_engine.c` (which forks
  the patched ffplay) is left out; `desktop_ffplay.c` plays in-process instead: a
  placeholder picture under ffplay's OSD (title, time, PAUSED, progress bar, aspect
  label) with its controls (A pause, X OSD, Y aspect, L1/R1 and LEFT/RIGHT seek, B quit),
  a real-time clock from the resume position, and the duration read from the container
  header (`desktop_media_probe.c`: MP4/MOV, Matroska/WebM, AVI; others run without one).
  Nothing is decoded or heard; resume positions are saved as on the device.

Still needs a device: anything that runs a game, performance and frame pacing,
Mali/KMSDRM/fbdev behaviour, real sleep and power, Wi-Fi, Bluetooth, audio routing,
rumble, LEDs, inputd/keymon, OSD, Files.pak, music and video playback (sound, AAC and video decoding, subtitles),
the tools' shell steps (Xtras install scripts, Device Sync's rsync, RetroAchievements'
7z prefetch), and the final check of any UI change.

## Debugging and headless use

- The log pane shows nextui's output and launch-loop lines; skipped commands are dimmed.
- `NXDESKTOP_BRIDGE_LOG=1` (nextui env) logs every injected key. The app strips other
  `NXDESKTOP_*` variables before starting nextui but passes this one through, so
  `open --env NXDESKTOP_BRIDGE_LOG=1 "workspace/desktop/build/NX Redux Desktop.app"`
  works too.
- **shmprobe** grabs frames without the app: create the shm, then run nextui on a
  Prepare'd folder:

  ```sh
  B=workspace/desktop/build
  NXDESKTOP_SHM=/nxds-probe $B/shmprobe --key 79 --out before.ppm --after after.ppm &
  P=$!; sleep 0.5    # the shm must exist before nextui starts
  NXDESKTOP_SHM=/nxds-probe SDL_VIDEODRIVER=offscreen DEVICE=brick $B/tg5040/nextui &
  wait $P; kill -9 $!
  ```

  `--key` takes SDL scancodes (see `build/keymap.json`). Without
  `NXDESKTOP_ROOT`/`DYLD_INSERT_LIBRARIES`, nextui uses `/tmp/nxdesktop/SDCARD`
  (make it a symlink to the folder) and the real `/tmp`.
- **Scripted app control** (test hook, off by default):
  `open --env NXDESKTOP_CONTROL=<dir> "workspace/desktop/build/NX Redux Desktop.app"`.
  `<dir>` must be a directory owned by you with mode 0700 (created that way if
  missing). Append commands to `<dir>/in`, results go to `<dir>/out`: `device`,
  `mode`, `folder`, `prepare`, `import`, `launch`, `relaunch`, `stop`, `key <name>
  [down|up|tap]`, `click/press/release/rclick <BUTTON>`, `state`, `snap <png>`,
  `log <file>`, `newwindow`, `quit`, with `@N` for the N-th window. The full list is
  at the top of `app/DebugControl.swift`.
- `NXDESKTOP_RESOURCES=<dir>` makes the app use another resources dir.
