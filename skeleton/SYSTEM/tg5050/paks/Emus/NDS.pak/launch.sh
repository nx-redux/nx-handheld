#!/bin/sh
set -eo pipefail
set -x

rm -f "$LOGS_PATH/NDS.txt"
exec >>"$LOGS_PATH/NDS.txt"
exec 2>&1

echo "$0" "$@"

EMU_DIR="$SDCARD_PATH/Emus/shared/drastic"
PAK_DIR="$(dirname "$0")"

# Hook code needs libjson-c.so.4 but device ships libjson-c.so.5
if [ ! -f "$EMU_DIR/libs/libjson-c.so.4" ] && [ -f /usr/lib/libjson-c.so.5 ]; then
    mkdir -p "$EMU_DIR/libs"
    cp /usr/lib/libjson-c.so.5 "$EMU_DIR/libs/libjson-c.so.4"
fi

export PATH="$EMU_DIR:$PATH"
# Original path for sleepmon.elf: the libraries below must not reach the system tools it runs
NX_ORIG_LDLP="${LD_LIBRARY_PATH:-}"
# NDS.pak libs first (DRM-patched SDL2, libadvdrastic), then shared libs
export LD_LIBRARY_PATH="$PAK_DIR/libs:$EMU_DIR/libs:$LD_LIBRARY_PATH"

# Button layout (Settings > System): the hooked libSDL2 reads
# NX_BUTTON_LAYOUT and swaps the keys it emits for A/B and X/Y, so the game
# and DraStic's own menu follow without touching drastic.cfg.
. "$SYSTEM_PATH/bin/nx_button_layout.sh"

cleanup() {
    killall sleepmon.elf 2>/dev/null || true
    [ -z "$SYNC_PID" ] || kill "$SYNC_PID" 2>/dev/null || true
    rm -f /tmp/stay_awake
    umount "$EMU_DIR/config" 2>/dev/null || true
    umount "$EMU_DIR/backup" 2>/dev/null || true
    umount "$EMU_DIR/cheats" 2>/dev/null || true
    umount "$EMU_DIR/savestates" 2>/dev/null || true
}

main() {
    echo "1" >/tmp/stay_awake
    trap "cleanup" EXIT INT TERM HUP QUIT

    # Bring second big core online for threaded emulation
    echo 1 >/sys/devices/system/cpu/cpu5/online 2>/dev/null

    # Set performance mode (LITTLE cpu0 + BIG cpu4-5)
    echo performance >/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
    cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq >/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq
    cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq >/sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq
    echo performance >/sys/devices/system/cpu/cpu4/cpufreq/scaling_governor
    cat /sys/devices/system/cpu/cpu4/cpufreq/cpuinfo_max_freq >/sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq
    cat /sys/devices/system/cpu/cpu4/cpufreq/cpuinfo_max_freq >/sys/devices/system/cpu/cpu4/cpufreq/scaling_min_freq

    # GPU: lock to performance for DRM rendering
    echo performance >/sys/devices/platform/soc@3000000/1800000.gpu/devfreq/1800000.gpu/governor 2>/dev/null

    # Device-specific config directory
    DEVICE_CONFIG_PATH="$SHARED_USERDATA_PATH/NDS-advanced-drastic/config/tg5050"

    # Setup external directories
    mkdir -p "$SDCARD_PATH/Saves/NDS"
    mkdir -p "$SDCARD_PATH/Cheats/NDS"
    mkdir -p "$DEVICE_CONFIG_PATH"
    mkdir -p "$EMU_DIR/backup"
    mkdir -p "$EMU_DIR/cheats"
    mkdir -p "$EMU_DIR/config"
    mkdir -p "$EMU_DIR/savestates"

    # Apply device-specific config (only on first run, don't overwrite user changes)
    if [ ! -f "$DEVICE_CONFIG_PATH/.initialized" ]; then
        cp "$PAK_DIR/config/drastic.cfg" "$DEVICE_CONFIG_PATH/" 2>/dev/null || true
        cp "$PAK_DIR/config/drastic.cf2" "$DEVICE_CONFIG_PATH/" 2>/dev/null || true
        if [ -f "$PAK_DIR/settings.json" ]; then
            cp "$PAK_DIR/settings.json" "$EMU_DIR/resources/" 2>/dev/null || true
        fi
        touch "$DEVICE_CONFIG_PATH/.initialized"
    fi

    # Layout/theme settings: the hook rewrites resources/settings.json on exit
    # and cannot save without it; the release ships only the default, so an
    # update never resets the player's copy
    if [ ! -f "$EMU_DIR/resources/settings.json" ]; then
        if [ -f "$PAK_DIR/settings.json" ]; then
            cp "$PAK_DIR/settings.json" "$EMU_DIR/resources/" 2>/dev/null || true
        else
            cp "$EMU_DIR/resources/settings.default.json" "$EMU_DIR/resources/settings.json" 2>/dev/null || true
        fi
    fi

    # Move any leftover cheats to centralized location
    if [ -d "$EMU_DIR/cheats" ] && ls -A "$EMU_DIR/cheats" 2>/dev/null | grep -q .; then
        cd "$EMU_DIR/cheats"
        mv * "$SDCARD_PATH/Cheats/NDS/" || true
    fi

    # Bind-mount external locations into drastic directory
    mount -o bind "$DEVICE_CONFIG_PATH" "$EMU_DIR/config"
    mount -o bind "$SDCARD_PATH/Saves/NDS" "$EMU_DIR/backup"
    mount -o bind "$SDCARD_PATH/Cheats/NDS" "$EMU_DIR/cheats"
    mount -o bind "$SHARED_USERDATA_PATH/NDS-advanced-drastic" "$EMU_DIR/savestates"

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

    # Launch drastic — use dummy video driver (DRM rendering handled by hook patch)
    cd "$EMU_DIR"
    export HOME="$USERDATA_PATH"
    export SDL_VIDEODRIVER=dummy
    export SDL_AUDIODRIVER=alsa
    export SDL_AUDIO_BUFFER_SIZE=2048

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
