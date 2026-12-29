#!/usr/bin/env bash
# Host test for the OSD Screenshot and Record widgets' set.sh: a pid file left by a
# killed daemon must not make the tile stop the program that has the number now.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"; kill $victims 2>/dev/null' EXIT
FAILS=0; victims=""
check() { local what="$1"; shift; if "$@"; then echo "PASS: $what"; else echo "FAIL: $what"; FAILS=$((FAILS+1)); fi; }

mkdir "$TMP/bin"
printf '#!/bin/sh\nexec sleep 0.1\n' > "$TMP/bin/usleep"; chmod +x "$TMP/bin/usleep"

while read -r widget program comm; do
  F="$TMP/$widget"; mkdir -p "$F/tmp/trimui_osd" "$F/card/.system/bin" "$F/proc"
  printf '#!/bin/sh\ntouch "%s/started"\n' "$F" > "$F/card/.system/bin/$program.elf"
  chmod +x "$F/card/.system/bin/$program.elf"
  sed "s|/tmp/|$F/tmp/|g; s|/mnt/SDCARD|$F/card|g; s|/proc/|$F/proc/|g; s|/sys/|$F/sys/|g" \
    "$ROOT/skeleton/SYSTEM/osd/common/widgets/$widget/set.sh" > "$F/set.sh"
  press() { PATH="$TMP/bin:$PATH" sh "$F/set.sh" toggle > /dev/null 2>&1; }
  begin() { # the name of the process the pid file points to
    sleep 60 < /dev/null > /dev/null 2>&1 & pid=$!; victims="$victims $pid"
    mkdir -p "$F/proc/$pid"; echo "$1" > "$F/proc/$pid/comm"; echo "$pid" > "$F/tmp/$program.pid"
  }
  gone() { for _ in $(seq 20); do kill -0 "$pid" 2>/dev/null || return 0; sleep 0.1; done; return 1; }
  started() { for _ in $(seq 20); do [ -f "$F/started" ] && return 0; sleep 0.1; done; return 1; }

  begin minarch.elf; press
  check "$widget: another program with that pid is left alone" kill -0 "$pid"
  check "$widget: and the daemon is started" started
  check "$widget: the pid file is not touched" [ -f "$F/tmp/$program.pid" ]
  begin "$comm"; press
  check "$widget: the daemon itself is stopped" gone
  check "$widget: status off" [ "$(cat "$F/tmp/trimui_osd/$widget/status")" = 0 ]
done <<'LIST'
toggle_screenshot screenshot screenshot.elf
toggle_screenrecord screenrecorder screenrecorder.
LIST

[ "$FAILS" -eq 0 ]
