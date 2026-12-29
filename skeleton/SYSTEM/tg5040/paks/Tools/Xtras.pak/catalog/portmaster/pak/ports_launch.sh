#!/bin/sh
PAK_DIR="$(dirname "$0")"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1
[ -f "$USERDATA_PATH/PORTS-portmaster/debug" ] && set -x

echo "$0" "$*"
cd "$PAK_DIR" || exit 1
mkdir -p "$USERDATA_PATH/PORTS-portmaster"
mkdir -p "$SHARED_USERDATA_PATH/PORTS-portmaster"

EMU_DIR="$SDCARD_PATH/Emus/shared/PortMaster"
export PATH="$EMU_DIR/bin:$EMU_DIR:$SHARED_SYSTEM_PATH/bin:$PATH"
# Many port scripts use #!/bin/bash. The firmware has none, and another
# CFW (e.g. NextUI) can leave one behind that isn't bash (busybox ash),
# which breaks bash-only scripts. Point it at PortMaster's GNU bash.
if [ -x "$EMU_DIR/bin/bash" ] &&
    ! /bin/bash --version </dev/null 2>/dev/null | grep -q "GNU bash"; then
    ln -sf "$EMU_DIR/bin/bash" /bin/bash
fi
# SoLoud's "SDL2 (dynamic)" audio backend (current Apotris builds)
# dlopens the unversioned libSDL2.so, which this firmware lacks (tg5050 ships
# /usr/lib/libSDL2.so). Without it the game runs silent and segfaults the first
# time it stops a sound. exFAT can't hold the symlink, so it lives in /tmp,
# after /usr/trimui/lib so a port's own libSDL2.so still wins.
NX_SDL_LINK="/tmp/nx_ports_lib"
[ -e "$NX_SDL_LINK/libSDL2.so" ] ||
    { mkdir -p "$NX_SDL_LINK" && ln -sf /usr/trimui/lib/libSDL2-2.0.so.0 "$NX_SDL_LINK/libSDL2.so"; }
# Original path for sleepmon.elf: the libraries below must not reach the system tools it runs
NX_ORIG_LDLP="${LD_LIBRARY_PATH:-}"
# portslib: libraries newer than this firmware's that only ports get: SQLite
# 3.46 (firmware 3.12; Dusklight needs 3.24+, tg5050's own 3.38 is enough).
# A port's own bundled copy, prepended by its script, still wins.
export LD_LIBRARY_PATH="$EMU_DIR/lib/compat:$SHARED_SYSTEM_PATH/portslib:$EMU_DIR/lib:/usr/trimui/lib:$NX_SDL_LINK:$LD_LIBRARY_PATH"
export SSL_CERT_FILE="$EMU_DIR/ssl/certs/ca-certificates.crt"
export SDL_GAMECONTROLLERCONFIG_FILE="$EMU_DIR/gamecontrollerdb.txt"
export PYSDL2_DLL_PATH="/usr/trimui/lib"
# The NextOS Unity loaders' switches that keep GL contexts SDL-owned on the
# PowerVR GPU (control.txt's "PowerVR SDL contexts" block explains them), also
# exported here: wrappers that never source control.txt (Prizefighters 2's
# pf2-nextos.sh resets controlfolder to a path it cannot find) missed them.
export HC_PURE_SDL_CONTEXTS=1 HD_PURE_SDL_CONTEXTS=1 BC_PURE_SDL_CONTEXTS=1 \
  FP2_PURE_SDL_CONTEXTS=1 PF2_PURE_SDL_CONTEXTS=1 HGO_PURE_SDL_CONTEXTS=1 \
  ST_PURE_SDL_CONTEXTS=1 SF_PURE_SDL_CONTEXTS=1 SC_PURE_SDL_CONTEXTS=1

