#!/bin/sh

export PLATFORM="tg5040"
export SDCARD_PATH="/mnt/SDCARD"
export BIOS_PATH="$SDCARD_PATH/Bios"
export ROMS_PATH="$SDCARD_PATH/Roms"
export SAVES_PATH="$SDCARD_PATH/Saves"
export CHEATS_PATH="$SDCARD_PATH/Cheats"
export SYSTEM_PATH="$SDCARD_PATH/.system"
export CORES_PATH="$SYSTEM_PATH/cores"
export USERDATA_PATH="$SDCARD_PATH/.userdata/$PLATFORM"
export SHARED_USERDATA_PATH="$SDCARD_PATH/.userdata/shared"
export LOGS_PATH="$USERDATA_PATH/logs"
export DATETIME_PATH="$SHARED_USERDATA_PATH/datetime.txt"
export SHARED_SYSTEM_PATH="$SDCARD_PATH/.system/shared"
export HOME="$USERDATA_PATH"

# Keep kernel messages off the 115200-baud serial console (dmesg still records them).
# At loglevel 8 the xradio Wi-Fi join burst stalls the Brick Pro's I2C stick polling,
# and the stock sunxi_i2c timeout path then panics.
echo "0 7 1 7" > /proc/sys/kernel/printk 2>/dev/null

#######################################

if [ -f "/tmp/poweroff" ]; then
	poweroff_next
	exit 0
fi
if [ -f "/tmp/reboot" ]; then
	reboot_next
	exit 0
fi

#######################################

mkdir -p "$BIOS_PATH"
mkdir -p "$ROMS_PATH"
mkdir -p "$SAVES_PATH"
mkdir -p "$CHEATS_PATH"
mkdir -p "$USERDATA_PATH"
mkdir -p "$SHARED_USERDATA_PATH/.minui"
if [ ! -f "$SHARED_USERDATA_PATH/scraper.env" ]; then
	cat > "$SHARED_USERDATA_PATH/scraper.env" <<'EOF'
# Artwork Manager credentials (also editable in Artwork Manager > Settings)
SCREENSCRAPER_USER=
SCREENSCRAPER_PASSWORD=
STEAMGRIDDB_API_KEY=
EOF
fi

# boot.sh exports it already; an older boot.sh does not
[ -n "$TRIMUI_MODEL" ] || TRIMUI_MODEL=`strings /usr/trimui/bin/MainUI | grep ^Trimui`
export TRIMUI_MODEL
if [ "$TRIMUI_MODEL" = "Trimui Brick" ]; then
	export DEVICE="brick"
elif [ "$TRIMUI_MODEL" = "Trimui Brick Pro" ]; then
	export DEVICE="brickpro"
else
	export DEVICE="smartpro"
fi

export IS_NEXT="yes"

#######################################

#PD11 pull high for VCC-5v
echo 107 > /sys/class/gpio/export
echo -n out > /sys/class/gpio/gpio107/direction
echo -n 1 > /sys/class/gpio/gpio107/value

#rumble motor PH3
echo 227 > /sys/class/gpio/export
echo -n out > /sys/class/gpio/gpio227/direction
echo -n 0 > /sys/class/gpio/gpio227/value

if [ "$TRIMUI_MODEL" = "Trimui Smart Pro" ]; then
	#Left/Right Pad PD14/PD18
	echo 110 > /sys/class/gpio/export
	echo -n out > /sys/class/gpio/gpio110/direction
	echo -n 1 > /sys/class/gpio/gpio110/value

	echo 114 > /sys/class/gpio/export
	echo -n out > /sys/class/gpio/gpio114/direction
	echo -n 1 > /sys/class/gpio/gpio114/value
fi

#DIP Switch PH19
echo 243 > /sys/class/gpio/export
echo -n in > /sys/class/gpio/gpio243/direction

# OpenWrt's logd is already running from S12log; only start busybox syslogd as fallback
pidof logd > /dev/null 2>&1 || syslogd -S

#######################################

export LD_LIBRARY_PATH=$SYSTEM_PATH/lib:$SHARED_SYSTEM_PATH/lib:/usr/trimui/lib:$LD_LIBRARY_PATH
export PATH=$SYSTEM_PATH/bin:$SHARED_SYSTEM_PATH/bin:$PATH


# leds_off
echo 0 > /sys/class/led_anim/max_scale
if [ "$DEVICE" = "brick" ] || [ "$DEVICE" = "brickpro" ]; then
	echo 0 > /sys/class/led_anim/max_scale_lr
	echo 0 > /sys/class/led_anim/max_scale_f1f2
