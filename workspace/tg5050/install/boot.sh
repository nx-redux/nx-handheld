#!/bin/sh
# NOTE: becomes .tmp_update/tg5050.sh

PLATFORM="tg5050"
OTHER_PLATFORM="tg5040" # its MinUI.zip is refused
SDCARD_PATH="/mnt/SDCARD"
UPDATE_PATH="$SDCARD_PATH/MinUI.zip"
PAKZ_PATH="$SDCARD_PATH/*.pakz"
SYSTEM_PATH="$SDCARD_PATH/.system"

export LD_LIBRARY_PATH=/usr/trimui/lib:$LD_LIBRARY_PATH
export PATH=/usr/trimui/bin:$PATH

# Appends "<label> <uptime>" to the boot log. read, not cat: no fork.
boot_stamp() {
	IFS= read -r up < /proc/uptime
	echo "$1 $up" >> /tmp/nextui_boottime
}

echo 1 > /sys/class/drm/card0-DSI-1/rotate
echo 1 > /sys/class/drm/card0-DSI-1/force_rotate

# only show splash if either UPDATE_PATH or pakz files exist
SHOW_SPLASH="no"
if [ -f "$UPDATE_PATH" ]; then
	SHOW_SPLASH="yes"
else
	for pakz in $PAKZ_PATH; do
		if [ -e "$pakz" ]; then
			SHOW_SPLASH="yes"
			break
		fi
	done
fi
LOGO_PATH="logo.png"
# If the user put a custom logo under /mnt/SDCARD/.media/splash_logo.png, use that instead
if [ -f "$SDCARD_PATH/.media/splash_logo.png" ]; then
	LOGO_PATH="$SDCARD_PATH/.media/splash_logo.png"
fi

if [ "$SHOW_SPLASH" = "yes" ] ; then
	cd $(dirname "$0")/$PLATFORM
	if [ "$DEVICE" = "brick" ]; then
		./show2.elf --mode=daemon --image="$LOGO_PATH" --text="Installing..." --logoheight=144 --fontsize=32 --progress=-1 &
	else
		./show2.elf --mode=daemon --image="$LOGO_PATH" --text="Installing..." --logoheight=128 --progress=-1 &
	fi
	# show2 creates /tmp/show2.fifo only once it is up; a TEXT: written
	# before that lands in a plain file show2 then replaces, so the message
	# never shows. Wait for the fifo (bounded, so a splash that fails to
	# start cannot hold up the boot).
	i=0
	while [ ! -p /tmp/show2.fifo ] && [ $i -lt 50 ]; do
		sleep 0.1
		i=$((i + 1))
	done
fi

boot_stamp "after splash"

# Remove stock loading splash (one-time: skip the sd-card rewrite once gone)
if grep -q '^/usr/trimui/bin/sdl2display /usr/trimui/bin/splash.png &' /mnt/SDCARD/.tmp_update/tg5050.sh; then
	sed -i '/^\/usr\/trimui\/bin\/sdl2display \/usr\/trimui\/bin\/splash.png \&/d' /mnt/SDCARD/.tmp_update/tg5050.sh
fi

echo schedutil > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
echo schedutil > /sys/devices/system/cpu/cpu4/cpufreq/scaling_governor
echo 408000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq
echo 2000000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq
echo 408000 > /sys/devices/system/cpu/cpu4/cpufreq/scaling_min_freq
echo 2160000 > /sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq

# little Cortex-A55 CPU0
echo 1 > /sys/devices/system/cpu/cpu0/online
echo 1 > /sys/devices/system/cpu/cpu1/online

echo 0 > /sys/devices/system/cpu/cpu3/online
echo 0 > /sys/devices/system/cpu/cpu2/online

# big Cortex-A55 CPU4
echo 1 > /sys/devices/system/cpu/cpu4/online

echo 0 > /sys/devices/system/cpu/cpu7/online
echo 0 > /sys/devices/system/cpu/cpu6/online
echo 0 > /sys/devices/system/cpu/cpu5/online

boot_stamp "after cpugov"

