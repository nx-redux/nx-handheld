#!/bin/sh
# Power off. Follows the system contract (see MinUI.pak/launch.sh): remove
# /tmp/nextui_exec so the launch loop stops respawning nextui, flag
# /tmp/poweroff, then terminate nextui or minarch — the loop then runs
# poweroff_next. In-game this writes the battery save, but makes no quicksave.
STATUS_DIR=/tmp/trimui_osd/toggle_power
mkdir -p $STATUS_DIR
echo 0 > $STATUS_DIR/status

# no-arg call = status query only
[ $# -eq 0 ] && exit 0

# An update being unpacked or a Device Sync holds this with its pid
# (POWEROFF_BLOCKED_PATH in workspace/all/common/defines.h): refuse, as the
# power button does, and say so. A pid that is gone blocks nothing.
BLOCK=/tmp/nx_poweroff_blocked
pid=$(cat "$BLOCK" 2>/dev/null)
case "$pid" in
'' | *[!0-9]*) ;; # empty or damaged: blocks nothing (busybox's kill -0 "" succeeds)
*) [ "$pid" -gt 1 ] && kill -0 "$pid" 2>/dev/null && {
	touch /tmp/hide_osdd
	/usr/trimui/osd/show_info_msg.sh "Busy, try again later"
	exit 0
} ;;
esac

musicplayerctl.elf shutdown >/dev/null 2>&1 || true

# close the OSD for a clean shutdown screen
touch /tmp/hide_osdd
rm -f /tmp/nextui_exec
touch /tmp/poweroff
# These two save and unwind through the launch loop, which powers off itself:
# give them time. Any other app (tools, ports, DS) is stopped by poweroff_next.
# One killall each: it reports failure when any of its names isn't running.
wait=0
for app in nextui.elf minarch.elf; do
	killall $app 2>/dev/null && wait=10
done
# In case the launch loop didn't get there. poweroff_next holds a lock: a second
# copy returns success at once, so this never cuts a running one short.
( sleep $wait; poweroff_next || poweroff ) &