export HOME="$SHARED_USERDATA_PATH/PORTS-portmaster"
# Copy audio config so ALSA finds Bluetooth/USB DAC routing (audiomon writes to USERDATA_PATH)
[ -f "$USERDATA_PATH/.asoundrc" ] && cp "$USERDATA_PATH/.asoundrc" "$HOME/.asoundrc"
# The standard XDG data home, as on other PortMaster platforms: games inherit it
# and keep their data under ~/.local/share/<game>, which is where port scripts
# bind_directories their save/config folders. Port scripts find PortMaster via
# their fallback path, rewritten to $EMU_DIR before launch (see main).
export XDG_DATA_HOME="$HOME/.local/share"
# Port scripts take $XDG_DATA_HOME/PortMaster over their fallback whenever
# that directory exists, so a stray one (some cards carry an empty leftover)
# hides the real install and the port dies sourcing control.txt. Remove it
# when empty; a non-empty one without control.txt is left alone and logged.
if [ -d "$XDG_DATA_HOME/PortMaster" ] && [ ! -f "$XDG_DATA_HOME/PortMaster/control.txt" ]; then
    rmdir "$XDG_DATA_HOME/PortMaster" 2>/dev/null \
        || echo "warning: $XDG_DATA_HOME/PortMaster has no control.txt; port scripts will use it over $EMU_DIR"
fi

# PortMaster's install (Xtras) and its self-update put back the stock control.txt, whose paths point at
# /roms/ports/PortMaster: a port then can't load device_info.txt and dies ("Game files are not installed
# correctly"), and the stock device_info.txt, which does not recognise TrimUI. The PortMaster tool re-applies the
# NxRedux patches each time it opens, so a port launched before the tool's next run would get the stock files; apply
# them here too (the tool's launch.sh keeps the one copy of every patch). Checked by each file's newest NX Redux
# marker, so a card patched by an older build is refreshed too; device_info.txt only when it has the
# 2026.09.19+ probe's capability line the patches anchor on. Only a tool with --patch-only is called: an older
# one would ignore the flag and open the PortMaster GUI.
PM_TOOL="$SDCARD_PATH/Tools/PortMaster.pak/launch.sh"
DI="$EMU_DIR/device_info.txt"
if { { [ -f "$EMU_DIR/control.txt" ] && ! grep -q 'NX Redux: PowerVR SDL contexts' "$EMU_DIR/control.txt"; } \
     || { grep -q '^export DEVICE_CAPABILITIES=' "$DI" 2>/dev/null && ! grep -q 'NX Redux: TrimUI firmware' "$DI"; } \
     || grep -q '^CUR_TTY="/dev/fd/1"' "$EMU_DIR/mod_TrimUI.txt" 2>/dev/null; } \
    && [ -f "$PM_TOOL" ] && grep -q -- '--patch-only' "$PM_TOOL"; then
    echo "PortMaster files are unpatched: applying the NxRedux patches"
    sh "$PM_TOOL" --patch-only
fi