# leds_off
echo 0 > /sys/class/led_anim/max_scale

# Disable SSH by default (security hardening)
/etc/init.d/S50sshd stop > /dev/null 2>&1

boot_stamp "before pkg install"

# Shows a line on the install splash. show2 reads /tmp/show2.fifo; a write to a
# fifo with no reader never returns, so write only while show2 is running.
# Fails when nothing was shown.
say() {
	[ -p /tmp/show2.fifo ] && pidof show2.elf > /dev/null 2>&1 && echo "TEXT:$1" > /tmp/show2.fifo
}

# generic NextUI package install
for pakz in $PAKZ_PATH; do
	if [ ! -e "$pakz" ]; then continue; fi
	say "Extracting ${pakz##*/}"
	cd $(dirname "$0")/$PLATFORM

	# Consume the pakz ONLY on successful extraction (as
	# with the MinUI.zip guard below). Unlike MinUI.zip the system boots fine
	# without a pakz, so a corrupt one is renamed .failed instead of kept —
	# keeping the name would re-match the glob and nag on every boot.
	#
	# A post_install.sh left by an interrupted install belongs to another package.
	rm -f "$SDCARD_PATH/post_install.sh"
	if ./unzip -o -d "$SDCARD_PATH" "$pakz" < /dev/null; then
		# Flush the files, then drop the package. It goes before its
		# post_install.sh runs: one that reboots would otherwise repeat forever.
		sync
		rm -f "$pakz"

		# run postinstall if present
		if [ -f $SDCARD_PATH/post_install.sh ]; then
			say "Installing ${pakz##*/}"
			$SDCARD_PATH/post_install.sh
			rm -f $SDCARD_PATH/post_install.sh
		fi
	else
		# A damaged unzip fails on every package: leave them alone.
		if ! ./unzip -v > /dev/null 2>&1 < /dev/null; then
			say "Update tool damaged - reinstall NX Redux"
			sleep 10
			break
		fi
		say "Bad package skipped: ${pakz##*/}"
		mv -f "$pakz" "$pakz.failed"
		sleep 5
	fi
done

boot_stamp "after pkg install"

