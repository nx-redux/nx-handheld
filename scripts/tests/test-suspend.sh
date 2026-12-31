#!/usr/bin/env bash
# Host test for each platform's bin/suspend and wifi_init.sh, tg5040's bt_init.sh and
# its reboot_next, run against fake system commands.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SYS="$ROOT/skeleton/SYSTEM"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
check() { local what="$1"; shift; if "$@"; then echo "PASS: $what"; else echo "FAIL: $what"; FAILS=$((FAILS+1)); fi; }

mkdir "$TMP/bin"
for cmd in alsactl rfkill.elf wpa_cli ip; do
  printf '#!/bin/sh\nexit 0\n' > "$TMP/bin/$cmd"
done
printf '#!/bin/sh\necho "$0 $*" | sed "s#.*/##" >> "$CASE/bt"\n[ "$*" != wpa_supplicant ] || rm -f "$CASE/wpa"\n' | tee "$TMP/bin/killall" > "$TMP/bin/bluetoothctl"
# only bluetoothd runs, so suspend stops and starts Bluetooth and leaves Wi-Fi alone;
# with WIFI_UP it finds wpa_supplicant as well
printf '#!/bin/sh\n[ "$1" = bluetoothd ] || [ "$1" = "${WIFI_UP:+wpa_supplicant}" ]\n' > "$TMP/bin/pgrep"
printf '#!/bin/sh\n[ -z "${BT_DOWN:-}" ] || exit 0\necho "1 bluetoothd"; echo "2 bluealsa"; [ -z "${ATTACHING:-}" ] || echo "3 hciattach"\n' > "$TMP/bin/ps"
# every reading of the clock is $STEP seconds after the last one
cat > "$TMP/bin/date" <<'SHIM'
#!/bin/sh
now=$(($(cat "$CASE/now") + STEP)); echo $now | tee "$CASE/now"
SHIM
# 3 s is the wait before a retry; with TERM_ON_RETRY it ends the suspend script there
cat > "$TMP/bin/sleep" <<'SHIM'
#!/bin/sh
if [ "$1" != 3 ]; then
	# the first settle wait is when a late bt_init.sh removes the flag
	[ -z "${FLAG_LOST_ONCE:-}" ] || [ -e "$CASE/lost" ] || { rm -f "$CASE/tmp/system_suspend"; touch "$CASE/lost"; }
	exit 0
fi
echo retry >> "$CASE/calls"
[ -e "$CASE/tmp/nx_suspending" ] && echo marked >> "$CASE/calls"
[ -z "${TERM_ON_RETRY:-}" ] || kill -TERM $PPID
SHIM
printf '#!/bin/sh\necho "poweroff_next $*" >> "$CASE/calls"\n[ -z "${NEXT_FAILS:-}" ]\n' > "$TMP/bin/poweroff_next"
printf '#!/bin/sh\necho "busybox $*" >> "$CASE/calls"\n' > "$TMP/bin/busybox"
# a suspend starts while bt_init.sh is pausing the sticks, before it writes btwrite
cat > "$TMP/bin/usleep" <<'SHIM'
#!/bin/sh
# with REAL_WAIT it takes some time, or the 150 looks at the lock are over before the stop is
[ -z "${REAL_WAIT:-}" ] || /bin/sleep 0.02
# with LAST_IN_LINE a run that waits for the lock looks again only after the others
if [ -n "${LAST_IN_LINE:-}" ]; then
	touch "$CASE/waiting"
	for _ in $(seq 100); do [ -e "$CASE/others_done" ] && break; /bin/sleep 0.1; done
