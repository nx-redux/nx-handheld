#!/bin/sh
# Taken from allwinner/btmanager/config/xradio_bt_init.sh for NX Redux
bt_hciattach="hciattach"
# launch.sh exports it, but not every caller descends from launch.sh
[ -n "$TRIMUI_MODEL" ] || TRIMUI_MODEL=`strings /usr/trimui/bin/MainUI | grep ^Trimui`
DEVICE_NAME="$TRIMUI_MODEL (NX Redux)"

# One start or stop at a time: a start that overlaps a stop finds hci0 still
# there, skips the attach and ends with the radio off. busybox flock has no
# timeout, hence the loop; it gives up after 15 to 20 s (a start takes 9 s), so
# a hung run cannot block a suspend. What stays running is started with 9>&-,
# or it would hold the lock.
# Waiting runs get the lock in any order: each first writes the state it wants
# ($1), and one overruled by a later request ends here.
take_lock() {
	echo "$1" > /tmp/nx_bt_wanted
	# No flock on this firmware: no wait
	command -v flock >/dev/null 2>&1 || return 0
	exec 9>/tmp/nx_bt_init.lock
	lock_count=0
	while ! flock -n 9
	do
		[ $lock_count -lt 150 ] || return
		usleep 100000
		lock_count=$((lock_count + 1))
	done
	bt_wanted=`cat /tmp/nx_bt_wanted`
	# Empty: a later request is just being written, and gets its turn next
	[ -n "$bt_wanted" ] && [ "$bt_wanted" != "$1" ] && exit 0
}

reset_bluetooth_power() {
	echo 0 > /sys/class/rfkill/rfkill0/state;
	sleep 1
	echo 1 > /sys/class/rfkill/rfkill0/state;
	sleep 1
}

# Up to 7 s for a running hciattach to register hci0
wait_hci0() {
	wait_hci0_count=0
	while [ ! -d /sys/class/bluetooth/hci0 ] && [ $wait_hci0_count -lt 70 ]
	do
		usleep 100000
		wait_hci0_count=$((wait_hci0_count + 1))
	done
	[ -d /sys/class/bluetooth/hci0 ]
}

start_hci_attach() {
	h=`ps | grep "$bt_hciattach" | grep -v grep`
	[ -n "$h" ] && {
		# The stock boot's hciattach may still be attaching: use its hci0, and
		# kill it only when none appears (see stop_bt).
		wait_hci0 && return
		killall "$bt_hciattach"
		usleep 500000
	}

	# Raising the BT wake line makes the xradio bluesleep driver stall ~300 ms
	# ("can't wakeup bt device!"), and i2c3 transfers time out meanwhile. On
	# the Brick Pro that bus carries the sticks (polled by trimui_inputd every
	# 16 ms), and a timeout can panic the stock sunxi_i2c_handler, so the
	# device rebooted when Bluetooth came back after a wake. Pause inputd's
	# input threads with its suspend flag (see bin/suspend) around the write,
	# unless the flag is already up.
	paused_input=
	if [ ! -e /tmp/system_suspend ]; then
		touch /tmp/system_suspend
		paused_input=1
		# inputd re-checks the flag every ~16 ms; let an in-flight read finish
		usleep 100000
	fi
	echo 1 > /proc/bluetooth/sleep/btwrite
	# A suspend that started meanwhile needs the flag, and removes it itself
	[ -n "$paused_input" ] && [ ! -e /tmp/nx_suspending ] && rm -f /tmp/system_suspend
	reset_bluetooth_power

	"$bt_hciattach" -n ttyS1 xradio >/dev/null 2>&1 9>&- &

	wait_hci0_count=0
	while true
	do
		[ -d /sys/class/bluetooth/hci0 ] && break
		usleep 100000
		wait_hci0_count=$((wait_hci0_count + 1))
		[ $wait_hci0_count -eq 70 ] && {
			echo "bring up hci0 failed"
			exit 1
		}
	done
}

start_bt() {
	rfkill.elf unblock bluetooth

	if [ -d "/sys/class/bluetooth/hci0" ];then
		echo "Bluetooth init has been completed!!"
	else
		start_hci_attach
	fi
	
	# Start bluetooth daemon if not running
    d=`ps | grep bluetoothd | grep -v grep`
	[ -z "$d" ] && {
		/etc/bluetooth/bluetoothd start 9>&-
		sleep 1
    }

	a=`ps | grep bluealsa | grep -v grep`
	[ -z "$a" ] && {
		bluealsa -p a2dp-source 9>&- &
		sleep 1
    }

	# Also with bluealsa already running: a re-attached adapter may be off
	bluetoothctl power on 2>/dev/null

	# Set discoverable and pairable
	bluetoothctl discoverable on 2>/dev/null
	bluetoothctl pairable on 2>/dev/null

	# Set default agent for automatic pairing (no input/output)
	bluetoothctl agent NoInputNoOutput 2>/dev/null
	bluetoothctl default-agent 2>/dev/null

	# Set adapter name
	bluetoothctl system-alias "$DEVICE_NAME" 2>/dev/null
}

stop_bt() {
	# stop bluealsa
	killall bluealsa 2>/dev/null

	# Stop bluetooth service
	d=`ps | grep bluetoothd | grep -v grep`
	[ -n "$d" ] && {
		# stop bluetoothctl
		bluetoothctl power off 2>/dev/null
		bluetoothctl pairable off 2>/dev/null
		killall bluetoothctl 2>/dev/null
		killall bluetoothd
		sleep 1
	}

	# The stock S80hciattach starts hciattach at every boot, Bluetooth on or off, and launch.sh's stop lands while
	# it is still attaching (~10 s in). Killing it before hci0 is registered and opened frees the hci_uart under the
	# tty close (Oops in hci_uart_flush, then a panic or a watchdog reset): let it register hci0 first (the start
	# path's 7 s), so the down below serialises with its open and the kill comes after.
	h=`ps | grep "$bt_hciattach" | grep -v grep`
	[ -n "$h" ] && wait_hci0

	hciconfig hci0 down
	t=`ps | grep hcidump | grep -v grep`
	[ -n "$t" ] && {
		killall hcidump
	}

	h=`ps | grep "$bt_hciattach" | grep -v grep`
	[ -n "$h" ] && {
		killall "$bt_hciattach"
		usleep 500000
	}
	echo 0 > /proc/bluetooth/sleep/btwrite
	echo 0 > /sys/class/rfkill/rfkill0/state;
	echo "stop bluetoothd and hciattach"
}

case "$1" in
	start)
		take_lock start
		start_bt
		;;
	stop)
		take_lock stop
		stop_bt
		;;
	restart)
		take_lock start
		stop_bt
		sleep 0.5
		start_bt
		;;
  *)
		echo "Usage: $0 {start|stop|restart}"
		exit 1
		;;
esac