fi
if [ "$DEVICE" = "brickpro" ]; then
	# Brick Pro's fifth zone (triggers)
	echo 0 > /sys/class/led_anim/max_scale_rear
fi

# start the device's own stock gpio input daemon, by absolute path: Smart Pro
# and Brick wire their buttons differently, so a single vendored inputd can't
# serve both. The tg5040
# OSD trigger is keymon's MENU long-press, which the stock inputd fully covers.
/usr/trimui/bin/trimui_inputd &

echo schedutil > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
echo 408000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq
echo 1008000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq

keymon.elf &

# Overlay-mount the SD card's OSD tree onto /usr/trimui/osd — the SD card is
# the source of truth for the OSD (daemon binary, assets, toast scripts,
# every widget). trimui_osdd has /usr/trimui/osd hardcoded in the
# closed-source binary, so it can't read from the SD card directly. tg5050
# overlay-mounts the SD tree itself as the lower layer, but tg5040's kernel
# 4.9 overlayfs rejects the exFAT SD card outright ("filesystem on '...' not
# supported" — its exfat driver's dentry revalidation isn't supported by
# overlayfs). So here the assembled
# tree (~1MB, no font) is staged into tmpfs first and the overlay is built
# from that staging copy instead of straight off the SD card. The copy lands
# in RAM, never on the rootfs, so rootfs writes stay at zero; SD edits take
# effect next boot via re-staging. Stock-only files the SD tree doesn't ship
# (regular.ttf, the 16MB CJK font) show through from the rootfs layer
# underneath.

# /etc writes below (bt/wifi init scripts) still need a writable rootfs
mount -o remount,rw /

OSD_DST="/usr/trimui/osd"
OSD_SRC="$SYSTEM_PATH/osd"
# The daemon binary and its resolution-locked assets (bg.png, block*.png:
# 1024x768/124px grid on Brick vs 1280x720/120px grid on Smart Pro) are
# model-specific and firmware builds are NOT interchangeable, so they live in
# an osd-$DEVICE layer stacked above the shared tree. No layer shipped for
# this model -> leave the firmware's OSD alone: the shared widgets alone have
# no daemon, no bg.png and no osdlayout.json, which would leave the OSD dead
# instead of merely un-themed. On staging or mount failure the daemon below
# still starts from whatever the rootfs holds; the marker records the
# failure for diagnosis.
OSD_SRC_MODEL="$SYSTEM_PATH/osd-$DEVICE"
if [ -d "$OSD_SRC_MODEL" ] && ! grep -q " $OSD_DST " /proc/mounts; then
	OSD_STAGE="/tmp/nx_osd"
	rm -rf "$OSD_STAGE"
	mkdir -p "$OSD_STAGE"
	if cp -r "$OSD_SRC/." "$OSD_STAGE/" && cp -r "$OSD_SRC_MODEL/." "$OSD_STAGE/"; then
		chmod +x "$OSD_STAGE/trimui_osdd" "$OSD_STAGE/trimui_osdd.xbox" "$OSD_STAGE"/*.sh \
			"$OSD_STAGE"/widgets/*/*.sh 2> /dev/null
		# Recolour the daemon's active slider / toast frame images in the
		# staged copy to the theme's primary accent (no-op for the default
		# theme; the white focus ring is left as shipped). Must run before
		# trimui_osdd loads its images.
		"$SYSTEM_PATH/bin/osdmusic.elf" --tint-osd "$OSD_STAGE" "$OSD_STAGE" 2> /dev/null
		mount -t overlay overlay \
			-o ro,lowerdir="$OSD_STAGE:$OSD_DST" "$OSD_DST" \
			|| touch /tmp/nx_osd_mount_failed
	else
		touch /tmp/nx_osd_mount_failed
	fi
fi # end osd overlay mount

# The boot-time settings, read in one pass with the shell's own read loop: each
# nextval.elf | sed pair costs ~60 ms. Must give what nextval.elf prints: 0 for
# a missing or empty key; of a repeated key, the first line for the radios and
# the last one for the rest (config.c).
nx_read_boot_settings() {
	buttonlayout=0
	sshonboot=0
	wifion=
	bluetoothon=
	[ -f "$SHARED_USERDATA_PATH/minuisettings.txt" ] && while IFS= read -r line || [ -n "$line" ]; do
		case "$line" in
		buttonlayout=[0-9]*)
			val="${line#*=}"
			if [ "${val%%[!0-9]*}" -eq 1 ]; then buttonlayout=1; else buttonlayout=0; fi
			;;
		wifi=[0-9]* | bluetooth=[0-9]* | sshOnBoot=[0-9]*)
			val="${line#*=}"
			if [ "${val%%[!0-9]*}" -eq 0 ]; then val=0; else val=1; fi
			case "$line" in
			wifi=*) wifion="${wifion:-$val}" ;;
			bluetooth=*) bluetoothon="${bluetoothon:-$val}" ;;
			*) sshonboot="$val" ;;
			esac
			;;
		esac
	done < "$SHARED_USERDATA_PATH/minuisettings.txt"
	wifion="${wifion:-0}"
	bluetoothon="${bluetoothon:-0}"
}
# nextval writes the file when there is none: the OSD's radio toggles save only into an existing one
[ -f "$SHARED_USERDATA_PATH/minuisettings.txt" ] || nextval.elf wifi > /dev/null
nx_read_boot_settings

