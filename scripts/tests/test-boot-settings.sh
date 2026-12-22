#!/usr/bin/env bash
# Host test for nx_read_boot_settings (MinUI.pak/launch.sh): the values boot takes from minuisettings.txt.
set -euo pipefail
cd "$(dirname "$0")/../.."
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
F="$TMP/minuisettings.txt"

for plat in tg5040 tg5050; do
	sed -n '/^nx_read_boot_settings() {/,/^}/p' "skeleton/SYSTEM/$plat/paks/MinUI.pak/launch.sh" > "$TMP/$plat.sh"
	echo 'nx_read_boot_settings; echo "$wifion $bluetoothon $sshonboot $buttonlayout"' >> "$TMP/$plat.sh"
done
cmp "$TMP/tg5040.sh" "$TMP/tg5050.sh"

# expect <label> <want: wifi bluetooth sshOnBoot buttonlayout>, on the current settings file
expect() {
	got="$(SHARED_USERDATA_PATH="$TMP" sh "$TMP/tg5040.sh" 2>&1)"
	[ "$got" = "$2" ] || { echo "FAIL: $1: got '$got', want '$2'" >&2; exit 1; }
}

expect "no file" "0 0 0 0"
: > "$F"
expect "empty file" "0 0 0 0"
printf 'wifi=1\nwifiDiagnostics=0\nbluetooth=1\nbtMaxRate=48000\nsshOnBoot=1\nbuttonlayout=1\n' > "$F"
expect "all on" "1 1 1 1"
printf 'wifi=0\nwifiDiagnostics=1\nbluetooth=0\nbtMaxRate=48000\nsshOnBoot=0\nbuttonlayout=0\n' > "$F"
expect "all off" "0 0 0 0"
printf 'wifi=\nbluetooth=\nsshOnBoot=\nbuttonlayout=\n' > "$F"
expect "empty values" "0 0 0 0"
printf 'wifi=1\r\nbluetooth=1\r\nsshOnBoot=1\r\nbuttonlayout=1\r\n' > "$F"
expect "CRLF" "1 1 1 1"
printf 'xwifi=1\nbuttonlayout=0\nwifi=1' > "$F"
expect "last line without a newline" "1 0 0 0"
printf 'wifi=1\nwifi=0\nbluetooth=0\nbluetooth=1\nsshOnBoot=0\nsshOnBoot=1\nbuttonlayout=0\nbuttonlayout=1\n' > "$F"
expect "repeated keys" "1 0 1 1"
echo "boot settings: OK"
