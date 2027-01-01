#!/usr/bin/env bash
# Host test for the PortMaster tool-pak launcher
# (skeleton/SYSTEM/<plat>/paks/Tools/Xtras.pak/catalog/portmaster/pak/launch.sh).
# This drives it under sh against a fake
# card with stub python3 / show2.elf / nextval.elf binaries. The patch
# expressions are GNU-sed one-liners (busybox sed on device), so GNU sed is
# required on the host: macOS needs `brew install gnu-sed` (gsed).
set -u
cd "$(dirname "$0")/../.."
ROOT="$PWD"
FAILS=0
say()  { printf '%s\n' "$*"; }
pass() { say "PASS: $*"; }
fail() { say "FAIL: $*"; FAILS=$((FAILS+1)); }

if sed --version 2>/dev/null | grep -q 'GNU sed'; then
  GSED="$(command -v sed)"
elif command -v gsed >/dev/null 2>&1; then
  GSED="$(command -v gsed)"
else
  say "SKIP: needs GNU sed (brew install gnu-sed)"; exit 0
fi

L40="$ROOT/skeleton/SYSTEM/tg5040/paks/Tools/Xtras.pak/catalog/portmaster/pak/launch.sh"
L50="$ROOT/skeleton/SYSTEM/tg5050/paks/Tools/Xtras.pak/catalog/portmaster/pak/launch.sh"
# tg5040 carries Brick-only patches (Brick Pro sticks, pugwash UI scale);
# otherwise the two must match, so tg5050 may add nothing of its own.
[ -z "$(diff "$L40" "$L50" | grep '^>' | grep -v 'mod_TrimUI.txt (HOME)$')" ] \
  && pass "tg5050 launch.sh is tg5040 minus the Brick-only patches" || fail "tg5040/tg5050 launch.sh diverge beyond the Brick-only patches"
grep -q 'NX Redux: Brick Pro sticks' "$L50" || grep -q 'NX Redux: UI scale' "$L50" \
  && fail "tg5050 launch.sh carries a Brick-only patch" || pass "Brick-only patches stay out of tg5050"

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
SD="$TMP/sd"
PM="$SD/Emus/shared/PortMaster"
ROMS="$SD/Roms/Ports (PORTS)"
LOGS="$SD/.userdata/tg5040/logs"
BIN="$TMP/bin"
mkdir -p "$BIN" "$PM/bin" "$PM/files" "$PM/pylibs/harbourmaster" \
         "$ROMS/.ports/apotris" "$LOGS" "$SD/.system/bin" "$SD/.userdata/shared" \
         "$SD/Tools/PortMaster.pak"
ln -sf "$GSED" "$BIN/sed"

# ---- stubs --------------------------------------------------------------
# show2.elf: record its argv, sit until killed (like the real one).
cat > "$BIN/show2.elf" <<EOF
#!/usr/bin/env bash
printf '%s\n' "\$*" >> "$TMP/show2.log"
if printf '%s' "\$*" | grep -q -- '--timeout='; then exit 0; fi
sleep 30
EOF
# nextval.elf: the button-layout query; value comes from a fixture file.
cat > "$BIN/nextval.elf" <<EOF
#!/usr/bin/env bash
printf '{"buttonlayout": %s}\n' "\$(cat "$TMP/layout" 2>/dev/null || echo 0)"
EOF
# nx_button_layout.sh: the real one from the repo.
cp "$ROOT/skeleton/SYSTEM/tg5040/bin/nx_button_layout.sh" "$SD/.system/bin/nx_button_layout.sh"
# python3: (a) disable_python_function.py -> append a marker to the target;
# (b) pugwash -> log the run, snapshot gamecontrollerdb.txt, and act on the
# one-shot simulation flags (first_run re-extract, self-update reboot).
cat > "$PM/bin/python3" <<EOF
#!/usr/bin/env bash
case "\$1" in
  *disable_python_function.py)
    printf '# %s disabled\n' "\$3" >> "\$2"; exit 0 ;;
  pugwash)
    n=\$(( \$(cat "$TMP/runs" 2>/dev/null || echo 0) + 1 )); echo "\$n" > "$TMP/runs"
    cp -f "$PM/gamecontrollerdb.txt" "$TMP/db_seen_by_pugwash.\$n" 2>/dev/null
    env > "$TMP/env_seen_by_pugwash.\$n"
    if [ -f "$TMP/simulate_first_run" ]; then
      rm -f "$TMP/simulate_first_run"
      printf 'PORTS = "/mnt/SDCARD/Roms/PORTS"\nIMGS = "/mnt/SDCARD/Imgs/PORTS"\n' > "$PM/pylibs/harbourmaster/platform.py"
    fi
    if [ -f "$TMP/simulate_first_run_pkg" ]; then
      rm -f "$TMP/simulate_first_run_pkg"
      printf 'PORTS = "/mnt/SDCARD/Roms/PORTS"\nIMGS = "/mnt/SDCARD/Imgs/PORTS"\n' > "$PM/pylibs/harbourmaster/platform/trimui.py"
    fi
    if [ -f "$TMP/simulate_reboot" ]; then
      rm -f "$TMP/simulate_reboot"; touch "$PM/.pugwash-reboot"
    fi
    for _ in \$(seq 50); do [ -s "$TMP/sleepmon" ] && break; sleep 0.1; done
    echo "pugwash \$n" >> "$TMP/sleepmon"
    [ -f "$TMP/simulate_hold" ] && touch "$TMP/poweroff"
    [ -f "$TMP/simulate_signal" ] && kill -TERM \$PPID
    echo "pugwash run \$n"; exit 0 ;;
esac
exit 1
EOF
# killall: on macOS killall matches the interpreter name ("bash") for a
# script stub, so the launcher's `killall show2.elf` would miss it. Shim it
# to pkill by full path (also fine on Linux).
cat > "$BIN/killall" <<EOF
#!/usr/bin/env bash
[ "\$1" = -9 ] && shift
[ "\$1" = show2.elf ] && { pkill -9 -f "$BIN/show2.elf"; exit 0; }
exit 1
EOF
# sleepmon.elf: the power button; notes its library path and the TERM that stops it.
cat > "$BIN/sleepmon.elf" <<EOF
#!/usr/bin/env bash
trap 'echo stopped >> "$TMP/sleepmon"; exit 0' TERM
echo "started libs=\${LD_LIBRARY_PATH:-}" >> "$TMP/sleepmon"
while :; do sleep 0.1; done
EOF
chmod +x "$BIN/sleepmon.elf"
chmod +x "$BIN/show2.elf" "$BIN/nextval.elf" "$BIN/killall" "$PM/bin/python3"

# ---- runtime fixtures (upstream shapes the patches key on) ---------------
seed_runtime() {
  echo 'pugwash-gui' > "$PM/pugwash"
  printf '2026.09.08-0809\n' > "$PM/version"
  # The 2026.09.19+ probe, cut down to the lines the NX Redux patches anchor on.
  cat > "$PM/device_info.txt" <<'EOF'
export CFW_NAME="Unknown"
if [ "$CFW_NAME" = "Unknown" ] && { [ -f "/etc/os-release" ] || [ -f "/usr/lib/os-release" ]; }; then
    export CFW_NAME="os-release"
fi
if [ "$CFW_VERSION" = "Unknown" ] && { [ -f "/etc/os-release" ] || [ -f "/usr/lib/os-release" ]; }; then
    export CFW_VERSION="os-release"
fi
detect_dynamic_controls() {
    ANALOG_STICKS=0
    export ANALOG_STICKS
    export ANALOG_TRIGGERS
}
CAPS=()
export DEVICE_CAPABILITIES="$(echo "${CAPS[@]}" | tr ' ' '\n' | sort -u | tr '\n' ' ' | sed 's/[ \t]*$//')"
EOF
  printf 'PORTS = "/mnt/SDCARD/Roms/PORTS"\nIMGS = "/mnt/SDCARD/Imgs/PORTS"\n' > "$PM/pylibs/harbourmaster/platform.py"
  mkdir -p "$PM/pylibs/harbourmaster/__pycache__"; touch "$PM/pylibs/harbourmaster/__pycache__/stale.pyc"
  rm -rf "$PM/pylibs/harbourmaster/platform"
  printf 'CUR_TTY="/dev/fd/1"\nexport HOME="/mnt/SDCARD/Data/home"\n' > "$PM/mod_TrimUI.txt"
  echo 'nintendo-db' > "$PM/files/gamecontrollerdb_nintendo.txt"
  echo 'xbox-db'     > "$PM/files/gamecontrollerdb_xbox.txt"
  echo 'stale-db'    > "$PM/gamecontrollerdb.txt"
  echo 'py' > "$PM/disable_python_function.py"
  cat > "$PM/bin/busybox" <<'EOF'
#!/usr/bin/env bash
[ "$1" = "--list" ] && printf 'ls\nsh\n'
EOF
  chmod +x "$PM/bin/busybox"
  rm -f "$PM/bin/busybox_wrappers.done" "$PM/bin/ls"
  rm -rf "$PM/config"
  # ports on the card
  printf '#!/bin/bash\ncd /roms/ports/PortMaster\n' > "$ROMS/Apotris.sh"
  printf '#!/bin/bash\necho stock\n' > "$ROMS/Celeste.sh"
  mkdir -p "$PM/patchedScripts"; printf '#!/usr/bin/env bash\necho patched\n' > "$PM/patchedScripts/Celeste.sh"
  printf '{"items": ["Apotris.sh", "apotris/"]}\n' > "$ROMS/.ports/apotris/port.json"
  echo 'cover-bytes' > "$ROMS/.ports/apotris/cover.png"
  # a third-party port with no art of its own: PortMaster's cached screenshot
  mkdir -p "$ROMS/.ports/nxgame" "$PM/config/images_nextos" "$PM/lib"
  printf '{"items": ["NX Game.sh", "nxgame/"], "name": "nxgame.zip"}\n' > "$ROMS/.ports/nxgame/port.json"
  echo 'shot-bytes' > "$PM/config/images_nextos/NXGame.screenshot.jpg"
  echo 'gles1' > "$PM/lib/libGLESv1_CM.so.1"; rm -f "$PM/lib/libGLESv1_CM.so"
  rm -rf "$ROMS/.media"
  echo 'cache' > "$SD/.userdata/tg5040/emulist_cache.txt"
  echo 'cache' > "$SD/.userdata/tg5040/romindex_cache.txt"
  rm -rf "$SD/.userdata/shared/xtras"
  rm -f "$TMP/runs" "$TMP/show2.log" "$TMP"/db_seen_by_pugwash.* "$TMP"/env_seen_by_pugwash.*
  rm -f "$PM/.pugwash-reboot" "$TMP/sleepmon"
}