# Start OSD overlay daemon (system-wide quick menu). Settings > System >
# Button layout = Xbox needs the daemon's OK/cancel buttons swapped; that is
# a separately patched copy (scripts/patch-osdd-layout.sh), picked here at
# boot — the setting applies after a restart, like everywhere else.
OSDD=trimui_osdd
if [ "$buttonlayout" = "1" ] && [ -x "$OSD_DST/trimui_osdd.xbox" ]; then
	OSDD=trimui_osdd.xbox
fi
if [ -x "$OSD_DST/$OSDD" ]; then
	# libosdwait.so (workspace/all/osdwait) interposes the daemon's SDL_WaitEvent:
	# with no SDL window to block on, SDL 2.30 polls every 1 ms (~920 wakeups/s,
	# ~4.5% of a core while the panel is hidden and idle); the shim polls every
	# 20 ms while hidden and 1 ms while shown. Bare start if the library is absent.
	OSDWAIT="$SYSTEM_PATH/lib/libosdwait.so"
	if [ -f "$OSDWAIT" ]; then
		cd "$OSD_DST" && LD_PRELOAD="$OSDWAIT" ./$OSDD &
	else
		cd "$OSD_DST" && ./$OSDD &
	fi
fi
cd "$SYSTEM_PATH/bin"

# Ensure .asoundrc is clean at boot — /etc/asound.conf handles speaker routing.
# audiomon will write .asoundrc when USB/BT devices connect.
rm -f $USERDATA_PATH/.asoundrc /tmp/nx_audio_sink
audiomon.elf &
# Debug logging (Developer setting). App/game logs are redirected by every
# pak's launch.sh through $LOGS_PATH. When the setting is off, point that at
# tmpfs (wiped before every launch) so nothing lands on the SD card; when on,
# keep the persistent .userdata/<plat>/logs directory. Re-evaluated before
# each launch so toggling it in Settings applies without a reboot.
# The setting is read with the shell's own read loop, not nextval.elf | sed:
# this runs right before every launch, and the two processes cost ~60 ms.
nx_update_logs_path() {
	dbglog=0
	[ -f "$SHARED_USERDATA_PATH/minuisettings.txt" ] && while IFS= read -r line; do
		case "$line" in debugLogging=*) dbglog="${line#debugLogging=}" ;; esac
	done < "$SHARED_USERDATA_PATH/minuisettings.txt"
	if [ "$dbglog" = "1" ]; then
		export NX_DEBUG_LOGGING=1
		export LOGS_PATH="$USERDATA_PATH/logs"
		[ -e /tmp/nx-logs ] && rm -rf /tmp/nx-logs
	else
		export NX_DEBUG_LOGGING=0
		export LOGS_PATH="/tmp/nx-logs"
		rm -rf "$LOGS_PATH"
	fi
	[ -d "$LOGS_PATH" ] || mkdir -p "$LOGS_PATH"
}
nx_update_logs_path
# musicplayerd runs for the whole session, so its log cannot live in the
# per-launch tmpfs dir (the wipe would unlink its open file); when debug
# logging is off it goes to /dev/null instead.
MPD_LOG=/dev/null
[ "$NX_DEBUG_LOGGING" = "1" ] && MPD_LOG="$LOGS_PATH/music-playerd.txt"
musicplayerd.elf </dev/null >> "$MPD_LOG" 2>&1 &

# Boot-time radio/ssh init below is backgrounded; the launcher runs the CPU at
# full range until all of it has exited, polling this marker (20 s fallback —
# see workspace/all/nextui/cpu_policy.h). /tmp is tmpfs, so the marker never
# outlives a boot; the rm is belt and braces. A relaunch after a game or tool
# finds the marker present and caps at its first frame.
BOOT_DONE_MARKER=/tmp/nx_boot_done
rm -f "$BOOT_DONE_MARKER"
BOOT_JOBS=""

