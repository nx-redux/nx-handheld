#!/bin/sh
set -eo pipefail
set -x

rm -f "$LOGS_PATH/NDS.txt"
exec >>"$LOGS_PATH/NDS.txt"
exec 2>&1

echo "$0" "$@"

EMU_DIR="$SDCARD_PATH/Emus/shared/drastic"
PAK_DIR="$(dirname "$0")"

# copy_whole <from> <to>: a full card or a power cut must not leave a cut-off
# file under the real name
copy_whole() {
    if cp "$1" "$2.tmp" && mv -f "$2.tmp" "$2"; then
        return 0
    fi
    rm -f "$2.tmp"
    return 1
}

# Hook code (compiled into SDL2) needs libjson-c.so.4 but device may ship libjson-c.so.5
# (compared, so a cut-off copy is replaced)
if [ -f /usr/lib/libjson-c.so.5 ] && ! cmp -s /usr/lib/libjson-c.so.5 "$EMU_DIR/libs/libjson-c.so.4"; then
    mkdir -p "$EMU_DIR/libs"
    copy_whole /usr/lib/libjson-c.so.5 "$EMU_DIR/libs/libjson-c.so.4" || true
fi

export PATH="$EMU_DIR:$PATH"
# Original path for sleepmon.elf: the libraries below must not reach the system tools it runs
NX_ORIG_LDLP="${LD_LIBRARY_PATH:-}"
# NDS.pak libs first (hook-patched SDL2), then shared libs, then /usr/lib for libudev
export LD_LIBRARY_PATH="$PAK_DIR/libs:$EMU_DIR/libs:/usr/lib:$LD_LIBRARY_PATH"

# Button layout (Settings > System): the hooked libSDL2 reads
# NX_BUTTON_LAYOUT and swaps the keys it emits for A/B and X/Y, so the game
# and DraStic's own menu follow without touching drastic.cfg.
. "$SYSTEM_PATH/bin/nx_button_layout.sh"

# The firmware's speaker dmix (PlaybackDmix in /etc/asound.conf) has
# 2048-frame periods at 48 kHz. DraStic plays at 44.1 kHz, and with those
# periods its output carries 87 frames (~2 ms) of silence every ~85 ms, heard
# as a steady crackle in music. With
# 1600-frame periods (exactly 1470 at 44.1 kHz, 1/30 s) the gaps and the
# crackle are gone; a 44.1 kHz dmix alone didn't help. ALSA_CONFIG_PATH can't
# carry the override (this alsa-lib, 1.1.8, ignores definitions in extra
# files) but /etc/asound.conf is always read: for the session, bind a copy
# with PlaybackDmix redefined over it (same ipc_key, so it stays the one
# shared dmix). If background music already holds the dmix open, its
# periods stay as they are until it closes.
NX_ASOUND="/tmp/nx_nds_asound.conf"
NX_ASOUND_DEST="/etc/asound.conf"
bind_audio_periods() {
    [ -f "$NX_ASOUND_DEST" ] || return 0
    # a copy left bound by a session that didn't exit cleanly
    umount "$NX_ASOUND_DEST" 2>/dev/null || true
    { cat "$NX_ASOUND_DEST" && cat <<'EOF'
# ---- NX Redux: DraStic session, 1600-frame speaker dmix periods ----
pcm.!PlaybackDmix {
    type plug
    slave.pcm {
        type dmix
        ipc_key 1111
        ipc_perm 0666
        slave {
            pcm "hw:audiocodec,0"
            format S16_LE
            rate 48000
            period_size 1600
            buffer_size 6400
            periods 4
        }
    }
}
EOF
    } >"$NX_ASOUND" && mount --bind "$NX_ASOUND" "$NX_ASOUND_DEST" || rm -f "$NX_ASOUND"
}

cleanup() {
    killall sleepmon.elf 2>/dev/null || true
    [ -z "$SYNC_PID" ] || kill "$SYNC_PID" 2>/dev/null || true
    rm -f /tmp/stay_awake
    umount "$NX_ASOUND_DEST" 2>/dev/null || true
    rm -f "$NX_ASOUND"
    umount "$EMU_DIR/config" 2>/dev/null || true
    umount "$EMU_DIR/backup" 2>/dev/null || true
    umount "$EMU_DIR/cheats" 2>/dev/null || true
    umount "$EMU_DIR/savestates" 2>/dev/null || true
}