run_launcher() {
  rm -f "$TMP/sleepmon" # a "stopped" from the run before would end the settle below at once
  PATH="$BIN:$PATH" \
  PLATFORM=tg5040 \
  SDCARD_PATH="$SD" \
  SYSTEM_PATH="$SD/.system" \
  SHARED_SYSTEM_PATH="$SD/.system/shared" \
  USERDATA_PATH="$SD/.userdata/tg5040" \
  SHARED_USERDATA_PATH="$SD/.userdata/shared" \
  LOGS_PATH="$LOGS" \
  LD_LIBRARY_PATH=/started/with \
  sh "${LAUNCHER:-$L40}" "$@" || return
  sleepmon_settle
}
# It is told to stop as the launcher exits: let it, or its last line lands in the next run's log.
sleepmon_settle() {
  [ -f "$TMP/sleepmon" ] || return 0
  for _ in $(seq 50); do grep -q stopped "$TMP/sleepmon" && break; sleep 0.1; done
}

# ---- 1. not installed -----------------------------------------------------
echo 0 > "$TMP/layout"
seed_runtime; rm -f "$PM/pugwash"
rc=0; run_launcher || rc=$?
[ "$rc" = 0 ] && pass "not installed: exits 0" || fail "not installed: exit $rc"
grep -q 'not installed' "$TMP/show2.log" 2>/dev/null \
  && pass "not installed: show2 message shown" || fail "not installed: no show2 message"
[ ! -f "$TMP/runs" ] && pass "not installed: pugwash not run" || fail "not installed: pugwash ran"

# ---- 2. normal run, nintendo layout ---------------------------------------
seed_runtime
rc=0; run_launcher || rc=$?
[ "$rc" = 0 ] && pass "run: exits 0" || fail "run: exit $rc"
[ "$(cat "$TMP/runs")" = 1 ] && pass "run: pugwash ran once" || fail "run: pugwash ran $(cat "$TMP/runs" 2>/dev/null) times"
grep -q 'Launching PortMaster' "$TMP/show2.log" && pass "run: launching splash shown" || fail "run: no launching splash"
pgrep -f "$BIN/show2.elf" >/dev/null && fail "run: show2 still running after launcher exit" || pass "run: show2 not left running"
[ "$(cat "$TMP/db_seen_by_pugwash.1")" = 'xbox-db' ] && pass "run: pugwash saw the xbox db" || fail "run: pugwash saw '$(cat "$TMP/db_seen_by_pugwash.1" 2>/dev/null)'"
[ "$(cat "$PM/gamecontrollerdb.txt")" = 'nintendo-db' ] && pass "run: user layout (nintendo) restored" || fail "run: db after run is '$(cat "$PM/gamecontrollerdb.txt")'"
grep -q "^HOME=$SD/.userdata/shared/PORTS-portmaster$" "$TMP/env_seen_by_pugwash.1" && pass "run: HOME pointed at PORTS-portmaster" || fail "run: HOME wrong"
grep -q "^HM_PORTS_DIR=$ROMS/.ports$" "$TMP/env_seen_by_pugwash.1" && pass "run: HM_PORTS_DIR set" || fail "run: HM_PORTS_DIR wrong"
grep -q "^SSL_CERT_FILE=$PM/ssl/certs/ca-certificates.crt$" "$TMP/env_seen_by_pugwash.1" && pass "run: SSL_CERT_FILE set" || fail "run: SSL_CERT_FILE wrong"
[ -f "$LOGS/portmaster.txt" ] && pass "run: launcher log written" || fail "run: launcher log missing"
grep -q 'pugwash run 1' "$LOGS/portmaster_pugwash.txt" 2>/dev/null && pass "run: pugwash log tee'd" || fail "run: pugwash log missing"
grep -q '"disclaimer": true' "$PM/config/config.json" 2>/dev/null && pass "run: default config written" || fail "run: default config missing"
# patches
[ ! -e "$PM/pylibs/harbourmaster/__pycache__/stale.pyc" ] && pass "patch: pycache cleared" || fail "patch: pycache kept"
grep -q "\"$ROMS\"" "$PM/pylibs/harbourmaster/platform.py" && pass "patch: platform.py PORTS path" || fail "patch: platform.py PORTS path missing"
grep -q "\"$ROMS/.media\"" "$PM/pylibs/harbourmaster/platform.py" && pass "patch: platform.py IMGS path" || fail "patch: platform.py IMGS path missing"
grep -q 'portmaster_install disabled' "$PM/pylibs/harbourmaster/platform.py" && pass "patch: portmaster_install disabled" || fail "patch: portmaster_install not disabled"
grep -q "$SD/.userdata/shared/PORTS-portmaster" "$PM/mod_TrimUI.txt" && pass "patch: mod_TrimUI HOME" || fail "patch: mod_TrimUI HOME missing"
grep -q '^CUR_TTY="/dev/null"' "$PM/mod_TrimUI.txt" && ! grep -q '/dev/fd/1' "$PM/mod_TrimUI.txt" \
  && pass "patch: mod_TrimUI CUR_TTY no longer reopens the port's log" || fail "patch: mod_TrimUI CUR_TTY still /dev/fd/1"
grep -q "^export controlfolder=\"$PM\"$" "$PM/control.txt" && pass "patch: control.txt controlfolder" || fail "patch: control.txt controlfolder wrong"
grep -q 'PM_PORTNAME="${PM_SCRIPTNAME%.sh}"' "$PM/control.txt" && pass "patch: control.txt PM_PORTNAME" || fail "patch: control.txt PM_PORTNAME wrong"
grep -q 'export GPTOKEYB2="$ESUDO env LD_PRELOAD=$controlfolder/libinterpose.aarch64.so $controlfolder/gptokeyb2 $ESUDOKILL"' "$PM/control.txt" && pass "patch: control.txt GPTOKEYB2" || fail "patch: control.txt GPTOKEYB2 wrong"
# post-run sync
grep -q "^cd $PM$" "$ROMS/Apotris.sh" && pass "post: port script path fixed" || fail "post: port script path not fixed"
head -1 "$ROMS/Apotris.sh" | grep -q '^#!/usr/bin/env bash$' && pass "post: port script shebang fixed" || fail "post: shebang not fixed"
grep -q 'echo stock' "$ROMS/Celeste.sh" && [ ! -e "$PM/patchedScripts" ] && pass "post: patchedScripts retired, port script left alone" || fail "post: patchedScripts still applied or kept"
[ "$(cat "$ROMS/.media/Apotris.png" 2>/dev/null)" = 'cover-bytes' ] && pass "post: cover art synced to .media" || fail "post: cover art missing"
[ "$(cat "$ROMS/.media/NX Game.png" 2>/dev/null)" = 'shot-bytes' ] && pass "post: no port art -> PortMaster's cached screenshot" || fail "post: catalog screenshot fallback missing"
[ "$(cat "$PM/lib/libGLESv1_CM.so" 2>/dev/null)" = 'gles1' ] && pass "post: unversioned libGLESv1_CM.so made (tg5040)" || fail "post: libGLESv1_CM.so missing"
[ ! -e "$SD/.userdata/tg5040/emulist_cache.txt" ] && [ ! -e "$SD/.userdata/tg5040/romindex_cache.txt" ] && pass "post: launcher caches invalidated" || fail "post: launcher caches survived"
# extras.elf owns the version record (catalog version); the launcher must not touch it.
[ ! -e "$SD/.userdata/shared/xtras/portmaster.version" ] && pass "post: xtras version marker left to extras.elf" || fail "post: launcher wrote xtras marker '$(cat "$SD/.userdata/shared/xtras/portmaster.version" 2>/dev/null)'"
[ -x "$PM/bin/ls" ] && grep -q 'busybox ls' "$PM/bin/ls" && [ ! -e "$PM/bin/sh" ] && [ -f "$PM/bin/busybox_wrappers.done" ] && pass "post: busybox wrappers recreated" || fail "post: busybox wrappers missing"