[ -z "$1" ] && exit 1
ROM_PATH="$1"
ROM_DIR="$(dirname "$ROM_PATH")"
ROM_NAME="$(basename "$ROM_PATH")"
TEMP_DATA_DIR="$SDCARD_PATH/.ports_temp"
# The script may sit in a subfolder of the Ports folder: the game files are in
# the first .ports above it that has something in it (main makes an empty one
# where there is none).
PORTS_DIR="$ROM_DIR/.ports"
dir="$ROM_DIR"
while :; do
    case "$dir" in "$SDCARD_PATH/Roms"/*) ;; *) break ;; esac
    [ -n "$(ls -A "$dir/.ports" 2>/dev/null)" ] && { PORTS_DIR="$dir/.ports"; break; }
    dir="${dir%/*}"
done

export controlfolder="$EMU_DIR"
export PM_SCRIPTNAME="$ROM_NAME"

export HM_TOOLS_DIR="$SDCARD_PATH/Emus/shared"
export HM_PORTS_DIR="$TEMP_DATA_DIR/ports"
export HM_SCRIPTS_DIR="$TEMP_DATA_DIR/ports"

cleanup() {
    killall sleepmon.elf 2>/dev/null || true
    killall show2.elf 2>/dev/null || true
    kill $SYNC_PID 2>/dev/null || true
    rm -f "$NX_PORTS_ACTIVE" $NX_DPAD_FLAGS
    # Back to the firmware's pixel alpha (see nx_app_layer_opaque).
    if [ -f "$NX_APP_LAYER_MARK" ]; then
        nxlayer.elf alpha 2 255 >/dev/null 2>&1
        rm -f "$NX_APP_LAYER_MARK"
    fi

    # Mounts the port left under HOME or the ports dir (bind_directories,
    # control.txt's ln fallback, runtime squashfs), deepest first. Left mounted, the next run's
    # `rm -rf ~/.config/<game>` would empty the save folder through them.
    # On tg5050 /mnt/SDCARD is a symlink and /proc/mounts lists the real path.
    card="$(cd "$SDCARD_PATH" 2>/dev/null && pwd -P)"
    [ -n "$card" ] || card="$SDCARD_PATH"
    awk -v h="$card${HOME#"$SDCARD_PATH"}/" -v t="$card${TEMP_DATA_DIR#"$SDCARD_PATH"}/ports/" '
        { gsub(/\\040/, " ", $2) }
        index($2, h) == 1 || index($2, t) == 1 { print $2 }
    ' /proc/mounts 2>/dev/null | sort -r | while IFS= read -r m; do
        umount "$m" 2>/dev/null || umount -l "$m" 2>/dev/null
    done

    umount "$TEMP_DATA_DIR/ports" 2>/dev/null || umount -l "$TEMP_DATA_DIR/ports" 2>/dev/null || true
    # Use rmdir (not rm -rf) so a still-mounted bind mount can't delete .ports game data
    rmdir "$TEMP_DATA_DIR/ports" 2>/dev/null
    rmdir "$TEMP_DATA_DIR" 2>/dev/null
    rm -f "$HOME/.asoundrc" 2>/dev/null
    # The audio routing bound over /etc/asound.conf in main()
    umount "$NX_ASOUND_DEST" 2>/dev/null
    rm -f "$NX_ASOUND"
}

# ALSA reads ~/.asoundrc, and some ports move HOME into their game folder
# (every NextOS port, a few official ones), which lost the Bluetooth/USB DAC
# routing and the Game Volume control. ALSA_CONFIG_PATH can't add it (this
# alsa-lib, 1.1.8, ignores definitions in extra files listed there), but
# /etc/asound.conf is always read: for the port session, bind a copy with the
# routing appended over it. cleanup() unmounts it; a reboot drops it too.
NX_ASOUND="/tmp/nx_ports_asound.conf"
NX_ASOUND_DEST="/etc/asound.conf"
bind_audio_routing() {
    [ -f "$HOME/.asoundrc" ] && [ -f "$NX_ASOUND_DEST" ] || return 0
    umount "$NX_ASOUND_DEST" 2>/dev/null
    cat "$NX_ASOUND_DEST" "$HOME/.asoundrc" > "$NX_ASOUND" \
        && mount --bind "$NX_ASOUND" "$NX_ASOUND_DEST"
}

set_controller_layout() {
    # TRIMUI Player1 GUID (Bus=0003 Vendor=045e Product=028e Version=0114)
    local TRIMUI_GUID="030000005e0400008e02000014010000"
    local dest="$EMU_DIR/gamecontrollerdb.txt"

    # The layout variants ship in files/ (BASE Emus/shared/PortMaster/files/,
    # the dir catalog/portmaster/install.sh extracts from); fall back to the
    # runtime root for older layouts that kept them there.
    local src="$EMU_DIR/files/gamecontrollerdb_$1.txt"
    [ -f "$src" ] || src="$EMU_DIR/gamecontrollerdb_$1.txt"
    if [ -f "$src" ]; then
        # Only copy if different
        cmp -s "$src" "$dest" || cp -f "$src" "$dest"
    else
        echo "ports_launch: gamecontrollerdb_$1.txt not found"
    fi

    # Always export the TrimUI pad mapping (highest SDL priority) so a port
    # that ships its own gamecontrollerdb still follows the chosen face layout.
    case "$1" in
        nintendo)
            # Nintendo positions: a:b1,b:b0 and x:b3,y:b2
            export SDL_GAMECONTROLLERCONFIG="${TRIMUI_GUID},TRIMUI Player1,a:b1,b:b0,back:b6,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,dpup:h0.1,guide:b8,leftshoulder:b4,leftstick:b9,lefttrigger:a2,leftx:a0,lefty:a1,rightshoulder:b5,rightstick:b10,righttrigger:a5,rightx:a3,righty:a4,start:b7,x:b3,y:b2,platform:Linux,"
            ;;
        xbox)
            # Xbox positions: a:b0,b:b1 and x:b2,y:b3
            export SDL_GAMECONTROLLERCONFIG="${TRIMUI_GUID},TRIMUI Player1,a:b0,b:b1,back:b6,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,dpup:h0.1,guide:b8,leftshoulder:b4,leftstick:b9,lefttrigger:a2,leftx:a0,lefty:a1,rightshoulder:b5,rightstick:b10,righttrigger:a5,rightx:a3,righty:a4,start:b7,x:b2,y:b3,platform:Linux,"
            ;;
    esac
}

# Ports on PortMaster's Weston runtime (weston_pkg) need udev to label input
# devices (ID_INPUT): libinput skips unlabelled devices and Weston exits with no
# input, so the game gets no X display (black screen, "GLFW library is not
# initialized"). The stock firmware's udev ships no input_id rule, so add one in
# udev's runtime rules dir (RAM, gone at reboot) and re-scan the input devices.
# Once per boot; virtual pads gptokeyb creates later are labelled by the rule.
add_input_udev_rule() {
    command -v udevadm >/dev/null 2>&1 || return 0
    for d in /run/udev /tmp/run/udev; do
        [ -d "$d/data" ] || continue
        [ -f "$d/rules.d/60-nx-input-id.rules" ] && return 0
        mkdir -p "$d/rules.d" || return 0
        printf '%s\n' \
            'ACTION=="remove", GOTO="nx_input_id_end"' \
            'SUBSYSTEM=="input", ENV{ID_INPUT}=="", IMPORT{builtin}="input_id"' \
            'LABEL="nx_input_id_end"' >"$d/rules.d/60-nx-input-id.rules"
        udevadm control --reload 2>/dev/null
        udevadm trigger --action=add --subsystem-match=input 2>/dev/null
        udevadm settle -t 3 2>/dev/null
        return 0
    done
}

# The CrossMix preview of PortMaster's Weston runtime (weston_pkg_0.2 with
# "Westonwrap 0.2.8 (Preview 1)", which older releases bundled in libs.zip;
# update.sh removes it from cards) runs a
# bare `udevadm trigger` on CFW_NAME TrimUI: a change event for every device,
# the SD card included. The stock /etc/mdev.conf handles any mmcblk1 event but
# "add" as a removal (sdcard_remove: umount -l, rm /mnt/SDCARD), so the card
# vanished mid-launch and the port died on a black screen. Put a udevadm first
# on PATH for the port that narrows an unfiltered trigger to input devices, as
# an add (what add_input_udev_rule does); every other call goes to the real one.
NX_PORT_SHIMS="/tmp/nx_port_shims"
add_udevadm_shim() {
    local real
    real="$(command -v udevadm)" || return 0
    mkdir -p "$NX_PORT_SHIMS" || return 0
    cat >"$NX_PORT_SHIMS/udevadm" <<SHIM
#!/bin/sh
if [ "\$1" = trigger ]; then
    case " \$* " in
        *" -s"*|*" --subsystem-match"*|*" -k"*|*" --kernel"*|*" -p"*|*" --property-match"*|*" -y"*|*" --sysname-match"*) ;;
        *) shift; exec "$real" trigger --action=add --subsystem-match=input "\$@" ;;
    esac
fi
exec "$real" "\$@"
SHIM
    chmod +x "$NX_PORT_SHIMS/udevadm" && export PATH="$NX_PORT_SHIMS:$PATH"
}

# The app's display layer blends with per-pixel alpha (alpha_mode 2), so a
# port whose frame carries alpha 0 shows black though it renders fine
# (Dusklight). Every port gets the layer opaque (global alpha 255)
# for its session, as other firmwares scan out; cleanup puts the firmware's
# mode back. Opaque only differs where alpha is below 255, which over the
# black below the app layer just darkens: nothing a port means to show.
NX_APP_LAYER_MARK="/tmp/nx_app_layer_opaque"
nx_app_layer_opaque() {
    nxlayer.elf alpha 1 255 && touch "$NX_APP_LAYER_MARK"
}

# Ports built against glibc 2.34 or later (port.json min_glibc: LTris,
# FNAF 1-4, GTA2 and others) can't start on this firmware's glibc 2.33. They
# run on the glibc 2.36 runtime in .system/shared/glibc (prebuilts/glibc.sh):
# nxglibc.elf points their executables' ELF interpreter at its loader through
# /tmp/nx_glibc (exFAT can't hold the link), and that loader finds the
# runtime's libc and libstdc++ before the firmware's. Nothing else runs on it:
# the port script, gptokeyb and the firmware's programs keep the system glibc.
# Patched before every launch, for a PortMaster update that puts back the
# stock binary.
NX_GLIBC_LINK="/tmp/nx_glibc"
nx_glibc_runtime() {
    local pj want
    for pj in "$PORTS_DIR"/*/port.json; do
        grep -qF "\"$ROM_NAME\"" "$pj" 2>/dev/null || continue
        want="$(sed -n 's/.*"min_glibc": *"\([0-9][0-9.]*\)".*/\1/p' "$pj" | head -n 1)"
        [ -n "$want" ] || continue
        awk -v v="$want" 'BEGIN { split(v, p, "."); exit !(p[1] > 2 || (p[1] == 2 && p[2] > 33)) }' || continue
        if [ ! -f "$SHARED_SYSTEM_PATH/glibc/ld.so.1" ]; then
            echo "warning: ${pj%/*} needs glibc $want and the glibc runtime is missing"
            continue
        fi
        [ -e "$NX_GLIBC_LINK/ld.so.1" ] ||
            { rm -rf "$NX_GLIBC_LINK"; ln -s "$SHARED_SYSTEM_PATH/glibc" "$NX_GLIBC_LINK"; }
        echo "${pj%/*} needs glibc $want: running it on the glibc runtime"
        nx_glibc_patch "${pj%/*}" "$pj"
    done
}

