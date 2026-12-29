#!/bin/sh

cd "$(dirname "$0")"

# Big core offline: this app runs on the little cores. MinUI.pak/launch.sh
# hands every pak over with cpu4 online (emulators need it); a 408 MHz big
# core adds nothing here, an offline one is power-gated.
echo 0 > /sys/devices/system/cpu/cpu4/online 2>/dev/null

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

# Emulator paks opt in by shipping an options.sh (also the marker nextui
# probes for the game list's "Emulator Options" context-menu entry).
set --

# Shipped paks first; an SD pak only when no shipped pak has its tag, since
# the launcher runs the shipped one then (getEmuPath in common/utils.c).
SYS_PAKS="${SYSTEM_PATH:-${CORES_PATH%/cores}}/paks"
for opt in "$SYS_PAKS/Emus"/*.pak/options.sh; do
    [ -f "$opt" ] || continue
    pak_info "$opt"
    # The user's own PICO-8 has no core options to edit
    [ "$tag" = P8 ] && sh "$SHARED_SYSTEM_PATH/bin/pico8_runtime.sh" >/dev/null 2>&1 && continue
    set -- "$@" --entry "$name" "$opt"
done
for opt in "$SDCARD_PATH/Emus"/*.pak/options.sh; do
    [ -f "$opt" ] || continue
    pak_info "$opt"
    [ -f "$SYS_PAKS/Emus/$tag.pak/launch.sh" ] && continue
    set -- "$@" --entry "$name" "$opt"
done

# Paks with launch-time settings (cores / CPU / GPU) ship launch_options.sh;
# run with no argument it edits the console-wide default. A pak that also
# ships options.sh is already listed above. Same shipped-wins rule for SD paks.
for opt in "$SYS_PAKS/Emus"/*.pak/launch_options.sh; do
    [ -f "$opt" ] || continue
    [ -f "${opt%/*}/options.sh" ] && continue
    pak_info "$opt"
    set -- "$@" --entry "$name (Launch Options)" "$opt"
done
for opt in "$SDCARD_PATH/Emus"/*.pak/launch_options.sh; do
    [ -f "$opt" ] || continue
    [ -f "${opt%/*}/options.sh" ] && continue
    pak_info "$opt"
    [ -f "$SYS_PAKS/Emus/$tag.pak/launch.sh" ] && continue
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