# ---- 3. second run is idempotent (patches not duplicated) ----------------
printf '#!/bin/bash\n' > "$ROMS/.nxtmp_Cut.sh" # left by a power cut
rc=0; run_launcher || rc=$?
[ "$(cat "$ROMS/.nxtmp_Cut.sh")" = '#!/bin/bash' ] && pass "post: a leftover temp copy is not taken for a port" || fail "post: edited a leftover temp copy"
rm -f "$ROMS/.nxtmp_Cut.sh"
[ "$(grep -c '^ln() {' "$PM/control.txt")" = 1 ] && [ "$(grep -c 'NX Redux: UI scale' "$PM/pugwash")" -le 1 ] && pass "idempotent: control.txt and pugwash patched once" || fail "idempotent: patches duplicated"

# ---- 4. xbox layout restored after pugwash --------------------------------
echo 1 > "$TMP/layout"
seed_runtime
run_launcher >/dev/null 2>&1
[ "$(cat "$PM/gamecontrollerdb.txt")" = 'xbox-db' ] && pass "xbox: user layout restored" || fail "xbox: db after run is '$(cat "$PM/gamecontrollerdb.txt")'"
echo 0 > "$TMP/layout"

# ---- 5. retry when pugwash re-extracted unpatched pylibs -----------------
seed_runtime; touch "$TMP/simulate_first_run"
run_launcher >/dev/null 2>&1
[ "$(cat "$TMP/runs")" = 2 ] && pass "retry: pugwash re-run once after fresh pylibs" || fail "retry: ran $(cat "$TMP/runs") times"
grep -q "\"$ROMS\"" "$PM/pylibs/harbourmaster/platform.py" && pass "retry: platform.py re-patched" || fail "retry: platform.py left unpatched"

# ---- 6. self-update reboot marker loops -----------------------------------
seed_runtime; touch "$TMP/simulate_reboot"
run_launcher >/dev/null 2>&1
[ "$(cat "$TMP/runs")" = 2 ] && pass "reboot marker: pugwash restarted" || fail "reboot marker: ran $(cat "$TMP/runs") times"
[ ! -e "$PM/.pugwash-reboot" ] && pass "reboot marker: consumed" || fail "reboot marker: left behind"

# ---- 6b. 2026.10.18+ layout: PlatformTrimUI in the platform/ package ------
# Python imports harbourmaster/platform/ over the platform.py marker beside it,
# so the paths and the portmaster_install disable must land in trimui.py.
seed_pkg() {
  seed_runtime
  mkdir -p "$PM/pylibs/harbourmaster/platform/__pycache__"
  touch "$PM/pylibs/harbourmaster/platform/__pycache__/stale.pyc"
  printf 'PORTS = "/mnt/SDCARD/Roms/PORTS"\nIMGS = "/mnt/SDCARD/Imgs/PORTS"\n' > "$PM/pylibs/harbourmaster/platform/trimui.py"
  printf '# NOT CODE: a marker for older spruce releases.\n' > "$PM/pylibs/harbourmaster/platform.py"
}
seed_pkg
run_launcher >/dev/null 2>&1
T="$PM/pylibs/harbourmaster/platform/trimui.py"
grep -q "\"$ROMS\"" "$T" && grep -q "\"$ROMS/.media\"" "$T" && ! grep -q '/Roms/PORTS' "$T" \
  && pass "package: trimui.py paths patched" || fail "package: trimui.py paths left stock"
grep -q 'portmaster_install disabled' "$T" && pass "package: portmaster_install disabled in trimui.py" || fail "package: portmaster_install not disabled in trimui.py"
grep -q 'gamelist_add disabled' "$T" && pass "package: gamelist_add disabled in trimui.py" || fail "package: gamelist_add not disabled in trimui.py"
grep -q 'portmaster_install disabled' "$PM/pylibs/harbourmaster/platform.py" && fail "package: patched the unused platform.py" || pass "package: platform.py marker left alone"
[ ! -e "$PM/pylibs/harbourmaster/platform/__pycache__/stale.pyc" ] && pass "package: platform/ pycache cleared" || fail "package: platform/ pycache kept"
seed_pkg; touch "$TMP/simulate_first_run_pkg"
run_launcher >/dev/null 2>&1
[ "$(cat "$TMP/runs")" = 2 ] && grep -q "\"$ROMS\"" "$T" && pass "package: retry re-patches a fresh trimui.py" || fail "package: retry ran $(cat "$TMP/runs") times"

# ---- 6c. the power button: sleepmon.elf runs while the app does ------------
sleepmon_log() {
  tr '\n' ' ' < "$TMP/sleepmon"
}
for plat in tg5040 tg5050; do
  LAUNCHER="$TMP/launch.$plat.sh"
  sed "s#/tmp/poweroff#$TMP/poweroff#g" "$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/launch.sh" > "$LAUNCHER"
  seed_runtime; touch "$TMP/simulate_reboot"
  run_launcher >/dev/null 2>&1
  got="$(sleepmon_log)"
  [ "$got" = "started libs=/started/with pugwash 1 pugwash 2 stopped " ] \
    && pass "power $plat: one sleepmon across pugwash restarts, on the launcher's own libraries, stopped after" || fail "power $plat: sleepmon log '$got'"
  # A hold leaves /tmp/poweroff, then poweroff_next signals the launcher:
  # either way nothing after pugwash may touch the card.
  for how in hold signal; do
    seed_runtime; touch "$TMP/simulate_$how"
    rc=0; run_launcher >/dev/null 2>&1 || rc=$?
    sleepmon_settle
    got="$(sleepmon_log)"
    [ "$got" = "started libs=/started/with pugwash 1 stopped " ] && [ -e "$SD/.userdata/tg5040/emulist_cache.txt" ] && [ ! -e "$ROMS/.media" ] \
      && pass "power $plat: $how leaves the card alone (exit $rc)" || fail "power $plat: $how: post-run steps ran, or sleepmon log '$got'"
    rm -f "$TMP/simulate_$how" "$TMP/poweroff"
  done
done
unset LAUNCHER

# ---- 7. --patch-only (ports_launch.sh after an install / self-update) -----
# PortMaster's install and self-update put back the stock control.txt; the Ports launcher runs the tool's patch-only
# mode before a port when control.txt isn't the patched one.
seed_runtime
printf 'controlfolder=/roms/ports/PortMaster\nsource /roms/ports/PortMaster/device_info.txt\n' > "$PM/control.txt"
rm -f "$LOGS/portmaster.txt"
out="$(run_launcher --patch-only 2>&1)"; rc=$?
[ "$rc" = 0 ] && pass "patch-only: exits 0" || fail "patch-only: exit $rc"
grep -q 'Patched for NxRedux' "$PM/control.txt" && grep -q "^export controlfolder=\"$PM\"$" "$PM/control.txt" \
  && pass "patch-only: control.txt patched" || fail "patch-only: control.txt left stock"
grep -q 'NX Redux: exFAT/FAT32 compat' "$PM/control.txt" && pass "patch-only: control.txt carries the ln fallback" || fail "patch-only: ln fallback missing"
grep -q 'NX Redux: PowerVR SDL contexts' "$PM/control.txt" && grep -q '^export HC_PURE_SDL_CONTEXTS=1 ' "$PM/control.txt" \
  && pass "patch-only: control.txt keeps NextOS GL contexts SDL-owned (tg5040)" || fail "patch-only: PowerVR SDL contexts block missing"
grep -q 'PowerVR SDL contexts' "$L50" && fail "tg5050 launch.sh carries the PowerVR block (its GPU is Mali)" || pass "tg5050 launch.sh has no PowerVR block"
grep -q 'portmaster_install disabled' "$PM/pylibs/harbourmaster/platform.py" \
  && pass "patch-only: the other patches applied" || fail "patch-only: other patches missing"
[ ! -e "$PM/patchedScripts" ] && pass "patch-only: patchedScripts retired" || fail "patch-only: patchedScripts kept"
printf '%s' "$out" | grep -q 'not found' && fail "patch-only: called an undefined function: $(printf '%s' "$out" | grep 'not found')" \
  || pass "patch-only: every patch step defined before use"
[ ! -f "$TMP/runs" ] && pass "patch-only: pugwash not run" || fail "patch-only: pugwash ran"
[ ! -f "$TMP/sleepmon" ] && pass "patch-only: no sleepmon" || fail "patch-only: sleepmon started"
[ ! -f "$TMP/show2.log" ] && pass "patch-only: no splash" || fail "patch-only: splash shown"
[ ! -f "$LOGS/portmaster.txt" ] && printf '%s' "$out" | grep -q 'NxRedux patches applied' \
  && pass "patch-only: output to the caller, not portmaster.txt" || fail "patch-only: log redirected"
