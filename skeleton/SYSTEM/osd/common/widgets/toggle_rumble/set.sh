#!/bin/sh
# Master motor switch. The state lives in libmsettings shared memory (persisted
# to msettings.bin) via osdctl, so every app's vibration thread and the
# shutdown tap read the same flag.
export LD_LIBRARY_PATH="/mnt/SDCARD/.system/lib:/usr/trimui/lib:$LD_LIBRARY_PATH"
OSDCTL="/mnt/SDCARD/.system/bin/osdctl"
# The rumble motor hangs off a different GPIO per platform (gpio227 on tg5040).
# tg5050 has no rumble GPIO, so device/smartpros/ ships its own copy of this
# widget that buzzes through the PWM motor level instead.
RUMBLE_GPIO="/sys/class/gpio/gpio227/value"
MOTOR_VOLTAGE="/sys/class/motor/voltage"

mkdir -p /tmp/trimui_osd/toggle_rumble/

value=$($OSDCTL get rumble)
# Unreadable state: change nothing rather than guess
case "$value" in 0 | 1) ;; *) exit 0 ;; esac

if [ $# -eq 0 ] ; then
    echo $value > /tmp/trimui_osd/toggle_rumble/status
elif [ "$value" -eq 1 ] ; then
    $OSDCTL set rumble 0
    echo 0 > /tmp/trimui_osd/toggle_rumble/status
else
    $OSDCTL set rumble 1
    # brief buzz so the user feels the motor come back. The motor may have been
    # off since boot, so no app has set this model's drive voltage yet: Brick
    # Pro 1.7 V (its cap in platform.h), Brick 3.3 V, Smart Pro 1.5 V.
    if [ -e /sys/class/led_anim/max_scale_rear ]; then
        echo 1700000 > $MOTOR_VOLTAGE 2>/dev/null
    elif [ "$(cut -d, -f1 /sys/class/graphics/fb0/virtual_size 2>/dev/null)" = "1024" ]; then
        echo 3300000 > $MOTOR_VOLTAGE 2>/dev/null
    else
        echo 1500000 > $MOTOR_VOLTAGE 2>/dev/null
    fi
    echo 1 > $RUMBLE_GPIO 2>/dev/null
    sleep 0.1
    echo 0 > $RUMBLE_GPIO 2>/dev/null
    echo 1 > /tmp/trimui_osd/toggle_rumble/status
fi