# install/update
# A FUSE mount (the Smart Pro S card) hides a replaced file that is still open
# as .fuse_hidden* beside it. Nothing else removes them, and with all 10 names
# taken a replace fails as busy, so clear those of earlier boots.
rm -f "$SDCARD_PATH"/.tmp_update/.fuse_hidden* "$SDCARD_PATH"/.tmp_update/*/.fuse_hidden*

# Folders under .system that the zip owns whole: an update deletes them first,
# so files a release no longer ships do not stay behind. osd-<device>, osd-stock
# and the loose files are replaced file by file. User space (/Emus, /Tools,
# /Emus/shared) is never wiped.
WIPE="bin lib cores etc res shared osd shaders licenses dbg paks/MinUI.pak paks/Emus paks/Tools"

card_free_kb() {
	df -Pk "$SDCARD_PATH" 2> /dev/null | awk 'NR == 2 {print $4}'
}

# Prints how many KB the card is short of for this update; 0 when it fits or
# when that cannot be told. A card stores files in whole clusters (128 KB is
# common), so sizes are rounded up to the smallest size du reports for the files
# already there. A file in a wiped folder costs its full size and the wiped
# folders' own size is given back; a file replaced in place costs its growth.
# 4 MB is kept spare.
update_shortfall_kb() {
	listing="$(./unzip -l "$UPDATE_PATH" 2> /dev/null < /dev/null)" || { echo 0; return; }
	free_kb="$(card_free_kb)"
	case "$free_kb" in '' | *[!0-9]*) echo 0; return ;; esac
	wiped_kb=0
	for d in $WIPE; do
		[ -e "$SYSTEM_PATH/$d" ] || continue
		k="$(du -sk "$SYSTEM_PATH/$d" 2> /dev/null | awk '{print $1}')"
		wiped_kb=$((wiped_kb + ${k:-0}))
	done
	fresh=1
	[ -d "$SYSTEM_PATH" ] && fresh=0
	{
		(
			cd "$SDCARD_PATH" || exit 0
			printf '%s\n' "$listing" |
				sed -n 's/^ *[0-9][0-9]*  *[0-9-][0-9-]*  *[0-9:][0-9:]*  *//p' | {
				set --
				while IFS= read -r f; do
					case "$f" in */) continue ;; esac
					[ -f "$f" ] || continue
					set -- "$@" "$f"
					if [ $# -ge 200 ]; then
						du -k "$@" 2> /dev/null
						set --
					fi
				done
				[ $# -gt 0 ] && du -k "$@" 2> /dev/null
			}
		)
		echo "=zip="
		printf '%s\n' "$listing"
	} | awk -v free="$free_kb" -v wiped="$wiped_kb" -v wipe="$WIPE" -v fresh="$fresh" '
		BEGIN { nw = split(wipe, w, " ") }
		!zip && $0 == "=zip=" { zip = 1; if (!cluster) cluster = 128; next }
		!zip {
			kb = $1; p = $0; sub(/^[0-9]+[ \t]+/, "", p)
			old[p] = kb; nold++
			if (kb > 0 && (!cluster || kb < cluster)) cluster = kb
			next
		}
		match($0, /^ *[0-9]+ +[0-9-]+ +[0-9:]+ +/) {
			bytes = $1; p = substr($0, RLENGTH + 1)
			inw = 0
			for (i = 1; i <= nw; i++) if (index(p, ".system/" w[i] "/") == 1) inw = 1
			if (p ~ /\/$/) { if (inw || fresh) need += cluster; next }
			kb = int((bytes + cluster * 1024 - 1) / (cluster * 1024)) * cluster
			if (inw || !(p in old)) need += kb
			else if (kb > old[p]) need += kb - old[p]
		}
		END {
			if (!fresh && !nold) { print 0; exit }
			short = need - wiped + 4096 - free
			print (short > 0 ? short : 0)
		}'
}

INSTALL=no
HAVE_SYSTEM=no
[ -f "$SYSTEM_PATH/paks/MinUI.pak/launch.sh" ] && HAVE_SYSTEM=yes
if [ -f "$UPDATE_PATH" ]; then
	INSTALL=yes
	cd $(dirname "$0")/$PLATFORM
fi

# The checks below run before anything is deleted: a zip that cannot be
# installed must not cost the system already on the card. A skipped update
# leaves that system to boot. show2 does not wrap, so splash messages stay short
# enough for the panel.

# A damaged unzip fails on every zip, so its verdict on this one means nothing:
# leave the zip alone.
if [ "$INSTALL" = yes ] && ! ./unzip -v > /dev/null 2>&1 < /dev/null; then
	say "Update tool damaged - reinstall NX Redux"
	sleep 10
	INSTALL=no
fi

# The zip carries a <platform>-<device> marker file at its top. The other
# platform's build would not start here. A zip without a marker is accepted.
# With a system on the card the zip is set aside, so the message shows once; a
# first install has nothing else to boot and keeps it.
if [ "$INSTALL" = yes ] && ./unzip -l "$UPDATE_PATH" "$OTHER_PLATFORM-*" > /dev/null 2>&1 < /dev/null; then
	say "MinUI.zip is for another device"
	[ "$HAVE_SYSTEM" = yes ] && mv -f "$UPDATE_PATH" "$UPDATE_PATH.failed"
	sleep 10
	INSTALL=no
fi

# Without room for the new files the unpack would stop halfway with the old
# system already deleted. The zip stays and is tried again on each boot, so the
# update goes in by itself once space is freed; this check comes before the slow
# integrity test to keep that retry cheap.
if [ "$INSTALL" = yes ]; then
	# A zip set aside earlier is useless once a new one is here and must not
	# count as used space.
	rm -f "$UPDATE_PATH.failed"
	SHORT_KB="$(update_shortfall_kb)"
	if [ "${SHORT_KB:-0}" -gt 0 ]; then
		say "SD card full - free up $((SHORT_KB / 1024 + 1)) MB"
		sleep 10
		INSTALL=no
	fi
