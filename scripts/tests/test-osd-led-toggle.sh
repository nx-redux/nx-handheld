#!/usr/bin/env bash
# Host test for the OSD LED widget's set.sh against fake LED nodes: "off" stops
# the running effects, "on" brings back each zone's saved look.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
is() { if [ "$2" = "$3" ]; then echo "PASS: $1"; else echo "FAIL: $1: got '$2', want '$3'"; FAILS=$((FAILS+1)); fi; }

device() { # name, panel width, settings file, brightness nodes, zones
  F="$TMP/$1"; LED="$F/sys/class/led_anim"; SETTINGS="$F/card/.userdata/shared/$3"
  mkdir -p "$F/tmp" "$LED" "$F/sys/class/graphics/fb0" "$(dirname "$SETTINGS")"
  echo "$2,1536" > "$F/sys/class/graphics/fb0/virtual_size"
  for node in $4; do echo 80 > "$LED/$node"; done
  for zone in $5; do echo 2 > "$LED/effect_$zone"; echo 123456 > "$LED/effect_rgb_hex_$zone"; done
}
press() {
  sed "s|/tmp/|$F/tmp/|g; s|/mnt/SDCARD|$F/card|g; s|/sys/|$F/sys/|g" \
    "$ROOT/skeleton/SYSTEM/osd/common/widgets/toggle_led/set.sh" > "$F/set.sh"
  sh "$F/set.sh" toggle
}
look() { local z; for z; do echo "$(cat "$LED/effect_$z")/$(cat "$LED/effect_rgb_hex_$z")"; done | tr '\n' ' '; }
zone() { printf '[%s]\neffect=%s\ncolor1=0x%s\ncolor2=0x000000\nspeed=1000\nbrightness=%s\ntrigger=1\nfilename=%s\ninbrightness=5\n\n' "$@"; }

device smartpro 1280 ledsettings.txt "max_scale max_scale_lr" "l r m lr"
{ zone "Joystick L" 2 FF0000 40 l; zone "Joystick R" 5 00FF00 40 r; zone Logo 4 0000FF 40 m; } > "$SETTINGS"
press
is "smartpro: off stops the effects, keeps the colours" "$(look l r m)" "0/123456 0/123456 0/123456 "
is "smartpro: off clears the brightness" "$(cat "$LED/max_scale" "$LED/max_scale_lr" | tr '\n' ' ')" "0 0 "
press
is "smartpro: on brings back each zone's look" "$(look l r m)" "2/FF0000 5/00FF00 4/0000FF "
is "smartpro: on sets the saved brightness" "$(cat "$LED/max_scale" "$LED/max_scale_lr" | tr '\n' ' ')" "40 40 "
is "smartpro: a node that is no zone here is left alone" "$(look lr)" "2/123456 "

device brick 1024 ledsettings_brick.txt "max_scale max_scale_lr max_scale_f1f2" "f1 f2 m lr"
{ zone "FN 1 key" 2 FF0000 10 f1; zone "FN 2 key" 4 00FF00 10 f2; zone Topbar 4 0000FF 0 m; zone "L/R triggers" 5 FFFF00 30 lr; } > "$SETTINGS"
press
is "brick: off stops the effects" "$(look f1 f2 m lr)" "0/123456 0/123456 0/123456 0/123456 "
press
is "brick: on brings back each zone's look" "$(look f1 f2 m lr)" "2/FF0000 4/00FF00 0/0000FF 5/FFFF00 "
is "brick: each zone's own brightness" "$(cat "$LED/max_scale" "$LED/max_scale_lr" "$LED/max_scale_f1f2" | tr '\n' ' ')" "0 30 10 "

[ "$FAILS" -eq 0 ]