main() {
    echo "1" >/tmp/stay_awake
    trap "cleanup" EXIT INT TERM HUP QUIT

    # Set performance mode for NDS emulation
    echo performance >/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
    cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq >/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq

    # Determine device-specific config directory
    if [ "$DEVICE" = "brick" ]; then
        DEVICE_CONFIG_PATH="$SHARED_USERDATA_PATH/NDS-advanced-drastic/config/tg5040-brick"
        DEVICE_PAK_DIR="$PAK_DIR/devices/trimui-brick"
    elif [ "$DEVICE" = "brickpro" ]; then
        # same 1024x768 panel as the Brick, so it reuses the Brick layout assets
        DEVICE_CONFIG_PATH="$SHARED_USERDATA_PATH/NDS-advanced-drastic/config/tg5040-brickpro"
        DEVICE_PAK_DIR="$PAK_DIR/devices/trimui-brick"
    else
        DEVICE_CONFIG_PATH="$SHARED_USERDATA_PATH/NDS-advanced-drastic/config/tg5040-smart-pro"
        DEVICE_PAK_DIR="$PAK_DIR/devices/trimui-smart-pro"
    fi

    # Setup external directories
    mkdir -p "$SDCARD_PATH/Saves/NDS"
    mkdir -p "$SDCARD_PATH/Cheats/NDS"
    mkdir -p "$DEVICE_CONFIG_PATH"
    mkdir -p "$EMU_DIR/backup"
    mkdir -p "$EMU_DIR/cheats"
    mkdir -p "$EMU_DIR/config"
    mkdir -p "$EMU_DIR/savestates"

    # Seed the device-specific config: only files that are missing or empty (a
    # full card's leftover), never the user's changes
    SEEDED=1
    for f in drastic.cfg drastic.cf2; do
        [ -s "$DEVICE_CONFIG_PATH/$f" ] || copy_whole "$DEVICE_PAK_DIR/config/$f" "$DEVICE_CONFIG_PATH/$f" || SEEDED=0
    done
    if [ "$SEEDED" = 1 ] && [ ! -f "$DEVICE_CONFIG_PATH/.initialized" ]; then
        touch "$DEVICE_CONFIG_PATH/.initialized"
    fi

    # Layout/theme settings: the hook rewrites resources/settings.json on exit
    # and cannot save without it; the release ships only the default, so an
    # update never resets the player's copy
    if [ ! -s "$EMU_DIR/resources/settings.json" ]; then
        # The default's layout number means one screen only at 1280x720, so the
        # Smart Pro brings its own file
        if [ -f "$DEVICE_PAK_DIR/settings.json" ]; then
            copy_whole "$DEVICE_PAK_DIR/settings.json" "$EMU_DIR/resources/settings.json" || true
        else
            copy_whole "$EMU_DIR/resources/settings.default.json" "$EMU_DIR/resources/settings.json" || true
        fi
    fi

    # Binds a killed session left behind. With cheats still bound, the move
    # below would have one folder as source and target and delete every file.
    for d in config backup cheats savestates; do
        while umount "$EMU_DIR/$d" 2>/dev/null; do :; done
    done

    # Move any leftover cheats to centralized location
    if [ ! "$EMU_DIR/cheats" -ef "$SDCARD_PATH/Cheats/NDS" ] && ls -A "$EMU_DIR/cheats" 2>/dev/null | grep -q .; then
        (cd "$EMU_DIR/cheats" && mv -- * "$SDCARD_PATH/Cheats/NDS/") || true
    fi

    # Bind-mount external locations into drastic directory
    mount -o bind "$DEVICE_CONFIG_PATH" "$EMU_DIR/config"
    mount -o bind "$SDCARD_PATH/Saves/NDS" "$EMU_DIR/backup"
    mount -o bind "$SDCARD_PATH/Cheats/NDS" "$EMU_DIR/cheats"
    mount -o bind "$SHARED_USERDATA_PATH/NDS-advanced-drastic" "$EMU_DIR/savestates"
    bind_audio_periods

    # Game switcher resume, as minarch's auto-resume slot: on quit the
    # hook saves a hidden state, its preview and this marker, and it loads the
    # state when the launcher asks for a resume (slot 9, AUTO_RESUME_SLOT)
    RESUME_DIR="$SHARED_USERDATA_PATH/.minui/$(basename "$PAK_DIR" .pak)"
    ROM_FILE="$(basename "$*")"
    mkdir -p "$RESUME_DIR"
    export NX_RESUME_MARKER="$RESUME_DIR/$ROM_FILE.txt"
    export NX_RESUME_PREVIEW="$RESUME_DIR/$ROM_FILE.9.bmp"
    if [ "$(cat /tmp/resume_slot.txt 2>/dev/null)" = 9 ] && [ -f "$NX_RESUME_MARKER" ]; then
        export NX_RESUME_LOAD=1
    fi
    rm -f /tmp/resume_slot.txt

    # Launch drastic — use dummy video driver.
    # Tell SDL where the gamepad is (udev not running, so SDL can't auto-detect).
    cd "$EMU_DIR"
    export HOME="$USERDATA_PATH"
    export SDL_VIDEODRIVER=dummy
    export SDL_AUDIODRIVER=alsa
    export SDL_AUDIO_BUFFER_SIZE=2048
    export SDL_JOYSTICK_DEVICE=/dev/input/event3
    export SDL_JOYSTICK_DISABLE_UDEV=1

    # Re-apply the saved audio sink, volume and brightness once the emulator has
    # finished its own SDL/ALSA init, which clobbers the mixer. The old pre-launch
    # codec mute stays out: it would silence background music.
    (sleep 5; syncsettings.elf) &
    SYNC_PID=$!

    # Start power button sleep/poweroff handler
    LD_LIBRARY_PATH="$NX_ORIG_LDLP" sleepmon.elf &

    "$EMU_DIR/drastic" "$*"
}

main "$@"
