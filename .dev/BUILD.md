# Building & Deploying

Build system and per-component iteration. Device facts are in
[DEVICES.md](DEVICES.md); on-device testing in [TESTING.md](TESTING.md).

## Build targets & platforms

The root `Makefile` runs on the **host** (macOS/Linux), not inside Docker.
Device builds (`tg5040`, `tg5050`) compile inside the LoveRetro Docker
toolchain images and produce flashable release archives.

| Platform | Device(s) | Toolchain |
|---|---|---|
| `tg5040` | Trimui Smart Pro / Brick / Brick Pro | `TOOLCHAIN_IMAGE_tg5040` in `toolchains.mk` |
| `tg5050` | Trimui Smart Pro S | `TOOLCHAIN_IMAGE_tg5050` in `toolchains.mk` |

`make all` builds both device platforms (`PLATFORMS = tg5040 tg5050`) and
packages one release zip **per device variant** into `releases/`:

| Zip suffix | Platform | Overlays | OSD |
|---|---|---|---|
| `-brick` | tg5040 | 768p | 1024x768 |
| `-brickpro` | tg5040 | 768p | 1024x768 |
| `-smartpro` | tg5040 | 720p | 1280x720 |
| `-smartpros` | tg5050 | 720p | 1280x720 |

Host requirements for device builds: Docker and `adb`. The first build for
a platform pulls its Docker image, pinned in `toolchains.mk`. Apple Silicon /
arm64 hosts are the least painful; x86_64 hosts have historically hit
cross-architecture dependency issues.

A macOS host build of nextui and the tools (no Docker, for UI work without a device) is
in [workspace/desktop/README.md](../workspace/desktop/README.md).

```bash
# firmware/UI only (fast — reuses prebuilt cores)
make all

# include emulator cores (slow; first build or core changes only)
make all COMPILE_CORES=true

# one platform and its devices' zips only
make all PLATFORMS=tg5050
```

## Deploy a full build

```bash
make deploy DEVICE=brickpro   # brick | brickpro | smartpro | smartpros
make deploy PLATFORM=tg5040   # resolves to that platform's first device
```

`make deploy` pushes `build/BASE/MinUI-<device>.zip` to
`/mnt/SDCARD/MinUI.zip` and reboots — a full OTA-style update. Payloads are
per-device: pushing the wrong device's zip leaves that unit without an OSD
overlay, since each zip carries only its own.

## Third-party prebuilts

ffplay, rsync, sqlite and glibc (all tg5040), SDL_drastic (NDS.pak) and tun.ko (tg5050) are not
committed: `workspace/all/prebuilts/<name>.sh` builds each from pinned, sha256-checked source
inside the toolchain image, into `workspace/all/prebuilts/output/<name>/<plat>/` (git-ignored, laid
out like `build/`). `make common` copies them into the release and stops if one is missing or was
built from other sources than the checkout has (`scripts/prebuilts.sh`). CI builds each in its own
cached `build-prebuilt` job. Locally, this builds the ones that are missing or old:

```sh
make build-prebuilts PLATFORM=tg5040   # the shared ones (ffplay rsync sqlite glibc) and sdl2-drastic
make build-prebuilts PLATFORM=tg5050   # the shared ones, sdl2-drastic and tun-ko
make build-prebuilt PLATFORM=tg5040 PREBUILT=ffplay   # just one
```

The MiSans UI fonts aren't committed either: `make setup` fetches them from Xiaomi
(`scripts/fetch-misans.py`, cached in `.cache/misans/`).

## Quick build (single component via Docker)

For fast iteration, build one component and push just that binary:

```bash
docker run --rm -v $(pwd)/workspace:/root/workspace \
  "$(sed -n 's/^TOOLCHAIN_IMAGE_tg5040=//p' toolchains.mk)" \
  /bin/bash -c 'source ~/.bashrc && cd /root/workspace/all/<component> && make PLATFORM=tg5040'
```

Then push per the destination rules:

- **bin/daemon binaries** (`nextui`, `minarch`, `audiomon`, `screenshot`,
  `screenrecorder`, `options`, `netplay`, …) → `/mnt/SDCARD/.system/bin/`
  and **need a `reboot`** to take effect.
- **Bundled Tools paks** → `/mnt/SDCARD/.system/paks/Tools/<Name>.pak/`
  (flattened layout — no platform subdir). No reboot; just relaunch the pak.
  Several pak names contain spaces (`Music Player.pak`, `Artwork
  Manager.pak`, …) — quote the whole remote path, including for `adb shell
  md5sum`.