seed_runtime; rm -f "$PM/pugwash"
rc=0; run_launcher --patch-only >/dev/null 2>&1 || rc=$?
[ "$rc" = 0 ] && [ ! -f "$TMP/show2.log" ] && pass "patch-only: not installed exits quietly" || fail "patch-only: not installed rc $rc"
# The guard checks control.txt's newest marker: tg5040 adds the PowerVR block.
cmark() { [ "$1" = tg5040 ] && echo 'NX Redux: PowerVR SDL contexts' || echo 'NX Redux: exFAT/FAT32 compat'; }
for P in "$ROOT"/skeleton/SYSTEM/tg50?0/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh; do
  grep -q "grep -q '$(cmark "$(printf '%s' "$P" | grep -o 'tg50[45]0')")' \"\$EMU_DIR/control.txt\"" "$P" && grep -q 'sh "$PM_TOOL" --patch-only' "$P" \
    && grep -q "grep -q 'NX Redux: TrimUI firmware' \"\$DI\"" "$P" \
    && grep -q "grep -q -- '--patch-only' \"\$PM_TOOL\"" "$P" && ! grep -q 'patch_device_info' "$P" \
    && pass "ports_launch: patches an unpatched control.txt ($(printf '%s' "$P" | grep -o 'tg50[45]0'))" \
    || fail "ports_launch: no patch guard in $P"
done

# ---- 8. device_info.txt patches (2026.09.19+ probe) -------------------------
# They only act on TrimUI (/usr/trimui), so run them here as functions cut out
# of launch.sh with that guard dropped.
DIT="$TMP/di"; mkdir -p "$DIT"
for plat in tg5040 tg5050; do
  L="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/launch.sh"
  awk '/^nx_edit\(\) \{/,/^}$/; /^(patch|drop)_device_info_(trimui|brickpro_sticks|trimui_cap)\(\) \{/,/^}$/' "$L" \
    | sed 's#\[ -d /usr/trimui \] || return 0#:#' > "$DIT/fns.$plat.sh"
  cp "$PM/device_info.txt" "$DIT/device_info.txt"
  echo cached > "$DIT/device_info_trimui_trimui_brick.env"
  echo cached > "$DIT/device_info_unknown_unknown.env"
  (cd "$DIT" && . "./fns.$plat.sh" && for i in 1 2; do
     patch_device_info_trimui "$DIT/device_info.txt"
     type patch_device_info_brickpro_sticks >/dev/null 2>&1 && patch_device_info_brickpro_sticks "$DIT/device_info.txt"
     drop_device_info_trimui_cap "$DIT/device_info.txt"
   done)
  D="$DIT/device_info.txt"
  grep -q 'smartpros) export DEVICE_NAME="TrimUI Smart Pro S"' "$D" && pass "di $plat: TrimUI model" || fail "di $plat: TrimUI model missing"
  grep -q 'NX Redux: TrimUI capability' "$D" && fail "di $plat: trimui capability added" || pass "di $plat: no trimui capability (!trimui ports stay listed)"
  [ "$(grep -c 'NX Redux: TrimUI firmware' "$D")" = 1 ] \
    && pass "di $plat: applied once" || fail "di $plat: duplicated"
  [ ! -e "$DIT/device_info_trimui_trimui_brick.env" ] && [ ! -e "$DIT/device_info_unknown_unknown.env" ] \
    && pass "di $plat: stale probe caches dropped" || fail "di $plat: stale probe cache kept"
  if [ "$plat" = tg5040 ]; then
    grep -q 'NX Redux: Brick Pro sticks' "$D" && pass "di $plat: Brick Pro sticks" || fail "di $plat: Brick Pro sticks missing"
  fi
done

# ---- 8b. older builds' trimui capability is removed again ----------------------
# They added "trimui" to the capabilities (array form, later add_cap form), so
# PortMaster hid "!trimui" ports, some of which run with NX Redux's fixes.
# Each probe style, patched each way, must come back byte-identical, and its
# capabilities must keep everything but trimui.
CAPT="$TMP/caps"; mkdir -p "$CAPT"
caps_run() { # $1 = device_info file; prints DEVICE_CAPABILITIES
  CFW_NAME=TrimUI bash -c '. "$1"; echo "$DEVICE_CAPABILITIES"' _ "$1"
}
EXPORT_LINE='export DEVICE_CAPABILITIES="$(printf '"'"'%s\n'"'"' $CAPS | sort -u | tr '"'"'\n'"'"' '"'"' '"'"' | sed '"'"'s/[ \t]*$//'"'"')"'
printf '%s\n' 'CAPS=""' 'add_cap() { CAPS="$CAPS $1"; }' 'add_cap "aarch64"' "$EXPORT_LINE" > "$CAPT/string.orig"
printf '%s\n' 'CAPS=()' 'CAPS+=("aarch64")' \
  'export DEVICE_CAPABILITIES="$(printf '"'"'%s\n'"'"' "${CAPS[@]}" | sort -u | tr '"'"'\n'"'"' '"'"' '"'"' | sed '"'"'s/[ \t]*$//'"'"')"' \
  > "$CAPT/array.orig"
old_patch() { # $1 = original, $2 = how the old build appended trimui
  awk -v add="$2" '/^export DEVICE_CAPABILITIES=/ { print "# NX Redux: TrimUI capability (ports opt out with !trimui)"; print "[ \"$CFW_NAME\" = \"TrimUI\" ] && " add } { print }' "$1"
}
for plat in tg5040 tg5050; do
  for kind in string array; do
    for form in 'CAPS+=("trimui")' 'add_cap "trimui"'; do
      [ "$kind" = array ] && [ "$form" = 'add_cap "trimui"' ] && continue
      old_patch "$CAPT/$kind.orig" "$form" > "$CAPT/t.txt"
      echo cached > "$CAPT/device_info_trimui_trimui_brick.env"
      (cd "$CAPT" && PATH="$BIN:$PATH" && . "$DIT/fns.$plat.sh" && drop_device_info_trimui_cap "$CAPT/t.txt" && drop_device_info_trimui_cap "$CAPT/t.txt")
      cmp -s "$CAPT/t.txt" "$CAPT/$kind.orig" && pass "drop $plat $kind [$form]: file restored" || fail "drop $plat $kind [$form]: file differs"
      got="$(caps_run "$CAPT/t.txt")"
      [ "$got" = aarch64 ] && pass "drop $plat $kind [$form]: caps '$got'" || fail "drop $plat $kind [$form]: caps '$got'"
      [ ! -e "$CAPT/device_info_trimui_trimui_brick.env" ] && pass "drop $plat $kind [$form]: probe cache dropped" || fail "drop $plat $kind [$form]: stale cache kept"
    done
  done
  cp "$CAPT/string.orig" "$CAPT/t.txt"; echo cached > "$CAPT/device_info_trimui_trimui_brick.env"
  (cd "$CAPT" && . "$DIT/fns.$plat.sh" && drop_device_info_trimui_cap "$CAPT/t.txt")
  cmp -s "$CAPT/t.txt" "$CAPT/string.orig" && [ -e "$CAPT/device_info_trimui_trimui_brick.env" ] \
    && pass "drop $plat: unpatched file and its cache left alone" || fail "drop $plat: touched an unpatched file"
done

