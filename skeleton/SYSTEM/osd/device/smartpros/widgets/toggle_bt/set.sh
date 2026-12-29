#!/bin/sh
SYSTEM_PATH="/mnt/SDCARD/.system"
SETTINGS_FILE="/mnt/SDCARD/.userdata/shared/minuisettings.txt"

bt_is_on() {
    # hcitool talks to the kernel directly (no bluetoothd/D-Bus), so this
    # matches the HCI_UP check the apps use and can't hang
    hcitool dev 2>/dev/null | grep -q "hci0" && return 0
    return 1
}

bt_daemon_alive() {
    pgrep bluetoothd > /dev/null 2>&1
}

update_config() {
    # Update bluetooth= line in minuisettings.txt for reboot persistence
    # Staged, checked and flushed before the rename. sed -i on a full card
    # leaves an empty file, and so can an unflushed rename on a power cut: every
    # setting lost either way. Not the C writer's .tmp name.
    [ -f "$SETTINGS_FILE" ] || return
    staged="$SETTINGS_FILE.osd"
    # Only this file is flushed: a full sync also waits for whatever a copy or a
    # download has unwritten, with the panel frozen and the pad grabbed.
    if sed "s/^bluetooth=.*/bluetooth=$1/" "$SETTINGS_FILE" | dd of="$staged" conv=fsync 2>/dev/null &&
        [ "$(grep -c '' "$staged")" = "$(grep -c '' "$SETTINGS_FILE")" ]; then
        mv "$staged" "$SETTINGS_FILE"
        sync > /dev/null 2>&1 &
    else
        rm -f "$staged"
    fi
}

# What a tap asked for, and the uptime until which the tile shows that while the
# radio catches up (see toggle_screenshot/update.sh)
SWITCHING=/tmp/trimui_osd/toggle_bt/switching
SWITCHING_LIMIT=15

switching_to() {
    IFS='. ' read -r now _ < /proc/uptime
    echo "$1 $((now + SWITCHING_LIMIT))" > $SWITCHING
    echo $1 > /tmp/trimui_osd/toggle_bt/status
}

# Sets $wanted, while a tap is still being carried out
still_switching() {
    { read -r wanted until < $SWITCHING; } 2>/dev/null || return 1
    IFS='. ' read -r now _ < /proc/uptime
    [ "$now" -lt "$until" ]
}

mkdir -p /tmp/trimui_osd/toggle_bt/

if [ $# -eq 0 ] ; then
    if bt_is_on; then
        echo 1 > /tmp/trimui_osd/toggle_bt/status
    else
        echo 0 > /tmp/trimui_osd/toggle_bt/status
    fi
else
    # This bt_init.sh has no lock: a stop beside a running start would tear it down half-way
    still_switching && exit 0
    if bt_is_on; then
        # Currently on, turn off. Power off the adapter but keep bluetoothd
        # running (mirrors the Settings app on tg5050): killing the daemon
        # while an app is mid-bluetoothctl call wedges that caller.
        if bt_daemon_alive; then
            bluetoothctl power off > /dev/null 2>&1 &
        else
            $SYSTEM_PATH/etc/bluetooth/bt_init.sh stop > /dev/null 2>&1 &
        fi
        update_config 0
        switching_to 0
    else
        # Currently off, turn on. bt_is_on only checks HCI_UP, so a
        # powered-off-but-attached adapter also lands here — decide by whether
        # a controller is actually attached, NOT by whether bluetoothd is
        # alive. After a failed re-attach on sleep/wake, bluetoothd keeps
        # running with no adapter, and "bluetoothctl power on" then just fails
        # with "No default controller available"; only bt_init.sh start (which
        # runs hciattach) can bring the controller back. It also starts a missing
        # bluetoothd, without which "power on" has nothing to talk to.
        # The setting is saved first: a wake that is just bringing Bluetooth
        # back reads it afterwards and powers the adapter off on a 0.
        update_config 1
        if bt_daemon_alive && hciconfig hci0 >/dev/null 2>&1; then
            bluetoothctl power on > /dev/null 2>&1 &
        else
            $SYSTEM_PATH/etc/bluetooth/bt_init.sh start > /dev/null 2>&1 &
        fi
        switching_to 1
    fi
fi
