#!/usr/bin/env bash
# Runs poweroff_next and sleepmon.elf for real, in containers.
#
# In a container's own pid namespace the reboot syscall only ends the container:
# its init dies of SIGHUP for a reboot (exit 129) and SIGINT for a power-off (130).
# Needs docker, and the network for the compiler.
set -euo pipefail
cd "$(dirname "$0")/../.."
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

cat > "$TMP/stubs.c" <<'EOC'
// an I2C bus that accepts every request; the writes land in the file at /dev/i2c-6
int __wrap_ioctl(int fd, unsigned long request, ...) {
	(void)fd;
	(void)request;
	return 0;
}
EOC
cat > "$TMP/msettings.c" <<'EOC'
#include "msettings.h"
void InitSettings(void) {}
int GetBrightness(void) { return 0; }
int GetVolume(void) { return 0; }
void SetBrightness(int v) { (void)v; }
void SetVolume(int v) { (void)v; }
void SetRawBrightness(int v) { (void)v; }
void SetRawVolume(int v) { (void)v; }
EOC
cat > "$TMP/build.sh" <<'EOS'
set -e
apk add -q gcc musl-dev linux-headers
C=/src/all/common
gcc -std=gnu11 -w -DPLATFORM='"tg5040"' -DHAS_AXP2202_POWEROFF -I$C -I/src/tg5040/platform \
	-ffunction-sections -Wl,--gc-sections -Wl,--wrap=ioctl \
	-o /t/poweroff_next /src/all/poweroff_next/poweroff_next.c $C/utils.c /t/stubs.c
gcc -w -DPLATFORM='"tg5040"' -I$C -o /t/sleepmon.elf /src/all/sleepmon/sleepmon.c $C/proc_spawn.c /t/msettings.c
EOS
docker run --rm -v "$PWD/workspace:/src:ro" -v "$TMP:/t" alpine:3.19 sh /t/build.sh

# started from the card, so it runs again from /tmp first
cat > "$TMP/power.sh" <<'EOS'
mkdir -p /mnt/SDCARD/bin
cp /t/poweroff_next /mnt/SDCARD/bin/
ln -s /t/i2c /dev/i2c-6
/mnt/SDCARD/bin/poweroff_next "$@" &
wait
exit 7 # it returned with the device still on
EOS
fails=0
power() { # what, expected exit code, expected bytes on the I2C bus, args...
	local what="$1" want="$2 $3" rc=0
	shift 3
	: > "$TMP/i2c"
	docker run --rm --cap-add SYS_BOOT -v "$TMP:/t" alpine:3.19 sh /t/power.sh "$@" > "$TMP/out" 2>&1 || rc=$?
	if [ "$rc $(wc -c < "$TMP/i2c" | tr -d ' ')" = "$want" ]; then
		echo "PASS: $what"
	else
		echo "FAIL: $what (wanted $want, got $rc $(wc -c < "$TMP/i2c"))"
		cat "$TMP/out"
		fails=1
	fi
}
power "--reboot restarts, and leaves the PMIC alone" 129 0 --reboot
power "power still on after the PMIC accepted: kernel power-off" 130 24
grep -q "power is still on" "$TMP/out" || { echo "FAIL: no log line for it"; fails=1; }

cat > "$TMP/sleep.sh" <<'EOS'
mkdir -p /bin2 /dev/input
# gametimectl is slow, so the order below also shows that sleepmon waits for it
printf '#!/bin/sh\nsleep 0.3\necho "gametimectl $1" >> /log\n' > /bin2/gametimectl.elf
printf '#!/bin/sh\necho suspend >> /log\n' > /bin2/suspend
printf '#!/bin/sh\necho poweroff_next >> /log\n' > /bin2/poweroff_next
chmod +x /bin2/*
mkfifo /dev/input/event0
exec 3<>/dev/input/event0
key() { printf '\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\001\0\164\0\00'$1'\0\0\0' >&3; }
PATH="/bin2:$PATH" /t/sleepmon.elf 3>&- &
sleep 1
key 1
[ "$1" = tap ] && key 0
sleep 6
cat /log | tr '\n' ' '
EOS
sleepmon() { # what, tap or hold, expected calls
	local got
	got="$(docker run --rm -v "$TMP:/t" alpine:3.19 sh /t/sleep.sh "$2" 2>&1)"
	if [ "$got" = "$3 " ]; then echo "PASS: $1"; else echo "FAIL: $1 (got: $got)"; fails=1; fi
}
sleepmon "sleepmon closes the play row for the sleep" tap "gametimectl stop_all suspend gametimectl resume"
sleepmon "sleepmon closes the play row before the power-off" hold "gametimectl stop_all poweroff_next"
exit $fails