# Scanning a whole port opens every file, seconds on a cold exFAT card for
# a port with thousands of data files, so the first scan's list of
# executables is kept in .nx_glibc with port.json's checksum, and later
# launches re-check only those (a reinstall puts back unpatched copies).
# A changed port.json (an update) or an empty list means a new scan.
nx_glibc_patch() { # $1 = port folder, $2 = its port.json
    local mark="$1/.nx_glibc" sum list f
    sum="$(md5sum <"$2")"
    if [ "$(head -n 1 "$mark" 2>/dev/null)" = "$sum" ]; then
        tail -n +2 "$mark" | while IFS= read -r f; do nxglibc.elf "$f" >/dev/null; done
        return
    fi
    list="$(nxglibc.elf "$1")" || { rm -f "$mark"; return; }
    if [ -n "$list" ]; then printf '%s\n%s\n' "$sum" "$list" >"$mark"; else rm -f "$mark"; fi
}

# Edits a file in place without losing it on a full card: the same helper as in
# the PortMaster tool's launch.sh, where the reasons are.
nx_edit() {
    local f="$1" new="${1%/*}/.nxtmp_${1##*/}" tmp="/tmp/nx_edit.$$" rc=0
    shift
    if ! "$@" "$f" | cat >"$tmp" || [ ! -s "$tmp" ]; then
        rc=1
    elif ! cmp -s "$tmp" "$f"; then
        cp -f "$tmp" "$new" && cmp -s "$tmp" "$new" && mv -f "$new" "$f" || rc=1
        [ "$rc" = 0 ] || rm -f "$new"
    fi
    rm -f "$tmp"
    [ "$rc" = 0 ] || echo "nx_edit: could not write $f, left as it was"
    return "$rc"
}