- **PortMaster is not bundled** — the Xtras `portmaster` catalog entry
  installs it into the SD user layer. There is no elf any more: the tool pak
  is just `launch.sh`, copied from
  `.system/paks/Tools/Xtras.pak/catalog/portmaster/pak/` to
  `/mnt/SDCARD/Tools/PortMaster.pak/` by the Xtras install and re-synced by
  `install/update.sh` on every system update (the catalog's
  `ports_launch.sh` becomes `Emus/PORTS.pak/launch.sh` the same way). To test
  a launcher change without a full deploy, push the script to both places.

The full deploy rules (why the reboot, how to verify the push actually landed,
adb pitfalls) are in [TESTING.md](TESTING.md).

Component source lives in `workspace/all/<component>` (shared) and
`workspace/<platform>/` (platform-specific: `libmsettings`, `keymon`,
`install/`, cores Makefiles). Output lands in
`workspace/all/<component>/build/<platform>/`.

## Build gotchas

- **libmsettings first.** On a fresh tree, build
  `workspace/<platform>/libmsettings` in-container before anything that links
  `-lmsettings` (nearly everything). It is per-platform, not in
  `workspace/all/`.
- **Don't run two full `make` docker builds concurrently** on the same
  workspace mount — observed transient linker failures from resource
  exhaustion. Per-platform component jobs are fine.
- `workspace/hash.txt` (git short hash) must exist for in-container builds; `make version-files`
  writes it. `workspace/version.txt` (the release tag, written by the same target) is optional: without it
  the RetroAchievements User-Agent says `v0.0.0`.
- **A core, libchdr, libretro-common, rcheevos or unzip60 checkout at another commit than its pin stops the build**
  (`workspace/all/cores/check-pin.sh`); the message names the folder to remove, as the
  container sees it (`/root/workspace` is `workspace/`).
- `make clean` in a `workspace/all/<component>` dir typically wipes **all**
  platforms' `build/` — don't clean between the two platform builds of one
  component.
- **The shared drawing and input code (`API_SRCS` in `common/ui/ui.mk`) is
  statically compiled into every app binary.** A change
  to shared rendering/input code (e.g. `GFX_blitButton`) shows up only in
  binaries that were rebuilt — shipping a UI change means rebuilding every
  pak that draws it, not just nextui.
- Shared UI components live in `workspace/all/common/ui/`, one component per
  file, listed **only** in `common/ui/ui.mk` (`$(UI_COMPONENT_SRCS)`); app
  Makefiles include the fragment. New UI components are added to ui.mk, never
  to individual app Makefiles. There is no umbrella header — include exactly
  the `ui_*.h` you use.
- Patched vendored projects (SDL_drastic) are cloned at **pinned commits** by
  the platform Makefiles and patched from `workspace/all/other/`. Never
  regenerate a multi-file vendored patch with a plain `git diff` — untracked
  new files vanish from it; splice per-file sections instead.
- N64 is the mupen64plus-next libretro core (`workspace/all/cores/mupen64plus_next/`,
  patches in `workspace/all/cores/patches/mupen64plus_next/`, the built-in Rice
  plugin's in `…/mupen64plus_next/rice/patches/`).
- **Adding a device:** the device-marker cleanup
  `rm -f $SDCARD_PATH/tg5040-brick tg5040-brickpro tg5040-smartpro tg5050-smartpros`
  is hardcoded in two places (`workspace/tg5040/install/boot.sh`,
  `workspace/tg5050/install/boot.sh`) and must match the Makefile `DEVICES` list.
  The same marker is how `boot.sh` refuses another platform's `MinUI.zip`
  (`OTHER_PLATFORM`, set at the top of each file: a zip holding
  `$OTHER_PLATFORM-*` is not installed), so a new platform needs its own value
  there and the check extended to more than one name. The install block, from
  `# install/update` to `LAUNCH_PATH=`, must stay identical in the two files.

## IDE setup (clangd)

The project uses **clangd** (VS Code: the llvm-vs-code-extensions.vscode-clangd
extension; the Microsoft C/C++ IntelliSense is disabled in
`.vscode/settings.json`). Run `make compile-commands` after cloning
(`compile_commands.json` is gitignored, per-clone).

`make compile-commands` also assembles a two-part include shim so device
translation units parse on macOS: `.clangd-shim/` (rcheevos symlinks +
docker-extracted sysroot headers, self-healing re-extract) plus the committed
stubs in `scripts/clangd/include/` (glibc-only APIs via `#include_next`; the
stubs show bogus errors if opened directly — expected). Known non-parsing
files: `common/generic_*` (textually included into each platform's
`platform.c`, `keymon.c` or `msettings.c`), mediaplayer's ffplay tree.

For unused-include sweeps, drive clangd over LSP (its `--check` mode doesn't
emit unused-include diagnostics); expect false positives on umbrella headers
(`common/sdl.h` carries IWYU export pragmas) and always verify removals with
full docker builds on **both** platforms.

## Formatting

```bash
make format                 # clang-format -i over tracked .c/.h
./scripts/install-hooks.sh  # pre-commit formatting hook
```