fi

# Test the whole zip before the clean replacement below wipes the running
# system: a truncated MinUI.zip (card pulled mid-copy, an interrupted OTA
# unpack) would leave no .system and nothing to extract, so every boot
# would power off until the zip was re-copied from a computer. With a working
# system on the card, a bad zip is set aside as MinUI.zip.failed and the
# current system boots. A first install has nothing to keep and nothing to
# boot, so it skips the test and keeps the zip (and its error message).
if [ "$INSTALL" = yes ] && [ "$HAVE_SYSTEM" = yes ]; then
	say "Checking MinUI.zip"
	if ! ./unzip -tqq "$UPDATE_PATH" > /dev/null 2>&1 < /dev/null; then
		say "MinUI.zip is corrupt - update skipped"
		mv -f "$UPDATE_PATH" "$UPDATE_PATH.failed"
		sleep 10
		INSTALL=no
	fi
fi

if [ "$INSTALL" = yes ]; then
	if [ -d "$SYSTEM_PATH" ]; then
		say "Updating NX Redux"
	else
		say "Installing NX Redux"
	fi

	for d in $WIPE; do
		rm -rf "${SYSTEM_PATH:?}/${d:?}"
	done
	# device marker files: remove the known set, the zip restores the right one
	rm -f $SDCARD_PATH/tg5040-brick $SDCARD_PATH/tg5040-brickpro $SDCARD_PATH/tg5040-smartpro $SDCARD_PATH/tg5050-smartpros

	# Some boot files are running now, so they are unpacked beside the live ones,
	# flushed and renamed into place one by one: a power cut leaves each old or
	# new, never cut short. Unchanged ones are left alone.
	STAGE="$SDCARD_PATH/.tmp_update.new"
	rm -rf "${STAGE:?}"

	# unzip asks on the console when the card fills up; /dev/null answers it.
	if ./unzip -o "$UPDATE_PATH" -x '.tmp_update/*' -d "$SDCARD_PATH" < /dev/null; then
		# A problem with the boot files does not fail the update: the new system
		# is in place and starts with the old ones too. Any exit code but 0 means
		# the zip has none or some may be cut short, so none are swapped in.
		if ./unzip -o "$UPDATE_PATH" '.tmp_update/*' -d "$STAGE" < /dev/null; then
			sync
			(cd "$STAGE/.tmp_update" && find . -type f) | while IFS= read -r f; do
				f="${f#./}"
				NEW="$STAGE/.tmp_update/$f"
				LIVE="$SDCARD_PATH/.tmp_update/$f"
				[ -s "$NEW" ] || continue
				cmp -s "$NEW" "$LIVE" && continue
				case "$f" in */*) mkdir -p "${LIVE%/*}" ;; esac
				mv -f "$NEW" "$LIVE"
			done
		fi
		rm -rf "${STAGE:?}"
		sync

		# the updated system finishes the install/update
		if [ -f $SYSTEM_PATH/bin/install.sh ]; then
			$SYSTEM_PATH/bin/install.sh
		fi

		# The zip goes last, once the new files are flushed and the one-time steps
		# above have run: a power cut before this repeats the install on the next
		# boot instead of leaving it half done.
		rm -f "$UPDATE_PATH"
		sync
	else
		# The zip stays, so the failure is visible and the next boot tries again.
		FREE_KB="$(card_free_kb)"
		if [ "${FREE_KB:-16384}" -lt 16384 ]; then
			say "Install failed - SD card is full"
		else
			say "Install failed - re-copy MinUI.zip"
		fi
		sleep 10
	fi
fi

LAUNCH_PATH="$SYSTEM_PATH/paks/MinUI.pak/launch.sh"
boot_stamp "after update install"
if [ -f "$LAUNCH_PATH" ] ; then
	"$LAUNCH_PATH"
fi
killall trimui_inputd

poweroff # under no circumstances should stock be allowed to touch this card
while true
do
	echo "Waiting for poweroff."
	sleep 1
done