# BT handling
# NOTE: On tg5040 (xradio combo chip), running bluetoothd+hciattach degrades
# WiFi throughput from ~330 KB/s to ~2 KB/s due to coexistence interference.
# Only start BT when the user has it enabled.
cmp -s $SYSTEM_PATH/etc/bluetooth/bt_init.sh /etc/bluetooth/bt_init.sh ||
	cp -f $SYSTEM_PATH/etc/bluetooth/bt_init.sh /etc/bluetooth/bt_init.sh
if [ "$bluetoothon" -eq 1 ]; then
	/etc/bluetooth/bt_init.sh start > /dev/null 2>&1 &
else
	/etc/bluetooth/bt_init.sh stop > /dev/null 2>&1 &
fi
BOOT_JOBS="$BOOT_JOBS $!"

# wifi handling
# on by default, disable based on systemval setting
cmp -s $SYSTEM_PATH/etc/wifi/wifi_init.sh /etc/wifi/wifi_init.sh ||
	cp -f $SYSTEM_PATH/etc/wifi/wifi_init.sh /etc/wifi/wifi_init.sh
if [ "$wifion" -eq 0 ]; then
	/etc/wifi/wifi_init.sh stop > /dev/null 2>&1 &
else 
	/etc/wifi/wifi_init.sh start > /dev/null 2>&1 &
fi
BOOT_JOBS="$BOOT_JOBS $!"

# SSH handling - developer setting
if [ "$sshonboot" -eq 1 ]; then
	/etc/init.d/sshd start > /dev/null 2>&1 &
	BOOT_JOBS="$BOOT_JOBS $!"
fi

# Stop unused stock TinaLinux MtpDaemon (NX Redux uses usblink alongside adbd;
# adbd stays running at ~260 kB RSS so USB adb and usblink remain ready).
if [ -x /etc/init.d/mtp ]; then
	/etc/init.d/mtp stop > /dev/null 2>&1 &
fi

# Touch the marker once every boot job above has exited (kill -0 = alive).
(
	for p in $BOOT_JOBS; do
		while kill -0 $p 2>/dev/null; do sleep 0.2; done
	done
	touch "$BOOT_DONE_MARKER"
) > /dev/null 2>&1 &

#######################################

AUTO_PATH=$USERDATA_PATH/auto.sh
if [ -f "$AUTO_PATH" ]; then
	"$AUTO_PATH"
fi

cd $(dirname "$0")

#######################################

# kill show2.elf if running
killall -9 show2.elf > /dev/null 2>&1

EXEC_PATH="/tmp/nextui_exec"
NEXT_PATH="/tmp/next"
touch "$EXEC_PATH"
# A launcher that cannot start would loop for ever on a black screen: after 10
# quick exits in a row with nothing to run, power off below.
QUICK_EXITS=0
while [ -f $EXEC_PATH ]; do
	CMD=
	# whole seconds only: a decimal in $(( )) ends the script
	IFS='. ' read -r START_S _ < /proc/uptime
	nx_update_logs_path
	nextui.elf &> "$LOGS_PATH/nextui.txt"

	if [ -f $NEXT_PATH ]; then
		CMD=`cat $NEXT_PATH`
		nx_update_logs_path
		# The launcher may be sitting at its 600 MHz idle cap (nextui/
		# cpu_policy.h); hand every pak the boot-default range instead, the
		# same state the restore block below leaves. Paks own their clocks
		# from here (minarch, DC/N64/NDS/PSP, PortMaster all set their own).
		echo schedutil > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null
		echo 408000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq 2>/dev/null
		echo 1008000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq 2>/dev/null
		eval "$CMD"
		rm -f $NEXT_PATH
		# Restore CPU state (games/tools may change governor and freq)
		echo schedutil > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null
		echo 408000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_min_freq 2>/dev/null
		echo 1008000 > /sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq 2>/dev/null
	fi

	if [ -f "/tmp/poweroff" ]; then
		musicplayerctl.elf shutdown >/dev/null 2>&1 || true
		poweroff_next
		exit 0
	fi
	if [ -f "/tmp/reboot" ]; then
		musicplayerctl.elf shutdown >/dev/null 2>&1 || true
		reboot_next
		exit 0
	fi

	IFS='. ' read -r END_S _ < /proc/uptime
	if [ -n "$CMD" ] || [ ! -f $EXEC_PATH ] || [ $((END_S - START_S)) -ge 3 ]; then
		QUICK_EXITS=0
	else
		QUICK_EXITS=$((QUICK_EXITS + 1))
		[ $QUICK_EXITS -lt 10 ] || break
		sleep 1
	fi
done

musicplayerctl.elf shutdown >/dev/null 2>&1 || true
poweroff_next # just in case