# ---- 9. ports_launch.sh calls --patch-only only when something is unpatched ---
# Runs the real ports_launch.sh with no ROM (it stops right after the guard)
# against a stub tool that records each call.
G="$TMP/guard"
guard_run() { # $1 = platform; prints how many times the tool ran
  rm -f "$G/tool.calls"
  SDCARD_PATH="$G/sd" USERDATA_PATH="$G/sd/.userdata/$1" SHARED_USERDATA_PATH="$G/sd/.userdata/shared" \
  SHARED_SYSTEM_PATH="$G/sd/.system/shared" LOGS_PATH="$G/logs" \
    sh "$G/sd/Emus/PORTS.pak/launch.sh" >/dev/null 2>&1
  [ -f "$G/tool.calls" ] && wc -l < "$G/tool.calls" | tr -d ' ' || echo 0
}
for plat in tg5040 tg5050; do
  rm -rf "${G:?}"; mkdir -p "$G/sd/Emus/PORTS.pak" "$G/sd/Emus/shared/PortMaster" "$G/sd/Tools/PortMaster.pak" "$G/logs"
  cp "$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh" "$G/sd/Emus/PORTS.pak/launch.sh"
  printf '#!/bin/sh\n# supports --patch-only\necho "$*" >> "%s"\n' "$G/tool.calls" > "$G/sd/Tools/PortMaster.pak/launch.sh"
  GPM="$G/sd/Emus/shared/PortMaster"
  printf '# ---- NX Redux: exFAT/FAT32 compat for port scripts ----\n# ---- %s ----\n' "$(cmark $plat)" > "$GPM/control.txt"
  printf '# NX Redux: TrimUI firmware\nexport DEVICE_CAPABILITIES="x"\n' > "$GPM/device_info.txt"
  mkdir -p "$G/sd/.userdata/$plat"; echo 'pcm.nx_game {}' > "$G/sd/.userdata/$plat/.asoundrc"
  [ "$(guard_run $plat)" = 0 ] && pass "guard $plat: all patched -> tool not run" || fail "guard $plat: ran with everything patched"
  cmp -s "$G/sd/.userdata/$plat/.asoundrc" "$G/sd/.userdata/shared/PORTS-portmaster/.asoundrc" \
    && pass "ports_launch $plat: audiomon's .asoundrc copied into the port HOME" || fail "ports_launch $plat: .asoundrc not copied"
  grep -q "can't stat\|No such file" "$G/logs/PORTS.txt" && fail "ports_launch $plat: errors in the log: $(grep "can't stat\|No such file" "$G/logs/PORTS.txt" | head -2)" \
    || pass "ports_launch $plat: clean log up to the guard"
  printf 'controlfolder=/roms/ports/PortMaster\n' > "$GPM/control.txt"
  [ "$(guard_run $plat)" = 1 ] && pass "guard $plat: stock control.txt -> --patch-only" || fail "guard $plat: stock control.txt not repaired"
  if [ "$plat" = tg5040 ]; then
    printf '# ---- NX Redux: exFAT/FAT32 compat for port scripts ----\n' > "$GPM/control.txt"
    [ "$(guard_run $plat)" = 1 ] && pass "guard $plat: control.txt from before the PowerVR block -> --patch-only" || fail "guard $plat: pre-PowerVR control.txt not refreshed"
  fi
  printf '# ---- NX Redux: exFAT/FAT32 compat for port scripts ----\n# ---- %s ----\n' "$(cmark $plat)" > "$GPM/control.txt"
  printf 'export DEVICE_CAPABILITIES="x"\n' > "$GPM/device_info.txt"
  [ "$(guard_run $plat)" = 1 ] && pass "guard $plat: stock device_info.txt -> --patch-only" || fail "guard $plat: stock device_info.txt not repaired"
  printf '# NX Redux: TrimUI firmware\nexport DEVICE_CAPABILITIES="x"\n' > "$GPM/device_info.txt"
  printf 'CUR_TTY="/dev/fd/1"\n' > "$GPM/mod_TrimUI.txt"
  [ "$(guard_run $plat)" = 1 ] && pass "guard $plat: stock mod_TrimUI.txt CUR_TTY -> --patch-only" || fail "guard $plat: stock mod_TrimUI.txt CUR_TTY not repaired"
  rm -f "$GPM/mod_TrimUI.txt"
  printf 'GLIBC=2.33\n' > "$GPM/device_info.txt"
  [ "$(guard_run $plat)" = 0 ] && pass "guard $plat: device_info.txt without the probe anchor left alone" || fail "guard $plat: ran on an unpatchable device_info.txt"
  printf 'controlfolder=/roms/ports/PortMaster\n' > "$GPM/control.txt"
  printf '#!/bin/sh\necho "$*" >> "%s"\n' "$G/tool.calls" > "$G/sd/Tools/PortMaster.pak/launch.sh"
  [ "$(guard_run $plat)" = 0 ] && pass "guard $plat: tool without --patch-only not run" || fail "guard $plat: old tool would open the GUI"
done

nx_edit_fn() { awk '/^nx_edit\(\) \{/,/^}$/' "$1"; }
copy_lib_fn() { awk '/^copy_lib\(\) \{/,/^}$/' "$1"; }

