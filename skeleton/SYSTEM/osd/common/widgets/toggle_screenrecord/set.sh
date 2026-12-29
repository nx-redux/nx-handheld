#!/bin/sh
# Screen recording toggle (all platforms). screenrecorder.elf picks its own
# capture source — DRM scanout on tg5050, fbdev on tg5040, GPU mirror as a
# last resort — so it records ANY app, follows the display across app
# switches, and writes wallclock-stamped VFR mp4 (correct speed at whatever
# frame rate the device sustains). It writes its own PID to
# /tmp/screenrecorder.pid; frames are captured at the panel's native size
# (the width/height args are only a fallback for the mirror source).
PID_FILE=/tmp/screenrecorder.pid
RECORDER=/mnt/SDCARD/.system/bin/screenrecorder.elf
OUTPUT_DIR=/mnt/SDCARD/Videos/Recordings
STATUS_DIR=/tmp/trimui_osd/toggle_screenrecord
CPU2=/sys/devices/system/cpu/cpu2/online

# By name too: the pid file outlives a killed daemon, and the number can then be
# another program's. The kernel cuts the name to 15 characters. Do not remove
# the file for that: it is empty for a moment while a new daemon starts. Keep in
# step with toggle_screenshot/update.sh.
is_recorder() { # pid
    [ -n "$1" ] && [ "$(cat "/proc/$1/comm" 2>/dev/null)" = screenrecorder. ]
}

recording() {
    is_recorder "$(cat $PID_FILE 2>/dev/null)"
}

mkdir -p $STATUS_DIR

if [ $# -eq 0 ]; then
    if recording; then
        echo 1 > $STATUS_DIR/status
    else
        echo 0 > $STATUS_DIR/status
    fi
elif recording; then
    pid=$(cat $PID_FILE)
    # SIGTERM lets the recorder flush the encoder; wait for it and undo the
    # cpu2 boost in the background so the OSD isn't blocked meanwhile
    kill "$pid" 2>/dev/null
    (
        i=0
        while [ $i -lt 20 ] && is_recorder "$pid"; do
            usleep 500000
            i=$((i + 1))
        done
        if is_recorder "$pid"; then
            kill -9 "$pid" 2>/dev/null
            rm -f $PID_FILE
        fi
        # tg5050 parks cpu2 when idle; a pak that is running may need it, and
        # the launch loop parks it after the pak. tg5040 keeps all cores on.
        if [ "$PLATFORM" = tg5050 ] && [ ! -f /tmp/next ] && ! recording; then
            echo 0 > $CPU2 2>/dev/null
        fi
    ) &
    echo 0 > $STATUS_DIR/status
else
    # Give the encoder a dedicated core where one is parked (tg5050)
    if [ "$(cat $CPU2 2>/dev/null)" = "0" ]; then
        echo 1 > $CPU2 2>/dev/null
    fi
    mkdir -p $OUTPUT_DIR
    # mp4: the recorder writes variable-frame-rate (wallclock-stamped) video
    output=$OUTPUT_DIR/REC_$(date +%Y%m%d_%H%M%S).mp4
    # plain & (no setsid — tg5040's busybox lacks it); survives fine under trimui_osdd
    "$RECORDER" "$output" 1280 720 >/dev/null 2>&1 &
    echo 1 > $STATUS_DIR/status
    # close the OSD so it doesn't sit in the recording
    touch /tmp/hide_osdd
fi
