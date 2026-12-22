#!/bin/sh

cd "$(dirname "$0")"

# Simple UI: same 1008 MHz schedutil cap as the launcher menu (see PLAT_setCPUSpeed)
echo 1008000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq 2>/dev/null

# pak_info <script>: sets tag (the pak folder's name) and name (the script's
# "# NAME:" line, falling back to the tag). Builtins only: it runs for 40+ paks
# before the picker appears, and every fork costs 10-15 ms.
pak_info() {
    tag="${1%/*}"
    tag="${tag##*/}"
    tag="${tag%.pak}"
    name=
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
        "# NAME: "*)
            name="${line#"# NAME: "}"
            break
            ;;
        esac
    done < "$1"
    [ -n "$name" ] || name="$tag"
}

# Emulator paks opt in by shipping an options.sh (also the marker nxredux
# probes for the game list's "Emulator Options" context-menu entry).
set --
for opt in "$SDCARD_PATH/Emus"/*.pak/options.sh; do
    [ -f "$opt" ] || continue
    pak_info "$opt"
    set -- "$@" --entry "$name" "$opt"
done

# BASE minarch paks live under the system paks dir, not on the SD card's
# Emus/ tree — scan those too. An SD pak with the same tag wins
# (matches getEmuPath's precedence in common/utils.c).
SYS_PAKS="${SYSTEM_PATH:-${CORES_PATH%/cores}}/paks"
for opt in "$SYS_PAKS/Emus"/*.pak/options.sh; do
    [ -f "$opt" ] || continue
    pak_info "$opt"
    [ -f "$SDCARD_PATH/Emus/$tag.pak/options.sh" ] && continue
    set -- "$@" --entry "$name" "$opt"
done

# Paks with launch-time settings (cores / CPU / GPU) ship launch_options.sh;
# run with no argument it edits the console-wide default. A pak that also
# ships options.sh is already listed above. Same SD-wins rule for system paks.
for opt in "$SDCARD_PATH/Emus"/*.pak/launch_options.sh; do
    [ -f "$opt" ] || continue
    [ -f "${opt%/*}/options.sh" ] && continue
    pak_info "$opt"
    set -- "$@" --entry "$name (Launch Options)" "$opt"
done
for opt in "$SYS_PAKS/Emus"/*.pak/launch_options.sh; do
    [ -f "$opt" ] || continue
    [ -f "${opt%/*}/options.sh" ] && continue
    pak_info "$opt"
    [ -f "$SDCARD_PATH/Emus/$tag.pak/launch_options.sh" ] && continue
    [ -f "$SDCARD_PATH/Emus/$tag.pak/options.sh" ] && continue
    set -- "$@" --entry "$name (Launch Options)" "$opt"
done

# Nothing to configure (no emulator pak ships options.sh or launch_options.sh)
[ $# -eq 0 ] && exit 0

# Picker prints the chosen options.sh on stdout; empty means cancelled (B).
# Loop rather than exec: closing an emulator's editor returns to this list,
# so several emulators can be configured in one visit. Each iteration
# restarts the picker at the top of the list (options.elf keeps no cursor
# state between runs).
while CHOSEN="$(options.elf --pick "$@" 2>> "$LOGS_PATH/emu-settings.txt")" && [ -n "$CHOSEN" ]; do
    "$CHOSEN"
done
