#!/bin/sh
# Refreshes the status file of EVERY tile, not only this one's. The daemon runs
# each widget's "update" in turn on the loop that also reads the buttons, about
# every second while the panel is open and every 6 s while it is hidden, and
# reads a widget's status file also when its "update" is empty. So the other
# config.json files leave it empty, and this one, the first with a status file
# in every osdlayout.json, does the round.
# Started this often: use shell built-ins, not cat, cut, awk or grep.
OSD=/tmp/trimui_osd
OSDCTL="/mnt/SDCARD/.system/bin/osdctl"

for dir in toggle_screenshot toggle_screenrecord toggle_mute toggle_rumble \
	toggle_wifi toggle_bt toggle_led toggle_temperature toggle_cpu toggle_dmem \
	slider_backlight; do
	[ -d $OSD/$dir ] || mkdir -p $OSD/$dir
done

# First line of a file into $line, empty when it can't be read
read_line() {
	line=
	{ IFS= read -r line < "$1"; } 2>/dev/null
}

# Capture daemons: the pid file outlives a killed one, and the number can then
# be another program's, so the name has to match (cut to 15 characters by the
# kernel). Keep in step with the two set.sh.
capture_status() { # pid file, name
	status=0
	read_line "$1"
	if [ -n "$line" ]; then
		read_line "/proc/$line/comm"
		[ "$line" = "$2" ] && status=1
	fi
}
capture_status /tmp/screenshot.pid screenshot.elf
echo $status > $OSD/toggle_screenshot/status
capture_status /tmp/screenrecorder.pid screenrecorder.
echo $status > $OSD/toggle_screenrecord/status

# Values kept in libmsettings shared memory: brightness, mute, rumble and, on
# the Smart Pro S only, the fan speed
set -- $(LD_LIBRARY_PATH="/mnt/SDCARD/.system/lib:/usr/trimui/lib:$LD_LIBRARY_PATH" $OSDCTL get tiles)
echo "$1/10" > $OSD/slider_backlight/status
echo "${2:-0}" > $OSD/toggle_mute/status
echo "${3:-1}" > $OSD/toggle_rumble/status
if [ -n "$4" ]; then
	# Same steps as speed_to_fan_level in the fan widget's set.sh
	case $4 in
	-3 | -2 | -1) level=-1 ;;
	0) level=0 ;;
	*)
		if [ "$4" -le 17 ]; then level=1
		elif [ "$4" -le 33 ]; then level=2
		elif [ "$4" -le 50 ]; then level=3
		elif [ "$4" -le 67 ]; then level=4
		elif [ "$4" -le 83 ]; then level=5
		else level=6
		fi
		;;
	esac
	[ -d $OSD/stepper_fanlevel ] || mkdir -p $OSD/stepper_fanlevel
	echo $level > $OSD/stepper_fanlevel/status
fi

status=0
case "$(ip link show wlan0 2>/dev/null)" in *UP*) status=1 ;; esac
echo $status > $OSD/toggle_wifi/status

status=0
case "$(hcitool dev 2>/dev/null)" in *hci0*) status=1 ;; esac
# The radio takes seconds to come up. After a tap show the state it asked for
# (set.sh leaves it with the uptime until which it counts) until the radio
# agrees, or until it had long enough: a start that failed has to read as off.
# It also agrees just after a tap that reversed one still being carried out, and
# then changes twice: so not while bt_init.sh holds its lock (none on the Smart
# Pro S).
read_line $OSD/toggle_bt/switching
if [ -n "$line" ]; then
	wanted=${line%% *}
	until=${line#* }
	IFS='. ' read -r now _ < /proc/uptime
	if [ "$now" -ge "$until" ]; then
		rm -f $OSD/toggle_bt/switching
	elif [ "$status" != "$wanted" ]; then
		status=$wanted
	elif [ ! -e /tmp/nx_bt_init.lock ] || flock -n /tmp/nx_bt_init.lock true 2>/dev/null; then
		rm -f $OSD/toggle_bt/switching
	fi
fi
echo $status > $OSD/toggle_bt/status

# The Bricks have one brightness node per zone, and max_scale is the top bar
# alone. Keep the model test and the "on" test in step with toggle_led/set.sh.
LED_DIR="/sys/class/led_anim"
nodes="$LED_DIR/max_scale"
{ IFS=, read -r width _ < /sys/class/graphics/fb0/virtual_size; } 2>/dev/null
if [ -e "$LED_DIR/max_scale_rear" ] || [ "$width" = "1024" ]; then
	nodes="$nodes $LED_DIR/max_scale_lr $LED_DIR/max_scale_f1f2 $LED_DIR/max_scale_rear"
	[ -e /tmp/leds_disabled ] && nodes=
fi
status=0
for node in $nodes; do
	read_line $node
	[ "$line" != "0" ] && [ -n "$line" ] && status=1
done
echo $status > $OSD/toggle_led/status

# SoC temperature: the hottest CPU/GPU thermal zone, picked by type since the
# devices name them differently (Brick: cpu_/gpu_thermal_zone; Smart Pro S:
# cpul_/cpub_/gpu_thermal_zone). The battery sensor stays near room temperature
# while the SoC runs hot enough to throttle, so it is used only when no CPU/GPU
# zone exists.
soc=0
battery=0
for zone in /sys/class/thermal/thermal_zone*; do
	read_line "$zone/temp"
	temp=$line
	# not a number: a zone that can't be read. It must not reach $(( )), where
	# it would end the script.
	case "$temp" in '' | *[!0-9-]*) continue ;; esac
	read_line "$zone/type"
	case "$line" in
	cpu* | gpu*) [ "$temp" -gt "$soc" ] && soc=$temp ;;
	*battery*) battery=$temp ;;
	esac
done
[ "$soc" -gt 0 ] || soc=$battery
printf '%s' "$((soc / 1000)).$((soc % 1000 / 100))" > $OSD/toggle_temperature/temperature

read_line /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq
case "$line" in
*[!0-9]*) ;;
*) printf '%s' "$((line / 1000))" > $OSD/toggle_cpu/curfreq ;;
esac

# Used memory in MB
total=0
available=0
while read -r key value _; do
	case $key in
	MemTotal:) total=$value ;;
	MemAvailable:) available=$value; break ;;
	esac
done < /proc/meminfo
printf '%s' "$(((total - available) / 1024))M" > $OSD/toggle_dmem/status
