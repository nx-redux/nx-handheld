#!/bin/sh
# Every model has several brightness nodes: Smart Pro/S and Brick have
# max_scale/_lr/_f1f2, Brick Pro adds _rear. "Off" clears them all; "on" gives
# each zone its own saved look, with one brightness for all outside the Bricks.
# A node the device doesn't have is skipped, so one script serves all four devices.
LED_MAIN="/sys/class/led_anim/max_scale"
LED_LR="/sys/class/led_anim/max_scale_lr"
LED_F1F2="/sys/class/led_anim/max_scale_f1f2"
LED_REAR="/sys/class/led_anim/max_scale_rear"
# Pick THIS model's settings file, don't probe for whichever exists. All three
# live in .userdata/shared, which is shared across platforms — sync.c excludes
# all three precisely because they coexist — so a card that has been in a Brick
# still carries ledsettings_brick.txt on a Smart Pro. Probing in a fixed order
# would then read the wrong model's brightness, permanently: Settings writes
# ledsettings.txt on both Smart Pro and Smart Pro S, and it would stay shadowed.
# Brick Pro is the only model with a _rear zone; Brick is the only other model
# at 1024 px wide; everything else uses the plain file.
if [ -e "$LED_REAR" ]; then
    LED_SETTINGS="/mnt/SDCARD/.userdata/shared/ledsettings_brickpro.txt"
    LED_PER_ZONE=1
    LED_ZONES="f1 f2 m lr rear"
elif [ "$(cut -d, -f1 /sys/class/graphics/fb0/virtual_size 2>/dev/null)" = "1024" ]; then
    LED_SETTINGS="/mnt/SDCARD/.userdata/shared/ledsettings_brick.txt"
    LED_PER_ZONE=1
    LED_ZONES="f1 f2 m lr rear"
else
    LED_SETTINGS="/mnt/SDCARD/.userdata/shared/ledsettings.txt"
    LED_PER_ZONE=0
    LED_ZONES="l r m"
fi

# Read configured brightness from this model's ledsettings (first zone's value)
get_configured_brightness() {
    if [ -f "$LED_SETTINGS" ]; then
        val=$(grep -m1 "^brightness=" "$LED_SETTINGS" | cut -d= -f2)
        [ -n "$val" ] && [ "$val" -gt 0 ] 2>/dev/null && echo "$val" && return
    fi
    echo "50"
}

# The Bricks have one node per zone, and max_scale is the top bar alone.
# Keep in step with toggle_screenshot/update.sh.
led_is_on() {
    nodes=$LED_MAIN
    if [ "$LED_PER_ZONE" = 1 ]; then
        [ -e /tmp/leds_disabled ] && return 1
        nodes="$LED_MAIN $LED_LR $LED_F1F2 $LED_REAR"
    fi
    for node in $nodes; do
        value=$(cat $node 2>/dev/null)
        [ "$value" != "0" ] && [ -n "$value" ] && return 0
    done
    return 1
}

set_all_leds() {
    for node in $LED_MAIN $LED_LR $LED_F1F2 $LED_REAR; do
        [ -e "$node" ] && echo "$1" > "$node"
    done
}

LED_ANIM="/sys/class/led_anim"

# Brightness 0 does not stop a running effect: the zone keeps showing its
# colour. An NX app stops the effects itself when the flag appears; with none
# running (a port, DraStic) the tile has to.
stop_led_effects() {
    for zone in $LED_ZONES; do
        [ -e "$LED_ANIM/effect_$zone" ] && echo 0 > "$LED_ANIM/effect_$zone"
    done
}

# With nothing usable in the settings file: every zone at one brightness.
# "Off" stopped the effects, so start the apps' default one again (static), and
# give a colour where no file ever set one ($2).
light_all_leds() {
    set_all_leds "$1"
    for zone in $LED_ZONES; do
        [ -n "$2" ] && [ -e "$LED_ANIM/effect_rgb_hex_$zone" ] && echo "$2" > "$LED_ANIM/effect_rgb_hex_$zone"
        [ -e "$LED_ANIM/effect_$zone" ] && echo 4 > "$LED_ANIM/effect_$zone"
    done
}

# One zone of the settings file to its nodes, in the order the apps write them:
# brightness, colour, effect (none at brightness 0). f1 and f2 share a
# brightness node. Outside the Bricks all zones do, and Settings keeps their
# values the same.
apply_zone() {
    case "$zone" in
        m) node=$LED_MAIN ;;
        f1 | f2) node=$LED_F1F2 ;;
        lr) node=$LED_LR ;;
        rear) node=$LED_REAR ;;
        l | r) node= ;;
        *) return ;;
    esac
    if [ "$LED_PER_ZONE" = 1 ]; then
        [ -e "$node" ] && echo "$brightness" > "$node"
    else
        set_all_leds "$brightness"
    fi
    # older builds saved effects the driver rejects; the apps read them as static
    [ "$effect" -gt 7 ] 2>/dev/null && effect=4
    [ "$brightness" = 0 ] && effect=0 || lit=1
    [ -e "$LED_ANIM/effect_rgb_hex_$zone" ] && echo "$color" > "$LED_ANIM/effect_rgb_hex_$zone"
    [ -e "$LED_ANIM/effect_$zone" ] && echo "$effect" > "$LED_ANIM/effect_$zone"
}

# Each zone's own brightness, colour and effect, as Settings saved them. The
# zone is named by filename=, the last of these keys in its section.
set_configured_leds() {
    if ! grep -q "^filename=" "$LED_SETTINGS" 2>/dev/null; then
        light_all_leds "$(get_configured_brightness)" FFFFFF
        return
    fi
    zone=""
    lit=0
    cr=$(printf '\r')
    while IFS= read -r line; do
        line=${line%"$cr"}
        case "$line" in
            \[*\])
                apply_zone
                zone=""
                brightness=0
                effect=0
                color=FFFFFF
                ;;
            filename=*) zone=${line#filename=} ;;
            brightness=*) brightness=${line#brightness=} ;;
            effect=*) effect=${line#effect=} ;;
            color1=0x*) color=${line#color1=0x} ;;
        esac
    done < "$LED_SETTINGS"
    apply_zone
    # every zone is set to 0: light them all, in the zones' own colours
    [ "$lit" = 1 ] || light_all_leds 50
}

mkdir -p /tmp/trimui_osd/toggle_led/

if [ $# -eq 0 ] ; then
    if led_is_on; then
        echo 1 > /tmp/trimui_osd/toggle_led/status
    else
        echo 0 > /tmp/trimui_osd/toggle_led/status
    fi
else
    if led_is_on; then
        # Currently on, turn off. The flag file tells the apps' LED profile
        # engine (LEDS_setProfile, see defines.h LEDS_DISABLED_PATH) to stay
        # off — otherwise the next app launch or charging/sleep profile
        # change would reapply ledsettings and relight the LEDs.
        touch /tmp/leds_disabled
        set_all_leds 0
        stop_led_effects
        echo 0 > /tmp/trimui_osd/toggle_led/status
    else
        # Currently off, turn on at configured brightness
        rm -f /tmp/leds_disabled
        set_configured_leds
        echo 1 > /tmp/trimui_osd/toggle_led/status
    fi
fi
