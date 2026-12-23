#!/usr/bin/env bash
# Host test for the OSD Motor widget's set.sh (both copies) against a fake osdctl.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; FAILS=$((FAILS+1)); }

# get prints $TMP/state and fails when it's missing; set is recorded
cat > "$TMP/osdctl" <<SHIM
#!/bin/sh
[ "\$1" = get ] && { cat "$TMP/state" 2>/dev/null; exit; }
echo "\$3" >> "$TMP/sets"
SHIM
chmod +x "$TMP/osdctl"

for copy in common device/smartpros; do
  sed -e "s|^OSDCTL=.*|OSDCTL=$TMP/osdctl|" -e "s|/tmp/trimui_osd|$TMP/osd|g" \
    -e "s|^RUMBLE_\\(GPIO\\|LEVEL\\)=.*|RUMBLE_\\1=$TMP/motor|" \
    "$ROOT/skeleton/SYSTEM/osd/$copy/widgets/toggle_rumble/set.sh" > "$TMP/set.sh"
  STATUS="$TMP/osd/toggle_rumble/status"
  toggle() { # $1 = stored state, empty for unreadable; prints "<value set> <status>"
    rm -f "$TMP/state" "$TMP/sets"; mkdir -p "$(dirname "$STATUS")"; echo old > "$STATUS"
    [ -n "$1" ] && echo "$1" > "$TMP/state"
    sh "$TMP/set.sh" 1 2>/dev/null
    echo "$(cat "$TMP/sets" 2>/dev/null) $(cat "$STATUS")"
  }
  [ "$(toggle 1)" = "0 0" ] && pass "$copy: on turns off" || fail "$copy: on did not turn off"
  [ "$(toggle 0)" = "1 1" ] && pass "$copy: off turns on" || fail "$copy: off did not turn on"
  [ "$(toggle "")" = " old" ] && pass "$copy: unreadable state changes nothing" || fail "$copy: changed the motor switch without knowing its state"
done
[ "$FAILS" -eq 0 ]