# ---- 9b. nx_edit / copy_lib: a full card never costs a file ----------------
# A full card is played by a cp that writes part of the file, saying so or not.
NE="$TMP/edit"; mkdir -p "$NE/bin" "$NE/card"
cat > "$NE/bin/cp" <<'STUB'
#!/bin/sh
for a in "$@"; do last="$a"; done
printf 'cut' > "$last"
exit "$CP_RC"
STUB
chmod +x "$NE/bin/cp"
for plat in tg5040 tg5050; do
  C="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak"
  FN="$(nx_edit_fn "$C/launch.sh")"
  same=1
  for f in ports_launch.sh port_fixes/moonlight_new.sh port_fixes/tboirebirth.sh; do
    [ -n "$FN" ] && [ "$(nx_edit_fn "$C/$f")" = "$FN" ] || same=0
  done
  [ "$same" = 1 ] && [ "$(nx_edit_fn "$L40")" = "$FN" ] && pass "nx_edit $plat: same helper in every file" || fail "nx_edit $plat: copies differ"
  grep -n '^[^#]*\(sed -i\|>"\$1.nxtmp"\)' "$C"/launch.sh "$C"/ports_launch.sh "$C"/port_fixes/*.sh && fail "in-place edit $plat: a direct edit is left" || pass "in-place edit $plat: all through nx_edit"
  F="$NE/card/A Port.sh"
  edit() { bash -c "$FN"$'\n''nx_edit "$@"' _ "$F" "$@" >/dev/null; }
  printf 'old line\nkeep\n' > "$F"; ino="$(ls -i "$F")"
  edit sed 's|absent|x|' && [ "$(ls -i "$F")" = "$ino" ] && pass "nx_edit $plat: nothing to change, nothing written" || fail "nx_edit $plat: rewrote an unchanged file"
  for rc in 0 1; do
    CP_RC=$rc PATH="$NE/bin:$PATH" edit sed 's|old|new|' && fail "nx_edit $plat: a short copy (cp exit $rc) reported as done"
    [ "$(cat "$F")" = "$(printf 'old line\nkeep')" ] && [ "$(ls -A "$NE/card")" = "A Port.sh" ] \
      && pass "nx_edit $plat: short copy (cp exit $rc) keeps the file, leaves nothing" || fail "nx_edit $plat: short copy (cp exit $rc) damaged the card"
  done
  edit false; [ "$(cat "$F")" = "$(printf 'old line\nkeep')" ] && pass "nx_edit $plat: an edit with no output keeps the file" || fail "nx_edit $plat: emptied the file"
  edit sed 's|old|new|' && [ "$(cat "$F")" = "$(printf 'new line\nkeep')" ] && [ "$(ls -A "$NE/card")" = "A Port.sh" ] \
    && pass "nx_edit $plat: edit lands" || fail "nx_edit $plat: edit lost"
  rm -f "$F"
  # copy_lib: a cut-short copy is made again; a failed one keeps the old file
  [ "$plat" = tg5040 ] && LF="$C/launch.sh" || LF="$C/ports_launch.sh"
  CL="$(copy_lib_fn "$LF")"
  [ -n "$CL" ] && [ "$CL" = "$(copy_lib_fn "$C/launch.sh")" ] || fail "copy_lib $plat: missing or copies differ"
  clib() { bash -c "$CL"$'\n''copy_lib "$@"' _ "$@"; }
  echo library > "$NE/lib.so.8"; : > "$NE/card/lib.so.7"
  CP_RC=1 PATH="$NE/bin:$PATH" clib "$NE/lib.so.8" "$NE/card/lib.so.7"
  [ "$(ls -A "$NE/card")" = lib.so.7 ] && [ ! -s "$NE/card/lib.so.7" ] || fail "copy_lib $plat: failed copy left something"
  clib "$NE/lib.so.8" "$NE/card/lib.so.7"; cmp -s "$NE/lib.so.8" "$NE/card/lib.so.7" && pass "copy_lib $plat: cut-short copy made again" || fail "copy_lib $plat: cut-short copy kept"
  clib "$NE/none.so" "$NE/card/none.so.1"; [ ! -e "$NE/card/none.so.1" ] && pass "copy_lib $plat: no source, no copy" || fail "copy_lib $plat: made a copy of nothing"
  rm -f "$NE/card/lib.so.7"
done
# control.txt goes the same way: any direct write to it shows as a changed file.
for L in "$L40" "$L50"; do
  plat="${L#"$ROOT/skeleton/SYSTEM/"}"; plat="${plat%%/*}"
  seed_runtime; echo stock > "$PM/control.txt"
  LAUNCHER="$L" CP_RC=1 PATH="$NE/bin:$PATH" run_launcher --patch-only >/dev/null 2>&1
  [ "$(cat "$PM/control.txt")" = stock ] && [ ! -e "$PM/.nxtmp_control.txt" ] \
    && pass "control.txt $plat: kept on a full card" || fail "control.txt $plat: lost on a full card"
done
# pugwash without the anchor line (newer releases) is not even edited
PG="$TMP/pug"; mkdir -p "$PG"
PGF="$(awk '/^patch_pugwash_scale\(\) \{/,/^}$/' "$L40")"
pug() { PATH="$BIN:$PATH" DEVICE=brick PM_DIR="$PG" bash -c "$(nx_edit_fn "$L40")"$'\n'"$PGF"$'\n''patch_pugwash_scale' >/dev/null; }
echo 'import app' > "$PG/pugwash"
[ -z "$(DEVICE=brick PM_DIR="$PG" bash -c "$PGF"$'\n''nx_edit() { echo called; }; patch_pugwash_scale')" ] && pass "pugwash: no anchor, no edit" || fail "pugwash: edited without the anchor"
printf '        renderer = sdl2.ext.Renderer(self.window, flags=sdl2.SDL_RENDERER_ACCELERATED)\nx\n' > "$PG/pugwash"
pug; pug
[ "$(sed -n 2p "$PG/pugwash")" = '        renderer.logical_size = (800, 600)  # NX Redux: UI scale' ] && [ "$(wc -l < "$PG/pugwash" | tr -d ' ')" = 3 ] \
  && pass "pugwash: older release scaled, once" || fail "pugwash: scale patch wrong"

# ---- 9c. ports_launch.sh: a script in a subfolder finds the Ports folder's .ports
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  WALK="$(awk '/^PORTS_DIR=/,/^done$/' "$P")"
  W="$TMP/walk-$plat"; PR="$W/Roms/Ports (PORTS)"
  mkdir -p "$PR/.ports/game" "$PR/RPG/Old/.ports" "$W/Roms/Empty (PORTS)/Sub" "$W/Roms/.ports/stray" "$W/Elsewhere/.ports/x"
  walk() { SDCARD_PATH="$W" ROM_DIR="$1" bash -c "$WALK"$'\n''echo "$PORTS_DIR"'; }
  [ "$(walk "$PR")" = "$PR/.ports" ] && [ "$(walk "$PR/RPG")" = "$PR/.ports" ] && pass "ports dir $plat: top folder and subfolder" || fail "ports dir $plat: subfolder gives '$(walk "$PR/RPG")'"
  [ "$(walk "$PR/RPG/Old")" = "$PR/.ports" ] && pass "ports dir $plat: an empty .ports in the subfolder is passed over" || fail "ports dir $plat: stopped at an empty .ports"
  [ "$(walk "$W/Roms/Empty (PORTS)/Sub")" = "$W/Roms/Empty (PORTS)/Sub/.ports" ] && pass "ports dir $plat: nothing found, not past Roms" || fail "ports dir $plat: walked to '$(walk "$W/Roms/Empty (PORTS)/Sub")'"
  [ "$(walk "$W/Elsewhere/a")" = "$W/Elsewhere/a/.ports" ] && [ "$(walk Rel/a)" = Rel/a/.ports ] && pass "ports dir $plat: outside Roms the script's own folder" || fail "ports dir $plat: walked outside Roms"
done

# ---- 10. ports_launch.sh: /roms/ports/<dir> rewrite and ALSA config ------
# main() needs root (mounts, sysfs), so the rewrite runs as extracted: the
# same sed expressions on a third-party wrapper's lines.
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  printf '#!/bin/bash\ncontrolfolder="/roms/ports/PortMaster"\n[ -f "/roms/ports/castle/run.sh" ] && RUN="/roms/ports/castle/run.sh"\n' > "$TMP/wrap.sh"
  PATH="$BIN:$PATH" EMU_DIR=/E TEMP_DATA_DIR=/T ROM_PATH="$TMP/wrap.sh" \
    bash -c "$(nx_edit_fn "$P")"$'\n'"$(grep -A4 '^    nx_edit "$ROM_PATH" sed' "$P")"
  grep -q '^controlfolder="/E"$' "$TMP/wrap.sh" && grep -q '"/T/ports/castle/run.sh" ] && RUN="/T/ports/castle/run.sh"$' "$TMP/wrap.sh" \
    && pass "ports_launch $plat: /roms/ports/<dir> -> the .ports bind mount, PortMaster path first" || fail "ports_launch $plat: rewrite wrong: $(tr '\n' ' ' < "$TMP/wrap.sh")"
  # Audio routing: bound over /etc/asound.conf only once cleanup is trapped, and unbound by cleanup.
  awk '/trap "cleanup"/ { t = NR } /^    bind_audio_routing$/ { b = NR } END { exit !(t && b > t) }' "$P" \
    && grep -q 'cat "$NX_ASOUND_DEST" "$HOME/.asoundrc" > "$NX_ASOUND"' "$P" \
    && awk '/^cleanup\(\)/,/^}/' "$P" | grep -q 'umount "$NX_ASOUND_DEST"' \
    && pass "ports_launch $plat: .asoundrc bound over /etc/asound.conf for the session, unbound by cleanup" \
    || fail "ports_launch $plat: audio routing bind missing or not cleaned up"
  grep -q '^export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT' "$P" \
    && fail "ports_launch $plat: ICU disabled for every port (PortMaster ships ICU in lib/)" || pass "ports_launch $plat: .NET ports keep PortMaster's ICU"
done

# ---- 10b. cuphead.sh / mina.sh: a failed mv keeps the bound audio config ----
for plat in tg5040 tg5050; do
  for fix in cuphead mina; do
    A="$TMP/audio-$plat-$fix"; mkdir -p "$A/pcm0p/sub0"
    echo closed > "$A/pcm0p/sub0/status"; echo base > "$A/dest"
    printf 'GAMEDIR="/x/ports/cuphead"\n# MinaTheHollower\n' > "$A/rom.sh"
    FN="$(sed "s|/proc/asound/audiocodec|$A|g" "$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes/$fix.sh")"
    audio_run() { # $1 = mv's result; prints the mount calls made
      HOME="$A" ROM_PATH="$A/rom.sh" NX_ASOUND="$A/conf" NX_ASOUND_DEST="$A/dest" bash -c \
        "$FN"$'\n'"mv() { [ $1 = 0 ] && command mv \"\$@\"; }; umount() { printf 'umount '; }; mount() { printf 'mount '; }; ${fix}_pre"
    }
    [ -z "$(audio_run 1)" ] && [ -z "$(ls "$A" | grep '^conf')" ] \
      && pass "$fix $plat: a failed mv leaves the bound config alone" || fail "$fix $plat: unbound the config, or left its copy, after a failed mv"
    [ "$(audio_run 0)" = "umount mount " ] && grep -q 'period_size 512' "$A/conf" \
      && pass "$fix $plat: 512-frame config bound" || fail "$fix $plat: 512-frame config not bound"
  done
done

# ---- 11. port_fixes/nextos_sor4.sh pre hook: only NextOS Streets of Rage 4 --
# loses ICU, and gets the firmware SDL2 in its host_pkg/libs where the firmware
# keeps it out of /usr/lib. The fix runs sourced, firmware dirs pointed at fixtures.
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  FIX="$(dirname "$P")/port_fixes/nextos_sor4.sh"
  grep -q '^    run_port_fixes pre$' "$P" && pass "ports_launch $plat: main() runs the port fixes' pre hooks" || fail "ports_launch $plat: run_port_fixes pre not called"
  S="$TMP/sor4-$plat"; mkdir -p "$S/trimui" "$S/usrlib" "$S/ports/sor4/host_pkg/libs" "$S/ports/other"
  FN="$(sed -e "s|/usr/trimui/lib|$S/trimui|g" -e "s|/usr/lib|$S/usrlib|g" "$FIX")"
  compat_run() { # $1 = rom script; prints the ICU env the port would get
    PORTS_DIR="$S/ports" ROM_PATH="$1" bash -c "$FN"$'\n''nextos_sor4_pre; echo "icu=${DOTNET_SYSTEM_GLOBALIZATION_INVARIANT:-}"'
  }
  : > "$S/ports/sor4/host_pkg/sor4host"; echo v1 > "$S/trimui/libSDL2-2.0.so.0"
  printf '"$PKG/sor4host" --starter &\n' > "$S/sor4.sh"; printf 'exec ./game\n' > "$S/other.sh"
  [ "$(compat_run "$S/other.sh")" = "icu=" ] && [ ! -e "$S/ports/sor4/host_pkg/libs/libSDL2-2.0.so.0" ] \
    && pass "sor4 compat $plat: other ports untouched" || fail "sor4 compat $plat: touched another port"
  [ "$(compat_run "$S/sor4.sh")" = "icu=1" ] && pass "sor4 compat $plat: SoR4 runs .NET without ICU" || fail "sor4 compat $plat: ICU not disabled for SoR4"
  cmp -s "$S/trimui/libSDL2-2.0.so.0" "$S/ports/sor4/host_pkg/libs/libSDL2-2.0.so.0" \
    && pass "sor4 compat $plat: firmware SDL2 copied into host_pkg/libs" || fail "sor4 compat $plat: SDL2 not copied"
  echo v2 > "$S/trimui/libSDL2-2.0.so.0"; compat_run "$S/sor4.sh" >/dev/null
  grep -qx v2 "$S/ports/sor4/host_pkg/libs/libSDL2-2.0.so.0" && pass "sor4 compat $plat: SDL2 copy refreshed" || fail "sor4 compat $plat: stale SDL2 copy kept"
  rm -f "$S/ports/sor4/host_pkg/libs/libSDL2-2.0.so.0"; echo sys > "$S/usrlib/libSDL2-2.0.so.0"; compat_run "$S/sor4.sh" >/dev/null
  [ ! -e "$S/ports/sor4/host_pkg/libs/libSDL2-2.0.so.0" ] && pass "sor4 compat $plat: no copy when /usr/lib has SDL2" || fail "sor4 compat $plat: copied although /usr/lib has SDL2"
done

# ---- 11b. nextos_sor4_retry: the converter's reason-5 rejects copied --------
# unchanged from the APK into the resumable stage, marked baked, port re-run once.
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  grep -q '^    \[ ! -f /tmp/poweroff \] && run_port_fixes retry && bash "$ROM_PATH"$' "$P" && pass "ports_launch $plat: port re-run when a retry hook fixed it" || fail "ports_launch $plat: no retry hook re-run"
  R="$TMP/retry-$plat"; G4="$R/ports/sor4"; mkdir -p "$G4/.setup.stage/gameassets/shader" "$R/apk/assets/shader" "$R/apk/assets/gui/fonts"
  echo glow > "$R/apk/assets/shader/glow.xnb"; echo font > "$R/apk/assets/gui/fonts/font_50x50.xnb"
  (cd "$R/apk" && zip -qr "$G4/Streets-of-Rage-4.apk" assets)
  : > "$G4/.setup.stage/.setup_recipe"; echo done.wem > "$G4/.setup.stage/.bake_progress"
  printf '%s\n' '[texconv] ERR gui/fonts/font_50x50.xnb: texture conversion failed (reason 5)' \
    '[texconv] ERR shader/glow.xnb: texture conversion failed (reason 5)' \
    '[texconv] ERR shader/glow.xnb: texture conversion failed (reason 5)' > "$G4/setup.log"
  FN="$(cat "$(dirname "$P")/port_fixes/nextos_sor4.sh")"
  retry_run() { PORTS_DIR="$R/ports" NX_SOR4="$1" bash -c "$FN"$'\n''nextos_sor4_retry' >/dev/null; }
  retry_run 0 && fail "bake retry $plat: ran for another port" || pass "bake retry $plat: only for SoR4"
  [ ! -e "$G4/.setup.stage/gameassets/shader/glow.xnb" ] && pass "bake retry $plat: nothing copied for another port" || fail "bake retry $plat: copied for another port"
  retry_run 1 && pass "bake retry $plat: asks for a re-run" || fail "bake retry $plat: no re-run"
  grep -qx glow "$G4/.setup.stage/gameassets/shader/glow.xnb" && grep -qx font "$G4/.setup.stage/gameassets/gui/fonts/font_50x50.xnb" \
    && pass "bake retry $plat: rejected assets copied unchanged from the APK" || fail "bake retry $plat: assets not copied"
  [ "$(cat "$G4/.setup.stage/.bake_progress")" = "$(printf 'done.wem\ngui/fonts/font_50x50.xnb\nshader/glow.xnb')" ] \
    && pass "bake retry $plat: each marked baked once" || fail "bake retry $plat: resume list wrong: $(tr '\n' ' ' < "$G4/.setup.stage/.bake_progress")"
  : > "$G4/.setup.stage/.assets_done"
  retry_run 1 && fail "bake retry $plat: re-ran after the bake checkpoint" || pass "bake retry $plat: no re-run once assets are done"
  rm -f "$G4/.setup.stage/.assets_done"; printf '%s\n' '[texconv] ERR shader/missing.xnb: texture conversion failed (reason 5)' > "$G4/setup.log"
  retry_run 1 && fail "bake retry $plat: re-ran without the asset in the APK" || pass "bake retry $plat: no re-run when an asset is not in the APK"
  printf '%s\n' '[texconv] ERR ../escape.xnb: texture conversion failed (reason 5)' > "$G4/setup.log"
  retry_run 1 && fail "bake retry $plat: accepted a path outside the stage" || pass "bake retry $plat: rejects paths outside the stage"
done

# ---- 11c. run_port_fixes: sources each port_fixes/*.sh, runs its hooks ------
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  cmp -s "$(dirname "$P")/port_fixes/nextos_sor4.sh" "$ROOT/skeleton/SYSTEM/tg5040/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes/nextos_sor4.sh" \
    && pass "port_fixes $plat: same SoR4 fix on both platforms" || fail "port_fixes $plat: SoR4 fix differs between platforms"
  H="$TMP/hooks-$plat"; mkdir -p "$H/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes"
  HD="$H/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes"
  printf 'a_pre() { echo a-pre; A=1; }\na_retry() { echo a-retry; return 1; }\n' > "$HD/a.sh"
  printf 'b_pre() { echo b-pre; }\nb_retry() { echo b-retry; return 0; }\n' > "$HD/b.sh"
  printf 'c_pre() { echo c-pre; }\n' > "$HD/c.sh"
  RPF="$(awk '/^PORT_FIXES_DIR=/,/^}$/' "$P")"
  OUT="$(SYSTEM_PATH="$H" bash -c "$RPF"$'\n''run_port_fixes pre; echo "A=$A"; run_port_fixes retry && echo rerun')"
  [ "$OUT" = "$(printf 'a-pre\nb-pre\nc-pre\nA=1\na-retry\nb-retry\nrerun')" ] \
    && pass "run_port_fixes $plat: pre hooks run in the launcher's shell, any retry hook asks for a re-run" || fail "run_port_fixes $plat: wrong hook run: $(printf '%s' "$OUT" | tr '\n' ' ')"
  rm -f "$HD/b.sh"
  OUT="$(SYSTEM_PATH="$H" bash -c "$RPF"$'\n''run_port_fixes pre >/dev/null; run_port_fixes retry >/dev/null && echo rerun || echo none')"
  [ "$OUT" = none ] && pass "run_port_fixes $plat: no re-run when no retry hook fixed anything" || fail "run_port_fixes $plat: re-ran with nothing fixed"
  OUT="$(SYSTEM_PATH="$TMP/nowhere" bash -c "$RPF"$'\n''run_port_fixes pre; run_port_fixes retry && echo rerun || echo none')"
  [ "$OUT" = none ] && pass "run_port_fixes $plat: no port_fixes dir is a no-op" || fail "run_port_fixes $plat: failed without a port_fixes dir"
done

# ---- 11d. port_fixes/moonlight_new.sh: its launcher keeps our library path --
for plat in tg5040 tg5050; do
  FIX="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes/moonlight_new.sh"
  MP="$TMP/moonlight-$plat"; mkdir -p "$MP/moonlightnew/gui"
  LUA='    local fullCommand = string.format("LD_LIBRARY_PATH=%s/moonlight/libs:/usr/lib/compat %s/moonlight/%s %s > %s 2>&1 &", currentDir, currentDir, command, keydirOption, outputFileName)'
  printf '%s\n' "$LUA" > "$MP/moonlightnew/gui/main.lua"
  PATH="$BIN:$PATH" PORTS_DIR="$MP" bash -c ". '$FIX'; moonlight_new_pre; moonlight_new_pre"
  grep -qF 'LD_LIBRARY_PATH=%s/moonlight/libs:/usr/lib/compat:$LD_LIBRARY_PATH %s/moonlight/%s' "$MP/moonlightnew/gui/main.lua" \
    && [ "$(grep -o 'LD_LIBRARY_PATH' "$MP/moonlightnew/gui/main.lua" | wc -l | tr -d ' ')" = 2 ] \
    && pass "moonlight_new $plat: launcher keeps the inherited library path, patched once" || fail "moonlight_new $plat: main.lua is '$(cat "$MP/moonlightnew/gui/main.lua")'"
  rm -rf "$MP/moonlightnew"
  PORTS_DIR="$MP" bash -c ". '$FIX'; moonlight_new_pre" && pass "moonlight_new $plat: other ports untouched" || fail "moonlight_new $plat: failed without the port"
done
cmp -s "$ROOT"/skeleton/SYSTEM/tg5040/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes/moonlight_new.sh "$ROOT"/skeleton/SYSTEM/tg5050/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes/moonlight_new.sh \
  && pass "port_fixes: same Moonlight fix on both platforms" || fail "port_fixes: Moonlight fix differs between platforms"

# ---- 12. PowerVR SDL-context switches also exported by tg5040 ports_launch ---
P40="$ROOT/skeleton/SYSTEM/tg5040/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
L40C="$(awk '/^export HC_PURE_SDL_CONTEXTS/,/SC_PURE_SDL_CONTEXTS=1$/' "$L40")"
[ -n "$L40C" ] && [ "$(awk '/^export HC_PURE_SDL_CONTEXTS/,/SC_PURE_SDL_CONTEXTS=1$/' "$P40")" = "$L40C" ] \
  && pass "ports_launch tg5040: exports the same PURE_SDL_CONTEXTS switches as control.txt" || fail "ports_launch tg5040: PURE_SDL_CONTEXTS switches missing or differ from control.txt"
grep -q 'PURE_SDL_CONTEXTS' "$ROOT/skeleton/SYSTEM/tg5050/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh" \
  && fail "tg5050 ports_launch exports PowerVR-only switches" || pass "tg5050 ports_launch leaves the PowerVR switches out"

# ---- 13. udevadm shim: a bare trigger must not reach the SD card ------------
# The CrossMix preview westonwrap.sh's bare `udevadm trigger` sends the card a change event, which
# the stock mdev.conf treats as a removal.
mkdir -p "$TMP/udev/bin"
printf '#!/bin/sh\necho "REAL: $*"\n' > "$TMP/udev/bin/udevadm"; chmod +x "$TMP/udev/bin/udevadm"
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  grep -q '^    add_udevadm_shim$' "$P" && pass "ports_launch $plat: main installs the udevadm shim" || fail "ports_launch $plat: main does not call add_udevadm_shim"
  SHIMF="$(sed -n '/^NX_PORT_SHIMS=/,/^}/p' "$P")"
  OUT="$(PATH="$TMP/udev/bin:$PATH" bash -c "$SHIMF"$'\n'"NX_PORT_SHIMS=$TMP/udev/shims.$plat; add_udevadm_shim
    udevadm trigger; udevadm trigger --action=change; udevadm trigger -s block; udevadm control --reload")"
  [ "$OUT" = "$(printf 'REAL: trigger --action=add --subsystem-match=input\nREAL: trigger --action=add --subsystem-match=input --action=change\nREAL: trigger -s block\nREAL: control --reload')" ] \
    && pass "udevadm shim $plat: unfiltered trigger narrowed to input, filtered calls and other commands pass through" \
    || fail "udevadm shim $plat: wrong rewrite: $(printf '%s' "$OUT" | tr '\n' ' ')"
done

# ---- 14. device_info.txt reports the glibc runtime's version -----------------
# PortMaster hides ports whose min_glibc is above CFW_GLIBC; with the runtime on
# the card the probe reports 2.36. Run with the card path pointed at a fixture.
GD="$TMP/glibc-di"; mkdir -p "$GD/rt"
for plat in tg5040 tg5050; do
  L="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/launch.sh"
  awk '/^nx_edit\(\) \{/,/^}$/; /^patch_device_info_glibc\(\) \{/,/^}$/' "$L" | sed 's#\[ -d /usr/trimui \] || return 0#:#' > "$GD/fn.sh"
  awk '/^apply_patches\(\) \{/,/^}$/' "$L" | grep -q '^    patch_device_info_glibc "\$DI"$' \
    && pass "glibc di $plat: applied with the other patches" || fail "glibc di $plat: apply_patches does not call it"
  printf '%s\n' 'export CFW_GLIBC="233"' 'export DEVICE_KERNEL_VERSION="$(uname -r)"' 'echo "$CFW_GLIBC"' > "$GD/device_info.txt"
  echo cached > "$GD/device_info_trimui_trimui_brick.env"
  (cd "$GD" && . ./fn.sh && patch_device_info_glibc "$GD/device_info.txt" && patch_device_info_glibc "$GD/device_info.txt")
  [ "$(grep -c 'NX Redux: glibc runtime' "$GD/device_info.txt")" = 1 ] && pass "glibc di $plat: applied once" || fail "glibc di $plat: not applied once"
  [ ! -e "$GD/device_info_trimui_trimui_brick.env" ] && pass "glibc di $plat: probe cache dropped" || fail "glibc di $plat: stale probe cache kept"
  sed -i.bak "s#/mnt/SDCARD/.system/shared/glibc#$GD/rt#" "$GD/device_info.txt"
  [ "$(bash "$GD/device_info.txt")" = 233 ] && pass "glibc di $plat: firmware version without the runtime" || fail "glibc di $plat: reported a runtime that is missing"
  : > "$GD/rt/ld.so.1"
  [ "$(bash "$GD/device_info.txt")" = 236 ] && pass "glibc di $plat: 2.36 with the runtime" || fail "glibc di $plat: runtime version not reported"
  rm -f "$GD/rt/ld.so.1"
  printf 'export CFW_GLIBC="233"\n' > "$GD/plain.txt"; cp "$GD/plain.txt" "$GD/plain.orig"
  (cd "$GD" && . ./fn.sh && patch_device_info_glibc "$GD/plain.txt")
  cmp -s "$GD/plain.txt" "$GD/plain.orig" && pass "glibc di $plat: probe without the anchor left alone" || fail "glibc di $plat: changed a probe without the anchor"
done

# ---- 15. ports_launch.sh: ports needing glibc 2.34+ get the glibc runtime ---
# nx_glibc_runtime finds the launched script's port.json and runs nxglibc.elf
# on its folder when min_glibc is above the firmware's 2.33. The stub logs its
# argument and, like the tool, prints the executables on the runtime: a
# folder's game.aarch64 (none when the folder holds a no-exe file).
GR="$TMP/glibc-rt"; mkdir -p "$GR/bin" "$GR/shared/glibc" "$GR/ports"
cat > "$GR/bin/nxglibc.elf" <<STUB
#!/bin/sh
echo "\$1" >> "$GR/calls"
if [ -d "\$1" ]; then [ -e "\$1/no-exe" ] || echo "\$1/game.aarch64"; else echo "\$1"; fi
STUB
chmod +x "$GR/bin/nxglibc.elf"
mkport() { # dir, script, min_glibc (empty: none)
  mkdir -p "$GR/ports/$1"
  { printf '{\n    "items": [\n        "%s",\n        "%s"\n    ],\n    "attr": {\n' "$2" "$1"
    [ -n "$3" ] && printf '        "min_glibc": "%s",\n' "$3"
    printf '        "title": "x"\n    }\n}\n'; } > "$GR/ports/$1/port.json"
}
mkport ltris "LTris.sh" 2.34; mkport fnaf "Five Nights.sh" 2.35; mkport old "Old.sh" 2.31
mkport fw "Fw.sh" 2.33; mkport none "None.sh" ""; mkport next "Next.sh" 3.0
for plat in tg5040 tg5050; do
  P="$ROOT/skeleton/SYSTEM/$plat/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
  grep -q '^    nx_glibc_runtime$' "$P" && pass "glibc rt $plat: main() runs it" || fail "glibc rt $plat: nx_glibc_runtime not called"
  FN="$(awk '/^NX_GLIBC_LINK=/ { on = 1 } on { print } on && /^}$/ && ++n == 2 { exit }' "$P" | sed "s#^NX_GLIBC_LINK=.*#NX_GLIBC_LINK=$GR/link#")"
  glibc_run() { # $1 = launched script name; prints the folders nxglibc.elf was run on
    rm -f "$GR/calls"
    PATH="$GR/bin:$PATH" PORTS_DIR="$GR/ports" SHARED_SYSTEM_PATH="$GR/shared" ROM_NAME="$1" \
      bash -c "$FN"$'\n''nx_glibc_runtime' >/dev/null
    [ -f "$GR/calls" ] && sed "s#^$GR/ports/##" "$GR/calls"
  }
  : > "$GR/shared/glibc/ld.so.1"; rm -rf "$GR/link"; mkdir "$GR/link"; rm -f "$GR"/ports/*/.nx_glibc "$GR"/ports/*/no-exe
  [ "$(glibc_run LTris.sh)" = ltris ] && pass "glibc rt $plat: 2.34 port patched" || fail "glibc rt $plat: 2.34 port not patched"
  [ "$(readlink "$GR/link")" = "$GR/shared/glibc" ] && pass "glibc rt $plat: loader link points at the runtime, over a stray folder" || fail "glibc rt $plat: link is '$(readlink "$GR/link")'"
  [ "$(glibc_run LTris.sh)" = ltris/game.aarch64 ] && pass "glibc rt $plat: later launches re-check only the listed executables" || fail "glibc rt $plat: second launch ran '$(glibc_run LTris.sh)'"
  echo ' ' >> "$GR/ports/ltris/port.json"
  [ "$(glibc_run LTris.sh)" = ltris ] && pass "glibc rt $plat: changed port.json scans the port again" || fail "glibc rt $plat: no new scan after an update"
  : > "$GR/ports/ltris/no-exe"; echo ' ' >> "$GR/ports/ltris/port.json"; glibc_run LTris.sh >/dev/null
  [ "$(glibc_run LTris.sh)" = ltris ] && pass "glibc rt $plat: a scan that found nothing is not kept" || fail "glibc rt $plat: empty scan kept"
  rm -f "$GR/ports/ltris/no-exe"
  [ "$(glibc_run "Five Nights.sh")" = fnaf ] && pass "glibc rt $plat: 2.35 port, name with a space" || fail "glibc rt $plat: 2.35 port not patched"
  [ "$(glibc_run Next.sh)" = next ] && pass "glibc rt $plat: 3.0 port patched" || fail "glibc rt $plat: 3.0 port not patched"
  [ -z "$(glibc_run Old.sh)$(glibc_run Fw.sh)$(glibc_run None.sh)" ] \
    && pass "glibc rt $plat: ports for 2.33 or older (or no min_glibc) untouched" || fail "glibc rt $plat: patched a port the firmware runs"
  [ -z "$(glibc_run Missing.sh)" ] && pass "glibc rt $plat: script without a port.json untouched" || fail "glibc rt $plat: patched without a port.json"
  rm -f "$GR/shared/glibc/ld.so.1"
  [ -z "$(glibc_run LTris.sh)" ] && pass "glibc rt $plat: nothing patched without the runtime" || fail "glibc rt $plat: patched without the runtime"
done
glibc_fns() { awk '/^NX_GLIBC_LINK=/ { on = 1 } on { print } on && /^}$/ && ++n == 2 { exit }' "$1"; }
[ "$(glibc_fns "$P40")" = "$(glibc_fns "$ROOT/skeleton/SYSTEM/tg5050/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh")" ] \
  && pass "glibc rt: same code on both platforms" || fail "glibc rt: tg5040/tg5050 differ"

pkill -f "$BIN/show2.elf" >/dev/null 2>&1
[ "$FAILS" = 0 ] && say "test-portmaster-launch: OK" || say "test-portmaster-launch: $FAILS FAILURE(S)"
[ "$FAILS" = 0 ]
