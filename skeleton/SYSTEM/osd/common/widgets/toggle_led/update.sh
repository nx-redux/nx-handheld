#!/bin/sh
LED_DIR="/sys/class/led_anim"
LED_NODES="$LED_DIR/max_scale"
mkdir -p /tmp/trimui_osd/toggle_led/

# The Bricks have one node per zone, and max_scale is the top bar alone. Keep
# the model test and the "on" test in step with set.sh.
if [ -e "$LED_DIR/max_scale_rear" ] ||
    [ "$(cut -d, -f1 /sys/class/graphics/fb0/virtual_size 2>/dev/null)" = "1024" ]; then
    LED_NODES="$LED_NODES $LED_DIR/max_scale_lr $LED_DIR/max_scale_f1f2 $LED_DIR/max_scale_rear"
    [ -e /tmp/leds_disabled ] && LED_NODES=""
fi

status=0
for node in $LED_NODES; do
    value=$(cat $node 2>/dev/null)
    [ "$value" != "0" ] && [ -n "$value" ] && status=1
done
echo $status > /tmp/trimui_osd/toggle_led/status