# Per-port workarounds live in the system's copy of this catalog,
# pak/port_fixes/<name>.sh, so a system update refreshes them. Each file
# defines <name>_pre, run before the port, and may define <name>_retry, run
# after it: it returns 0 when it repaired a failed run and the port should run
# once more. Each fix checks for itself whether the launched port is its own.
PORT_FIXES_DIR="$SYSTEM_PATH/paks/Tools/Xtras.pak/catalog/portmaster/pak/port_fixes"
run_port_fixes() { # $1 = pre | retry; returns 0 when a retry hook asks for a re-run
    local f hook rerun=1
    for f in "$PORT_FIXES_DIR"/*.sh; do
        [ -f "$f" ] || continue
        hook="$(basename "$f" .sh)_$1"
        command -v "$hook" >/dev/null 2>&1 || . "$f"
        command -v "$hook" >/dev/null 2>&1 || continue
        if [ "$1" = retry ]; then
            "$hook" && rerun=0
        else
            "$hook"
        fi
    done
    return "$rerun"
}

# Brick: while the marker exists keymon turns the global "Toggle D-pad
# Joystick" shortcut (Settings > Emulator Shortcuts) into trimui_inputd's
# D-pad-as-left-stick flags (it needs both). Off at every launch, as in minarch.
NX_PORTS_ACTIVE="/tmp/nx_ports_active"
NX_DPAD_FLAGS="/tmp/trimui_inputd/input_dpad_to_joystick /tmp/trimui_inputd/input_no_dpad"

main() {
    echo "1" >/tmp/stay_awake
    trap "cleanup" EXIT INT TERM HUP QUIT
    rm -f $NX_DPAD_FLAGS
    touch "$NX_PORTS_ACTIVE"
    bind_audio_routing

    # Set performance mode for ports (set max before min to avoid min > max rejection)
    echo performance >/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
    echo 2000000 >/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq
    echo 2000000 >/sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq

    # Launch Options (per-game cores / CPU / GPU, Auto = the lines above)
    if [ -f "$SYSTEM_PATH/bin/nx_launch_opts.sh" ]; then
        . "$SYSTEM_PATH/bin/nx_launch_opts.sh"
        nx_launch_opts_load PORTS "$ROM_PATH"
        nx_launch_opts_apply
    fi

    mkdir -p "$PORTS_DIR"

    # Bind mount .ports to temp dir so port scripts can find game data
    # Port scripts do: cd /$directory/ports/<game>
    # This maps /mnt/SDCARD/.ports_temp/ports -> $PORTS_DIR
    umount "$TEMP_DATA_DIR/ports" 2>/dev/null || true
    mkdir -p "$TEMP_DATA_DIR/ports"
    if ! mount -o bind "$PORTS_DIR" "$TEMP_DATA_DIR/ports"; then
        echo "ERROR: Failed to bind mount $PORTS_DIR to $TEMP_DATA_DIR/ports"
        exit 1
    fi

    # Fix hardcoded paths and shebangs
    # /roms/ports/<dir> (other firmwares' ports folder, which some third-party
    # wrappers look in for their game folder) -> the .ports bind mount above.
    nx_edit "$ROM_PATH" sed \
        -e "s|/roms/ports/PortMaster|$EMU_DIR|g" \
        -e "s|/roms/ports/|$TEMP_DATA_DIR/ports/|g" \
        -e "s|/mnt/SDCARD/Emus/tg50[45]0/PORTS.pak/PortMaster|$EMU_DIR|g" \
        -e '1s|^#!/bin/bash|#!/usr/bin/env bash|'
    nx_glibc_runtime

    # Re-apply the saved audio sink, volume and brightness once the emulator has
    # finished its own SDL/ALSA init, which clobbers the mixer. No codec mute before
    # launch: it would silence background music.
    (sleep 5; syncsettings.elf) &
    SYNC_PID=$!

    # Apply the global button layout (Settings > System > Button layout).
    . "$SYSTEM_PATH/bin/nx_button_layout.sh"
    set_controller_layout "$NX_BUTTON_LAYOUT"

    add_input_udev_rule
    add_udevadm_shim
    nx_app_layer_opaque
    run_port_fixes pre

    # Start power button sleep/poweroff handler
    LD_LIBRARY_PATH="$NX_ORIG_LDLP" sleepmon.elf &

    echo "Starting port: $ROM_PATH"
    cd "$ROM_DIR"
    bash "$ROM_PATH"
    # not while sleepmon is powering off
    [ ! -f /tmp/poweroff ] && run_port_fixes retry && bash "$ROM_PATH"
}

main "$@"
