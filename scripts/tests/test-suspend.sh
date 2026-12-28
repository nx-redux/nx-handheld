#!/usr/bin/env bash
# Host test for each platform's bin/suspend, tg5040's bt_init.sh and its reboot_next,
# run against fake system commands.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SYS="$ROOT/skeleton/SYSTEM"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
check() { local what="$1"; shift; if "$@"; then echo "PASS: $what"; else echo "FAIL: $what"; FAILS=$((FAILS+1)); fi; }

mkdir "$TMP/bin"
for cmd in alsactl rfkill.elf bluealsa; do
  printf '#!/bin/sh\nexit 0\n' > "$TMP/bin/$cmd"
done
printf '#!/bin/sh\necho "$0 $*" | sed "s#.*/##" >> "$CASE/bt"\n' | tee "$TMP/bin/killall" > "$TMP/bin/bluetoothctl"
# only bluetoothd runs, so suspend stops and starts Bluetooth and leaves Wi-Fi alone
printf '#!/bin/sh\n[ "$1" = bluetoothd ]\n' > "$TMP/bin/pgrep"
printf '#!/bin/sh\necho "1 bluetoothd"; echo "2 bluealsa"; [ -z "${ATTACHING:-}" ] || echo "3 hciattach"\n' > "$TMP/bin/ps"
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
[ -z "${SUSPEND_MEANWHILE:-}" ] || [ -e "$CASE/proc/bluetooth/sleep/btwrite" ] || touch "$CASE/tmp/nx_suspending" "$CASE/tmp/system_suspend"
# an attach that was already running registers hci0 at the third wait
[ "${ATTACHING:-}" = works ] || exit 0
echo >> "$CASE/waits"; [ "$(grep -c '' "$CASE/waits")" -lt 3 ] || mkdir -p "$CASE/sys/class/bluetooth/hci0"
SHIM
printf '#!/bin/sh\necho hciattach >> "$CASE/bt"\nmkdir -p "$CASE/sys/class/bluetooth/hci0"\n' > "$TMP/bin/hciattach"
chmod +x "$TMP/bin/"*

N=0
begin() { # each case gets its own /tmp, /sys, /proc and /etc
  N=$((N+1)); export CASE="$TMP/case$N" STEP=0
  mkdir -p "$CASE/tmp" "$CASE/sys/class/rfkill/rfkill0" "$CASE/proc/bluetooth/sleep" "$CASE/etc/bluetooth"
  echo 0 > "$CASE/now"; touch "$CASE/calls"
}
run() { # script, args... ($CASE/sys/power is missing: every "echo mem" fails)
  # Ubuntu's sh has no pipefail; the scripts it is run on have no pipelines that need it
  # the wake work runs in the background: $CASE/woke says when it is done
  sed -E "s#^set -uo pipefail#set -u#; s#(^|[^A-Za-z0-9_])/(tmp|sys|proc|etc|mnt)/#\1$CASE/\2/#g; s#^after &\$#{ after; touch $CASE/woke; } \&#" "$1" > "$CASE/script"
  shift
  PATH="$TMP/bin:$PATH" TRIMUI_MODEL=test sh "$CASE/script" "$@" > "$CASE/out" 2>&1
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
check "bt_init.sh: an attach already running is waited for, not killed" [ ! -e "$CASE/bt" ]
begin; export ATTACHING=stuck
run "$SYS/tg5040/etc/bluetooth/bt_init.sh" start
unset ATTACHING
check "bt_init.sh: an attach that never registers hci0 is replaced" [ "$(cat "$CASE/bt")" = "killall hciattach
hciattach" ]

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