fi
[ -z "${SUSPEND_MEANWHILE:-}" ] || [ -e "$CASE/proc/bluetooth/sleep/btwrite" ] || touch "$CASE/tmp/nx_suspending" "$CASE/tmp/system_suspend"
# an attach that was already running registers hci0 at the third wait
[ "${ATTACHING:-}" = works ] || exit 0
echo >> "$CASE/waits"; [ "$(grep -c '' "$CASE/waits")" -lt 3 ] || mkdir -p "$CASE/sys/class/bluetooth/hci0"
SHIM
# macOS has no flock: the same lock, on the descriptor the script opened
cat > "$TMP/bin/flock" <<'SHIM'
#!/usr/bin/perl
use Fcntl ':flock';
die "flock -n FD only" unless @ARGV == 2 && $ARGV[0] eq "-n";
open(my $f, ">&=", $ARGV[1]) or die "fd $ARGV[1]: $!";
exit(flock($f, LOCK_EX | LOCK_NB) ? 0 : 1);
SHIM
# the programs that stay running say so when they were given the lock's descriptor
# (in a subshell: a closed one ends dash)
HOLDS='( : >&9 ) 2>/dev/null && echo "${0##*/}" >> "$CASE/holds"'
printf '#!/bin/sh\n%s\necho hciattach >> "$CASE/bt"\nmkdir -p "$CASE/sys/class/bluetooth/hci0"\n' "$HOLDS" > "$TMP/bin/hciattach"
printf '#!/bin/sh\n%s\necho bluealsa >> "$CASE/bt"\n' "$HOLDS" | tee "$TMP/bin/bluealsa" > "$TMP/bluetoothd"
# with SLOW_STOP a stop spends a while here, near its end
cat > "$TMP/bin/hciconfig" <<'SHIM'
#!/bin/sh
[ -n "${SLOW_STOP:-}" ] || exit 0
touch "$CASE/stopping"; /bin/sleep 0.5; echo "hciconfig $*" >> "$CASE/bt"
SHIM
# Wi-Fi: $CASE/wpa is there while wpa_supplicant runs. With OFF_MEANWHILE a "stop"
# lands while it is being started: on tg5040 before the stock init script has
# registered it, on tg5050 just after it came up.
printf '#!/bin/sh\necho aic8800_fdrv\n' > "$TMP/bin/lsmod"
printf '#!/bin/sh\n[ -e "$CASE/wpa" ]\n' > "$TMP/bin/pidof"
printf '#!/bin/sh\necho udhcpc >> "$CASE/calls"\n' > "$TMP/bin/udhcpc"
cat > "$TMP/off_meanwhile" <<'SHIM'
#!/bin/sh
[ -n "${OFF_MEANWHILE:-}" ] && [ ! -e "$CASE/off" ] || exit 0
touch "$CASE/off"; sh "$SCRIPT" stop
SHIM
cat > "$TMP/bin/wpa_supplicant" <<'SHIM'
#!/bin/sh
touch "$CASE/wpa"; "${0%/bin/*}/off_meanwhile"
SHIM
cat > "$TMP/init_wpa" <<SHIM
#!/bin/sh
[ "\$1" = start ] || { rm -f "\$CASE/wpa"; exit 0; }
"$TMP/off_meanwhile"; touch "\$CASE/wpa"
SHIM
chmod +x "$TMP/bin/"* "$TMP/bluetoothd" "$TMP/off_meanwhile" "$TMP/init_wpa"

N=0
begin() { # each case gets its own /tmp, /sys, /proc and /etc
  N=$((N+1)); export CASE="$TMP/case$N" STEP=0
  mkdir -p "$CASE/tmp" "$CASE/sys/class/rfkill/rfkill0" "$CASE/proc/bluetooth/sleep" "$CASE/etc/bluetooth" "$CASE/etc/wifi" "$CASE/etc/init.d" "$CASE/sys/class/net/wlan0"
  cp "$TMP/bluetoothd" "$CASE/etc/bluetooth/"; cp "$TMP/init_wpa" "$CASE/etc/init.d/wpa_supplicant"
  echo 0 > "$CASE/now"; touch "$CASE/calls"
}
run() { # script, args... ($CASE/sys/power is missing: every "echo mem" fails)
  # Ubuntu's sh has no pipefail; the scripts it is run on have no pipelines that need it
  # the wake work runs in the background: $CASE/woke says when it is done
  # each run has its own copy: two can be under way at once
  SCRIPT="$(mktemp "$CASE/script.XXXXXX")"; export SCRIPT
  sed -E "s#^set -uo pipefail#set -u#; s#(^|[^A-Za-z0-9_])/(tmp|sys|proc|etc|mnt)/#\1$CASE/\2/#g; s#^after &\$#{ after; touch $CASE/woke; } \&#" "$1" > "$SCRIPT"
  shift
  PATH="$TMP/bin:$PATH" TRIMUI_MODEL=test sh "$SCRIPT" "$@" >> "$CASE/out" 2>&1
}
retries() { grep -c retry "$CASE/calls"; }

