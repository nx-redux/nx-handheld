#!/usr/bin/env bash
# Host test for the one script that refreshes every OSD tile
# (skeleton/SYSTEM/osd/common/widgets/toggle_screenshot/update.sh) against a fake
# /sys, /proc and /tmp: the values, what is run for them, and that each tile's own
# set.sh, asked without an argument, says the same.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OSD="$ROOT/skeleton/SYSTEM/osd"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
is() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: got '$2', want '$3'"; FAILS=$((FAILS+1)); fi; }

mkdir "$TMP/bin"
printf '#!/bin/sh\necho ip >> "$F/calls"\ncat "$F/ip"\n' > "$TMP/bin/ip"
printf '#!/bin/sh\necho hcitool >> "$F/calls"\ncat "$F/hci"\n' > "$TMP/bin/hcitool"
# "tiles" prints the whole line, the single gets their field of it
cat > "$TMP/bin/osdctl" <<'SHIM'
#!/bin/sh
echo osdctl >> "$F/calls"
read -r brightness mute rumble fan < "$F/shm"
case "$2" in
tiles) echo "$brightness $mute $rumble${fan:+ $fan}" ;;
brightness) echo "$brightness" ;; mute) echo "$mute" ;; rumble) echo "$rumble" ;; fanspeed) echo "$fan" ;;
esac
SHIM
# busy while $F/bt_busy is there
printf '#!/bin/sh\n[ ! -e "$F/bt_busy" ]\n' > "$TMP/bin/flock"
chmod +x "$TMP/bin/"*
# everything else the refresh may start; a cat or awk in it is "not found"
mkdir "$TMP/only"
ln -s "$TMP/bin/ip" "$TMP/bin/hcitool" "$TMP/bin/flock" "$(command -v mkdir)" "$(command -v rm)" "$TMP/only/"
for f in ip hcitool osdctl; do sed -i.bak "s|cat |$(command -v cat) |" "$TMP/bin/$f"; done

fake() { # script: with the paths of the fake device; /tmp first, $F may be under it
  sed "s|/tmp/|$F/tmp/|g; s|/mnt/SDCARD/.system/bin/osdctl|$TMP/bin/osdctl|g; s|/sys/|$F/sys/|g; s|/proc/|$F/proc/|g" "$1" > "$F/script.sh"
}
refresh() { : > "$F/calls"; fake "$OSD/common/widgets/toggle_screenshot/update.sh"; PATH="$TMP/only" "$SH" "$F/script.sh" 2> "$F/err"; }
SH="$(command -v sh)"
tile() { cat "$F/tmp/trimui_osd/$1" 2>/dev/null; }

device() { # name, panel width: everything off
  export F="$TMP/$1"
  mkdir -p "$F/tmp" "$F/proc" "$F/sys/class/led_anim" "$F/sys/class/graphics/fb0" "$F/sys/devices/system/cpu/cpu0/cpufreq"
  echo "$2,1536" > "$F/sys/class/graphics/fb0/virtual_size"
  echo 0 > "$F/sys/class/led_anim/max_scale"; echo 0 > "$F/sys/class/led_anim/max_scale_lr"
  echo 1416000 > "$F/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"
  printf 'MemTotal:  1000000 kB\nMemFree: 5 kB\nMemAvailable: 600000 kB\nBuffers: 7 kB\n' > "$F/proc/meminfo"
  echo "100.50 1.00" > "$F/proc/uptime"
  echo "2: wlan0: <BROADCAST,MULTICAST> mtu 1500 state DOWN" > "$F/ip"
  echo "Devices:" > "$F/hci"
  echo "7 0 1${3:+ $3}" > "$F/shm"
}
running() { mkdir -p "$F/proc/$2"; echo "$2" > "$F/tmp/$1.pid"; echo "$3" > "$F/proc/$2/comm"; }

device brick 1024
refresh
is "no errors" "$(cat "$F/err")" ""
is "what is run" "$(tr '\n' ' ' < "$F/calls")" "osdctl ip hcitool "
for t in screenshot screenrecord mute wifi bt led; do is "off: $t" "$(tile toggle_$t/status)" 0; done
is "rumble" "$(tile toggle_rumble/status)" 1
is "brightness" "$(tile slider_backlight/status)" 7/10
is "cpu clock" "$(tile toggle_cpu/curfreq)" 1416
is "memory" "$(tile toggle_dmem/status)" 390M
is "no fan tile without a fan" "$(ls "$F/tmp/trimui_osd" | grep fan)" ""

