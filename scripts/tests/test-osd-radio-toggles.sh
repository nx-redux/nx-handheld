#!/usr/bin/env bash
# Host test for the OSD Wi-Fi and Bluetooth tiles' set.sh: the settings file is
# replaced only by a complete, flushed new one.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
check() { local what="$1"; shift; if "$@"; then echo "PASS: $what"; else echo "FAIL: $what"; FAILS=$((FAILS+1)); fi; }

mkdir "$TMP/bin"
# both radios read as off, so a press turns them on
for cmd in ip hcitool hciconfig bluetoothctl pgrep; do
  printf '#!/bin/sh\nexit 1\n' > "$TMP/bin/$cmd"
done
# a flush records what the staged file holds, while the old file is still in place
cat > "$TMP/bin/sync" <<'SHIM'
#!/bin/sh
S="$CARD/.userdata/shared/minuisettings.txt"
[ -f "$S.osd" ] && cp "$S.osd" "$CARD/flushed"
exit 0
SHIM
# with FULL_CARD, sed behaves as the device's does on a full card: no output, exit 0,
# and -i leaves the file empty
REAL_SED="$(command -v sed)"
cat > "$TMP/bin/sed" <<SHIM
#!/bin/sh
[ -n "\${FULL_CARD:-}" ] || exec "$REAL_SED" "\$@"
[ "\$1" = -i ] && : > "\$3"
exit 0
SHIM
chmod +x "$TMP/bin/"*

N=0
press() { # widget
  N=$((N+1)); export CARD="$TMP/card$N"
  SETTINGS="$CARD/.userdata/shared/minuisettings.txt"
  mkdir -p "$CARD/.userdata/shared"
  printf 'font=1\nwifi=0\nbluetooth=0\n' > "$SETTINGS"
  "$REAL_SED" "s|/mnt/SDCARD|$CARD|g; s|/tmp/trimui_osd|$CARD/trimui_osd|g" \
    "$ROOT/skeleton/SYSTEM/osd/$1/set.sh" > "$CARD/set.sh"
  PATH="$TMP/bin:$PATH" sh "$CARD/set.sh" 1 < /dev/null
}

while read -r widget key; do
  press "$widget"
  written() { grep -qx "$key=1" "$SETTINGS" && grep -qx 'font=1' "$SETTINGS" && [ ! -e "$SETTINGS.osd" ]; }
  check "$widget: new state written, other settings kept" written
  staged() { grep -qx "$key=1" "$CARD/flushed" 2>/dev/null && grep -qx 'font=1' "$CARD/flushed"; }
  check "$widget: the new file is flushed before it replaces the old one" staged

  FULL_CARD=1 press "$widget"
  untouched() { [ "$(cat "$SETTINGS")" = "$(printf 'font=1\nwifi=0\nbluetooth=0')" ] && [ ! -e "$SETTINGS.osd" ]; }
  check "$widget: a full card keeps the settings file" untouched
done <<'LIST'
common/widgets/toggle_wifi wifi
common/widgets/toggle_bt bluetooth
device/smartpros/widgets/toggle_bt bluetooth
LIST

[ "$FAILS" -eq 0 ]
