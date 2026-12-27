#!/bin/sh

cd $(dirname "$0")

# Big core offline: this app runs on the little cores. MinUI.pak/launch.sh
# hands every pak over with cpu4 online (emulators need it); a 408 MHz big
# core adds nothing here, an offline one is power-gated. Little cores capped below.
echo 0 > /sys/devices/system/cpu/cpu4/online 2>/dev/null
echo 1032000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq 2>/dev/null

HOME="$SDCARD_PATH"
CFG="tg5050.cfg"
# Settings > System > Button layout. The file manager bakes the Nintendo face
# indices (B=0 A=1 Y=2 X=3) into the binary; under Xbox we hand it a cfg that
# moves confirm to the bottom button and back to the right one, X/Y likewise.
[ -f "$SYSTEM_PATH/bin/nx_button_layout.sh" ] && . "$SYSTEM_PATH/bin/nx_button_layout.sh"
# Settings > Appearance colours, handed over as theme_* cfg keys: Main color
# (icons, marked files), Primary accent (cursor row), Secondary accent (cursor
# row of the other panel), List text, List text selected (text on the cursor
# row), Hint info (path and size bars).
theme_key() {
    _v=$(nextval.elf "$1" 2>/dev/null | sed -n "s/.*\"$1\": \"\(0x[0-9A-Fa-f]*\)\".*/\1/p")
    if [ -n "$_v" ]; then echo "$2=$_v"; fi
}
{
    cat "$CFG"
    echo
    if [ "$NX_BUTTON_LAYOUT" = "xbox" ]; then
        printf 'key_open=0\nkey_parent=1\nkey_operation=2\nkey_system=3\n'
    fi
    theme_key color1 theme_main
    theme_key color2 theme_accent
    theme_key color3 theme_accent2
    theme_key color4 theme_text
    theme_key color5 theme_text_selected
    theme_key color6 theme_hint
} > /tmp/files.cfg
CFG=/tmp/files.cfg
./files.elf --config "$CFG" &> "$LOGS_PATH/files.txt"
