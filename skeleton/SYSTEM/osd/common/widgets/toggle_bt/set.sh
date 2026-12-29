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
    # A second tap reverses the first, whatever the radio says meanwhile:
    # bt_init.sh's lock makes it wait its turn
    still_switching || { bt_is_on && wanted=1 || wanted=0; }
    if [ "$wanted" = 1 ]; then
        # Currently on, turn off. Unlike tg5050, this must fully stop the BT
        # stack (not just power off the adapter): on the xradio combo chip a
        # live bluetoothd drops WiFi throughput from ~330 KB/s to ~2 KB/s.
        # Apps survive losing bluetoothd mid-call via their command timeouts.
        $SYSTEM_PATH/etc/bluetooth/bt_init.sh stop > /dev/null 2>&1 &
        update_config 0
        switching_to 0
    else
        # Currently off, turn on. Saved first: a wake that is just bringing
        # Bluetooth back reads the setting afterwards and stops it on a 0.
        update_config 1
        $SYSTEM_PATH/etc/bluetooth/bt_init.sh start > /dev/null 2>&1 &
        switching_to 1
    fi
fi