begin; STEP=10
run "$SYS/tg5050/bin/suspend"; rc=$?
check "tg5050: a long sleep that returned an error is not repeated" [ "$rc $(retries)" = "0 0" ]
begin
run "$SYS/tg5050/bin/suspend"; rc=$?
failed_after_retries() { [ "$rc" != 0 ] && [ "$(retries)" = 5 ]; } # the failing write's status differs between shells
check "tg5050: a sleep that failed at once is retried, then reported" failed_after_retries

# The fake Bluetooth start raises the flag, as the real one does, and lets the
# suspend script end first.
begin; STEP=10
cat > "$CASE/etc/bluetooth/bt_init.sh" <<'SHIM'
#!/bin/sh
if [ "$1" = stop ]; then
  [ -e "$CASE/tmp/nx_suspending" ] && echo "marked" >> "$CASE/calls"
else
  [ -e "$CASE/tmp/nx_suspending" ] && echo "still marked" >> "$CASE/calls"
  touch "$CASE/tmp/system_suspend"; /bin/sleep 0.3; touch "$CASE/started"
fi
SHIM
chmod +x "$CASE/etc/bluetooth/bt_init.sh"
run "$SYS/tg5040/bin/suspend"
for _ in $(seq 50); do [ -e "$CASE/started" ] && break; /bin/sleep 0.1; done
kept() { [ "$(cat "$CASE/calls")" = marked ] && [ -e "$CASE/started" ] && [ -e "$CASE/tmp/system_suspend" ] && [ ! -e "$CASE/tmp/nx_suspending" ]; }
check "tg5040: marked while suspending only, and the flag Bluetooth raises on wake stays" kept

begin; export TERM_ON_RETRY=1
run "$SYS/tg5040/bin/suspend"; rc=$?
unset TERM_ON_RETRY
cleared() { [ "$rc" = 143 ] && grep -qx marked "$CASE/calls" && [ ! -e "$CASE/tmp/nx_suspending" ]; }
check "tg5040: a terminated suspend leaves no marker" cleared

begin; export SUSPEND_MEANWHILE=1
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start
unset SUSPEND_MEANWHILE
check "bt_init.sh: leaves the flag to a suspend that started meanwhile" [ -e "$CASE/tmp/system_suspend" ]
begin
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start
check "bt_init.sh: removes the flag it raised when no suspend is running" [ ! -e "$CASE/tmp/system_suspend" ]