running screenshot 4001 screenshot.elf; running screenrecorder 4002 screenrecorder.
echo 60 > "$F/sys/class/led_anim/max_scale_lr"
echo "2: wlan0: <BROADCAST,MULTICAST,UP,LOWER_UP> mtu 1500 state UP" > "$F/ip"
printf 'Devices:\n\thci0\t11:22:33:44:55:66\n' > "$F/hci"
echo "3 1 0" > "$F/shm"
refresh
for t in screenshot screenrecord mute wifi bt led; do is "on: $t" "$(tile toggle_$t/status)" 1; done
is "rumble off" "$(tile toggle_rumble/status)" 0

running screenshot 4001 minarch.elf; running screenrecorder 4002 nextui.elf
touch "$F/tmp/leds_disabled"
echo "<unknown>" > "$F/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"
refresh
is "screenshot: the pid is another program's" "$(tile toggle_screenshot/status)" 0
is "recorder: the pid is another program's" "$(tile toggle_screenrecord/status)" 0
is "leds: switched off by the tile" "$(tile toggle_led/status)" 0
is "an unreadable clock doesn't end the round" "$(tile toggle_dmem/status)" 390M

: > "$F/shm"
refresh
is "no shared memory: mute" "$(tile toggle_mute/status)" 0
is "no shared memory: rumble" "$(tile toggle_rumble/status)" 1

# Bluetooth between a tap and the radio
bt() { # uptime, adapter up (1) or not
  echo "$1.10 5.00" > "$F/proc/uptime"
  if [ "$2" = 1 ]; then echo "	hci0	11:22" > "$F/hci"; else echo Devices: > "$F/hci"; fi
  refresh; tile toggle_bt/status
}
SW="$F/tmp/trimui_osd/toggle_bt/switching"
echo "1 215" > "$SW"
is "switching on: shows on" "$(bt 214 0)" 1
is "radio up: on" "$(bt 214 1)" 1
is "then the radio alone counts" "$(bt 214 0)" 0
echo "1 215" > "$SW"
is "a start that failed ends as off" "$(bt 215 0)" 0
echo "0 215" > "$SW"
is "switching off: shows off" "$(bt 202 1)" 0
is "a stop that failed ends as on" "$(bt 215 1)" 1
# on, then off before the radio is up: the start still runs, the stop waits
echo "0 215" > "$SW"; : > "$F/tmp/nx_bt_init.lock"; touch "$F/bt_busy"
is "reversed: off while the start runs" "$(bt 203 0)" 0
is "reversed: off while the radio is up for a moment" "$(bt 209 1)" 0
rm "$F/bt_busy"
is "reversed: off at the end" "$(bt 212 0)" 0
is "reversed: then the radio alone counts" "$(bt 212 1)" 1

# every tile's own query
agree() { # widget dir, status file
  local want; want="$(tile "$2")"; rm -f "$F/tmp/trimui_osd/$2"
  fake "$OSD/$1/set.sh"; PATH="$TMP/bin:$PATH" sh "$F/script.sh" 2>/dev/null
  is "$(basename "$F"): $1 says the same" "$(tile "$2")" "$want"
}
device smartpros 1280 0
running screenshot 4001 screenshot.elf
echo 50 > "$F/sys/class/led_anim/max_scale"
echo "	hci0	11:22" > "$F/hci"
for speed in -3 -2 -1 0 1 17 18 33 34 50 51 67 68 83 84 100; do
  echo "10 1 0 $speed" > "$F/shm"
  refresh; agree device/smartpros/widgets/stepper_fan_level stepper_fanlevel/status
done
refresh
for t in screenshot screenrecord mute wifi led; do agree common/widgets/toggle_$t toggle_$t/status; done
for t in bt rumble; do agree device/smartpros/widgets/toggle_$t toggle_$t/status; done
agree common/widgets/slider_backlight slider_backlight/status

# the daemon runs this script and no other, before it reads any status file
is "one update script" "$(grep -l '"update":"[^"]' "$OSD"/*/widgets/*/config.json "$OSD"/*/*/widgets/*/config.json)" \
  "$OSD/common/widgets/toggle_screenshot/config.json"
for layout in "$OSD"/device/*/osdlayout.json; do
  first="$(grep '"package"' "$layout" | grep -v 'app.musicplayer' | head -1)"
  is "first in $(basename "$(dirname "$layout")")'s layout" "$(echo "$first" | grep -o 'toggle.screenshot')" toggle.screenshot
done

[ "$FAILS" -eq 0 ]
