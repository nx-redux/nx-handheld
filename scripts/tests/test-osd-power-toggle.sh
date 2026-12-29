#!/usr/bin/env bash
# Host test for the OSD Power widget's set.sh against fake system commands.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; FAILS=$((FAILS+1)); }

# every fake records its call in the current case's directory
mkdir "$TMP/bin"
for cmd in sleep poweroff musicplayerctl.elf; do
  printf '#!/bin/sh\necho "%s $*" >> "$CASE/calls"\n' "$cmd" > "$TMP/bin/$cmd"
done
cat > "$TMP/bin/poweroff_next" <<'SHIM'
#!/bin/sh
echo "poweroff_next" >> "$CASE/calls"
[ ! -f "$CASE/next_fails" ]
SHIM
# fails when any name isn't running, like busybox's
cat > "$TMP/bin/killall" <<'SHIM'
#!/bin/sh
[ -f "$CASE/tmp/poweroff" ] && [ ! -f "$CASE/tmp/nextui_exec" ] && echo "killall $*" >> "$CASE/calls"
rc=0
for name; do [ "$name" = "$(cat "$CASE/running")" ] || rc=1; done
exit $rc
SHIM
# in a case with a "hold" file, sleep lasts until "release" appears (5 s at most)
cat >> "$TMP/bin/sleep" <<'SHIM'
i=0
while [ -f "$CASE/hold" ] && [ ! -f "$CASE/release" ] && [ $i -lt 50 ]; do
  /bin/sleep 0.1; i=$((i+1))
done
SHIM
cat > "$TMP/show_info_msg.sh" <<'SHIM'
#!/bin/sh
echo "$1" > "$CASE/toast"
SHIM
chmod +x "$TMP/bin/"* "$TMP/show_info_msg.sh"

N=0
begin() { # $1 = the app that is running; each case gets its own /tmp
  N=$((N+1)); export CASE="$TMP/case$N"
  mkdir -p "$CASE/tmp"; touch "$CASE/tmp/nextui_exec" "$CASE/calls"
  echo "$1" > "$CASE/running"
  sed "s|/tmp/|$CASE/tmp/|g; s|/usr/trimui/osd/|$TMP/|g" "$ROOT/skeleton/SYSTEM/osd/common/widgets/toggle_power/set.sh" > "$CASE/set.sh"
}
# the command substitution also waits for the script's background part
press() { local out; out="$(PATH="$TMP/bin:$PATH" sh "$CASE/set.sh" "$@" 2>&1)"; }
called() { grep -qx "$1" "$CASE/calls"; }
not_called() { ! called "$1"; }
flagged() { [ -f "$CASE/tmp/poweroff" ] && [ -f "$CASE/tmp/hide_osdd" ] && [ ! -f "$CASE/tmp/nextui_exec" ]; }
untouched() { [ ! -f "$CASE/tmp/poweroff" ] && [ ! -f "$CASE/tmp/hide_osdd" ] && [ -f "$CASE/tmp/nextui_exec" ] && [ ! -s "$CASE/calls" ]; }
# the toast scripts put the text unquoted through echo -e into JSON
refused() {
  [ ! -f "$CASE/tmp/poweroff" ] && [ -f "$CASE/tmp/nextui_exec" ] && [ ! -s "$CASE/calls" ] &&
    [ -f "$CASE/tmp/hide_osdd" ] && [ -s "$CASE/toast" ] && ! grep -q '[*"\\]' "$CASE/toast"
}
check() { local what="$1"; shift; if "$@"; then pass "$what"; else fail "$what"; fi; }

begin minarch.elf
press
check "no argument writes the status" [ "$(cat "$CASE/tmp/trimui_osd/toggle_power/status" 2>/dev/null)" = 0 ]
check "no argument does nothing else" untouched

for app in nextui.elf minarch.elf; do
  begin $app
  press 1
  check "$app: shutdown flagged" flagged
  check "$app: stopped, after the flags" called "killall $app"
  check "$app: gets time to save" called "sleep 10"
  check "$app: powers off through poweroff_next" called "poweroff_next"
done
check "poweroff_next works: no raw poweroff" not_called "poweroff "
check "the music owner is stopped" called "musicplayerctl.elf shutdown"

# output to a file: a command substitution would wait for the background part
begin minarch.elf; touch "$CASE/hold"
PATH="$TMP/bin:$PATH" sh "$CASE/set.sh" 1 > "$CASE/out" 2>&1
check "returns to the OSD before the wait is over" not_called "poweroff_next"
touch "$CASE/release"
for _ in $(seq 50); do called "poweroff_next" && break; sleep 0.1; done
check "the background part then powers off" called "poweroff_next"

begin settings.elf
press 1
check "another app: no wait" called "sleep 0"
check "another app: powers off through poweroff_next" called "poweroff_next"

begin settings.elf; touch "$CASE/next_fails"
press 1
check "poweroff_next fails: raw poweroff" called "poweroff "

marker="$(sed -n 's|^#define POWEROFF_BLOCKED_PATH "/tmp/\([^"]*\)".*|\1|p' "$ROOT/workspace/all/common/defines.h")"
begin sync.elf; echo $$ > "$CASE/tmp/$marker"
press 1
check "blocked by a live process: refused, with a message" refused

sh -c 'exit 0' & dead=$!; wait $dead
begin sync.elf; echo $dead > "$CASE/tmp/$marker"
press 1
check "blocked by a dead process: proceeds" called "poweroff_next"

begin sync.elf; : > "$CASE/tmp/$marker"
press 1
check "empty block marker: proceeds" called "poweroff_next"

for text in 0 -1; do
  begin sync.elf; echo $text > "$CASE/tmp/$marker"
  press 1
  check "block marker holding $text: proceeds" called "poweroff_next"
done

[ "$FAILS" -eq 0 ]
