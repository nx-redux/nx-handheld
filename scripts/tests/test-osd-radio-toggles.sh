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
for cmd in ip pgrep; do
  printf '#!/bin/sh\nexit 1\n' > "$TMP/bin/$cmd"
done
printf '#!/bin/sh\n[ -z "${RADIO_UP:-}" ] || echo hci0\n' > "$TMP/bin/hcitool"
printf '#!/bin/sh\n[ -n "${ATTACHED:-}" ]\n' > "$TMP/bin/hciconfig"
printf '#!/bin/sh\necho "bluetoothctl $*" >> "$CARD/calls"\n' > "$TMP/bin/bluetoothctl"
printf '#!/bin/sh\nexit 0\n' > "$TMP/bin/sync"
# a flushed write records what the staged file holds, while the old file is still in place
cat > "$TMP/bin/dd" <<'SHIM'
#!/bin/sh
for arg; do case "$arg" in of=*) out="${arg#of=}" ;; esac; done
cat > "$out"
case " $* " in *" conv=fsync "*) cp "$out" "$CARD/flushed" ;; esac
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
  mkdir -p "$CARD/.userdata/shared" "$CARD/.system/etc/bluetooth"
  printf '#!/bin/sh\necho "bt_init $1" >> "$CARD/calls"\n' > "$CARD/.system/etc/bluetooth/bt_init.sh"
  chmod +x "$CARD/.system/etc/bluetooth/bt_init.sh"
  echo "123.45 99.00" > "$CARD/uptime"
  printf 'font=1\nwifi=0\nbluetooth=0\n' > "$SETTINGS"
  "$REAL_SED" "s|/mnt/SDCARD|$CARD|g; s|/tmp/trimui_osd|$CARD/trimui_osd|g; s|/proc/uptime|$CARD/uptime|g" \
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

for widget in common/widgets/toggle_bt device/smartpros/widgets/toggle_bt; do
  press "$widget"
  check "$widget: the wanted state is left for the refresh" [ "$(cat "$CARD/trimui_osd/toggle_bt/switching" 2>/dev/null)" = "1 138" ]
done

# A second tap before the radio has caught up with the first. The state is what
# the first tap wanted; the radio still says the opposite.
second() { # widget, first tap's state, uptime
  press "$1"
  for _ in $(seq 50); do [ -s "$CARD/calls" ] && break; sleep 0.1; done
  rm -f "$CARD/calls"; echo "$2 138" > "$CARD/trimui_osd/toggle_bt/switching"
  echo "$2" > "$CARD/trimui_osd/toggle_bt/status"
  "$REAL_SED" "s/^bluetooth=.*/bluetooth=$2/" "$SETTINGS" > "$CARD/s"; mv "$CARD/s" "$SETTINGS"
  echo "$3.00 9.00" > "$CARD/uptime"
  RADIO_UP=; [ "$2" = 1 ] || RADIO_UP=1
  RADIO_UP=$RADIO_UP PATH="$TMP/bin:$PATH" sh "$CARD/set.sh" toggle < /dev/null
  sleep 0.3
  got="$(cat "$CARD/calls" 2>/dev/null) $(grep bluetooth "$SETTINGS") tile=$(cat "$CARD/trimui_osd/toggle_bt/status")"
}
B=common/widgets/toggle_bt; P=device/smartpros/widgets/toggle_bt
second $B 1 137; check "tg5040: off while still switching on" [ "$got" = "bt_init stop bluetooth=0 tile=0" ]
second $B 0 137; check "tg5040: on while still switching off" [ "$got" = "bt_init start bluetooth=1 tile=1" ]
second $B 1 138; check "tg5040: after the limit the radio decides" [ "$got" = "bt_init start bluetooth=1 tile=1" ]
second $P 1 137; check "smartpros: a tap while switching on does nothing" [ "$got" = " bluetooth=1 tile=1" ]
second $P 0 137; check "smartpros: a tap while switching off does nothing" [ "$got" = " bluetooth=0 tile=0" ]
second $P 1 138; check "smartpros: after the limit a tap counts again" [ "$got" = "bt_init start bluetooth=1 tile=1" ]

# an adapter attached but down, and bluetoothd dead: "power on" would reach nobody
ATTACHED=1 press device/smartpros/widgets/toggle_bt
for _ in $(seq 50); do [ -s "$CARD/calls" ] && break; sleep 0.1; done
check "smartpros: on starts a missing bluetoothd" [ "$(cat "$CARD/calls" 2>/dev/null)" = "bt_init start" ]

[ "$FAILS" -eq 0 ]