begin; export ATTACHING=works
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start
attach_log() { grep -v '^bluetoothctl ' "$CASE/bt"; }
check "bt_init.sh: an attach already running is waited for, not killed" [ -z "$(attach_log)" ]
check "bt_init.sh: the adapter is powered on with bluealsa already running" grep -qx "bluetoothctl power on" "$CASE/bt"
begin; export ATTACHING=stuck
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start
unset ATTACHING
check "bt_init.sh: an attach that never registers hci0 is replaced" [ "$(attach_log)" = "killall hciattach
hciattach" ]

begin; export BT_DOWN=1
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start
unset BT_DOWN
for _ in $(seq 50); do [ "$(grep -c 'hciattach\|bluealsa' "$CASE/bt")" = 3 ] && break; /bin/sleep 0.1; done
lock_free() { [ "$(grep -c 'hciattach\|bluealsa' "$CASE/bt")" = 3 ] && [ ! -e "$CASE/holds" ] && [ -e "$CASE/tmp/nx_bt_init.lock" ]; }
check "bt_init.sh: what a start leaves running does not hold the lock" lock_free

# Switched on again while the stop is still under way
begin; mkdir -p "$CASE/sys/class/bluetooth/hci0"
(export SLOW_STOP=1; run "$SYS/tg5040/etc/bluetooth/bt_init.sh" stop) &
for _ in $(seq 50); do [ -e "$CASE/stopping" ] && break; /bin/sleep 0.1; done
(export REAL_WAIT=1; run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start)
wait $!
in_turn() { [ "$(grep -x 'hciconfig hci0 down\|bluetoothctl power on' "$CASE/bt")" = "hciconfig hci0 down
bluetoothctl power on" ]; }
check "bt_init.sh: a start waits for the stop before it" in_turn

hold_lock() { # in place of a run that is under way
  perl -e 'use Fcntl ":flock"; open(F, ">", $ARGV[0]); flock(F, LOCK_EX); open(R, ">", $ARGV[1]); close(R); sleep 60' "$CASE/tmp/nx_bt_init.lock" "$CASE/held" &
  holder=$!
  for _ in $(seq 50); do [ -e "$CASE/held" ] && break; /bin/sleep 0.1; done
}
# Two requests wait behind a run, and the earlier one ($1) gets the lock last
ends_with() {
  begin; mkdir -p "$CASE/sys/class/bluetooth/hci0"; hold_lock
  (export LAST_IN_LINE=1; run "$SYS/tg5040/etc/bluetooth/bt_init.sh" "$1") &
  local earlier=$!
  for _ in $(seq 50); do [ -e "$CASE/waiting" ] && break; /bin/sleep 0.1; done
  kill $holder; wait $holder 2>/dev/null
  run "$SYS/tg5040/etc/bluetooth/bt_init.sh" "$2"
  touch "$CASE/others_done"; wait $earlier
  [ -e "$CASE/waiting" ] && [ "$(grep -x 'bluetoothctl power o[nf]*' "$CASE/bt")" = "bluetoothctl power $3" ]
}
check "bt_init.sh: off and on again behind a running start ends on" ends_with stop start on
check "bt_init.sh: on and off again behind a running stop ends off" ends_with start stop off
begin; echo start > "$CASE/tmp/nx_bt_wanted"
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" stop
check "bt_init.sh: an old request does not hold back a stop" grep -qx "bluetoothctl power off" "$CASE/bt"

# A run that never ends: the wait has a limit
begin; hold_lock
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" stop
went_on() { kill -0 $holder 2>/dev/null && grep -q "stop bluetoothd and hciattach" "$CASE/out"; }
check "bt_init.sh: a stop goes on without the lock after the limit" went_on
kill $holder; wait $holder 2>/dev/null

# tg5050 powers the adapter off after the wake's Bluetooth start, by the setting
# as it is then: $1 before the sleep, $2 once Bluetooth has started (none: no file)
wake() {
  begin; STEP=10; mkdir -p "$CASE/mnt/SDCARD/.userdata/shared"
  local cfg="$CASE/mnt/SDCARD/.userdata/shared/minuisettings.txt"
  echo "bluetooth=$1" > "$cfg"
  printf '#!/bin/sh\n[ "$1" = start ] || exit 0\n[ %s = none ] && rm "%s" || echo bluetooth=%s > "%s"\n' "$2" "$cfg" "$2" "$cfg" > "$CASE/etc/bluetooth/bt_init.sh"
  chmod +x "$CASE/etc/bluetooth/bt_init.sh"
  run "$SYS/tg5050/bin/suspend"
  for _ in $(seq 50); do [ -e "$CASE/woke" ] && break; /bin/sleep 0.1; done
  powered_off=unknown
  [ ! -e "$CASE/woke" ] || { powered_off=no; grep -q "power off" "$CASE/bt" 2>/dev/null && powered_off=yes; }
}
wake 0 0; check "tg5050: Bluetooth off is off again after a wake" [ $powered_off = yes ]
wake 0 1; check "tg5050: Bluetooth switched on during the wake stays on" [ $powered_off = no ]
wake 1 0; check "tg5050: Bluetooth switched off during the wake is off" [ $powered_off = yes ]
wake 0 none; check "tg5050: with no setting to read, the one from before the sleep counts" [ $powered_off = yes ]

# $1: platform, $2: settings file content. The fake Wi-Fi start ends only once
# Bluetooth has started, or after 2 s.
wake_radios() {
  begin; STEP=10; mkdir -p "$CASE/mnt/SDCARD/.userdata/shared"
  printf "$2" > "$CASE/mnt/SDCARD/.userdata/shared/minuisettings.txt"
  printf '#!/bin/sh\necho "bt $1" >> "$CASE/calls"\n' > "$CASE/etc/bluetooth/bt_init.sh"
  cat > "$CASE/etc/wifi/wifi_init.sh" <<'SHIM'
#!/bin/sh
[ "$1" = start ] || exit 0
touch "$CASE/wifi_started"
for _ in $(seq 20); do grep -qx "bt start" "$CASE/calls" && break; /bin/sleep 0.1; done
grep -qx "bt start" "$CASE/calls" && touch "$CASE/side_by_side"
SHIM
  chmod +x "$CASE/etc/bluetooth/bt_init.sh" "$CASE/etc/wifi/wifi_init.sh"
  export WIFI_UP=1
  run "$SYS/$1/bin/suspend"
  unset WIFI_UP
  for _ in $(seq 50); do [ -e "$CASE/woke" ] && break; /bin/sleep 0.1; done
  /bin/sleep 0.3 # what the wake left in the background
}
for plat in tg5040 tg5050; do
  wake_radios $plat 'wifi=1\nbluetooth=1\n'
  check "$plat: Bluetooth does not wait for Wi-Fi after a wake" [ -e "$CASE/side_by_side" ]
done
bt_calls() { grep '^bt ' "$CASE/calls" | tr '\n' ' '; }
wake_radios tg5040 'wifi=1\nbluetooth=1\n'
check "tg5040: Bluetooth on stays on after a wake" [ "$(bt_calls)" = "bt stop bt start " ]
wake_radios tg5040 'wifi=1\nbluetooth=0\n'
check "tg5040: Bluetooth switched off during the wake is off" [ "$(bt_calls)" = "bt stop bt start bt stop " ]
wake_radios tg5040 'other=1\n'
no_values() { [ "$(bt_calls)" = "bt stop bt start " ] && [ -e "$CASE/wifi_started" ]; }
check "tg5040: with no settings to read, both radios come back" no_values
wake_radios tg5040 'wifi=0\nbluetooth=1\n'
wifi_left_off() { [ -e "$CASE/woke" ] && [ ! -e "$CASE/wifi_started" ]; }
check "tg5040: Wi-Fi that is off in settings stays off after a wake" wifi_left_off

wifi_is() { # on or off
  if [ "$1" = on ]; then [ -e "$CASE/wpa" ] && grep -qx udhcpc "$CASE/calls"
  else [ -e "$CASE/off" ] && [ ! -e "$CASE/wpa" ] && ! grep -qx udhcpc "$CASE/calls"; fi
}
for plat in tg5040 tg5050; do
  begin
  run "$SYS/$plat/etc/wifi/wifi_init.sh" stop
  run "$SYS/$plat/etc/wifi/wifi_init.sh" start
  check "$plat: Wi-Fi starts after a stop" wifi_is on
  begin; export OFF_MEANWHILE=1
  run "$SYS/$plat/etc/wifi/wifi_init.sh" start
  unset OFF_MEANWHILE
  check "$plat: Wi-Fi switched off while it is starting ends off" wifi_is off
done

# bt_init.sh looked for the marker just before it went up, and removes the flag
# during the suspend script's settle wait
begin; STEP=10
cat > "$CASE/etc/bluetooth/bt_init.sh" <<'SHIM'
#!/bin/sh
[ "$1" = stop ] && [ -e "$CASE/tmp/system_suspend" ] && echo "flag up" >> "$CASE/calls"
exit 0
SHIM
chmod +x "$CASE/etc/bluetooth/bt_init.sh"
export FLAG_LOST_ONCE=1
run "$SYS/tg5040/bin/suspend"
unset FLAG_LOST_ONCE
check "tg5040: a flag removed under a starting suspend is raised again" grep -qx "flag up" "$CASE/calls"

begin
run "$SYS/tg5040/bin/reboot_next"
check "reboot_next: reboots through poweroff_next" [ "$(cat "$CASE/calls")" = "poweroff_next --reboot" ]
begin; export NEXT_FAILS=1
run "$SYS/tg5040/bin/reboot_next"
check "reboot_next: plain reboot when poweroff_next cannot run" [ "$(cat "$CASE/calls")" = "poweroff_next --reboot
busybox reboot" ]

[ "$FAILS" -eq 0 ]
