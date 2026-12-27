#!/bin/sh
# This is the tg5040 behaviour. tg5050 OVERRIDES this file entirely —
# see device/smartpros/widgets/toggle_bt/set.sh, and edit both if you change
# shared logic here. The two are deliberately opposite on toggle-off: tg5040
# must fully stop the BT stack, because on its xradio combo chip a live
# bluetoothd collapses WiFi throughput from ~330 KB/s to ~2 KB/s; tg5050 must
# keep bluetoothd alive, because killing it mid-call wedges the caller.
SYSTEM_PATH="/mnt/SDCARD/.system"
SETTINGS_FILE="/mnt/SDCARD/.userdata/shared/minuisettings.txt"

bt_is_on() {
    hcitool dev 2>/dev/null | grep -q "hci0" && return 0
    return 1
}

update_config() {
    # Update bluetooth= line in minuisettings.txt for reboot persistence
    # Staged, checked and flushed before the rename. sed -i on a full card
    # leaves an empty file, and so can an unflushed rename on a power cut: every
    # setting lost either way. Not the C writer's .tmp name.
    [ -f "$SETTINGS_FILE" ] || return
    staged="$SETTINGS_FILE.osd"
    if sed "s/^bluetooth=.*/bluetooth=$1/" "$SETTINGS_FILE" > "$staged" &&
        [ "$(grep -c '' "$staged")" = "$(grep -c '' "$SETTINGS_FILE")" ]; then
        sync
        mv "$staged" "$SETTINGS_FILE"
        sync > /dev/null 2>&1 &
    else
        rm -f "$staged"
    fi
}

mkdir -p /tmp/trimui_osd/toggle_bt/

if [ $# -eq 0 ] ; then
    if bt_is_on; then
        echo 1 > /tmp/trimui_osd/toggle_bt/status
    else
        echo 0 > /tmp/trimui_osd/toggle_bt/status
    fi
else
    if bt_is_on; then
        # Currently on, turn off. Unlike tg5050, this must fully stop the BT
        # stack (not just power off the adapter): on the xradio combo chip a
        # live bluetoothd drops WiFi throughput from ~330 KB/s to ~2 KB/s.
        # Apps survive losing bluetoothd mid-call via their command timeouts.
        $SYSTEM_PATH/etc/bluetooth/bt_init.sh stop > /dev/null 2>&1 &
        update_config 0
        echo 0 > /tmp/trimui_osd/toggle_bt/status
    else
        # Currently off, turn on
        $SYSTEM_PATH/etc/bluetooth/bt_init.sh start > /dev/null 2>&1 &
        update_config 1
        echo 1 > /tmp/trimui_osd/toggle_bt/status
    fi
fi
