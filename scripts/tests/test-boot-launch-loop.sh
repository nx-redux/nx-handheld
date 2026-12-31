#!/usr/bin/env bash
# Host test for the launch loop of each platform's MinUI.pak/launch.sh: a
# launcher that cannot start must not be restarted for ever. After 10 quick
# exits in a row with nothing to run the loop ends in the power-off below it; a
# command, a launcher that stayed up or a removed exec file does not count. The
# loop is cut from launch.sh and run under sh with its /tmp, /proc and /sys
# paths moved into a fake root. The stand-in launcher takes its behaviour from
# one word per start and moves the fake uptime itself.
set -euo pipefail
cd "$(dirname "$0")/../.."
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

STUBS="$TMP/stubs"; mkdir -p "$STUBS"
# words: crash (exits at once), next (leaves a command), stay (up 3 s), gone
# (removes the exec file); the last one repeats, and start 41 always ends the test
cat > "$STUBS/nextui.elf" <<'EOS'
#!/bin/sh
echo start >> "$R/starts"
n=$(($(wc -l < "$R/starts")))
[ $n -le 40 ] || { echo endless >> "$R/calls"; rm -f "$R/tmp/nextui_exec"; exit 1; }
word=
i=0
for w in $PLAN; do i=$((i + 1)); word=$w; [ $i -lt $n ] || break; done
case "$word" in
crash) exit 139 ;;
next) echo 'echo ran >> "$R/ran"' > "$R/tmp/next" ;;
stay) IFS=. read -r s _ < "$R/proc/uptime"; echo "$((s + 3)).50 9.00" > "$R/proc/uptime" ;;
gone) rm -f "$R/tmp/nextui_exec" ;;
esac
EOS
for cmd in poweroff_next musicplayerctl.elf sleep; do
	printf '#!/bin/sh\necho "%s" "$@" >> "$R/calls"\n' "$cmd" > "$STUBS/$cmd"
done
chmod +x "$STUBS"/*

for PLAT in tg5040 tg5050; do
	{
		echo 'nx_update_logs_path() { :; }'
		sed -n '/^EXEC_PATH=/,$p' "skeleton/SYSTEM/$PLAT/paks/MinUI.pak/launch.sh" |
			sed -e 's#&> \(".*"\)#> \1 2>\&1#' -e 's#/tmp/#$R/tmp/#g' -e 's#/proc/#$R/proc/#g' -e 's#/sys/#$R/sys/#g'
	} > "$TMP/$PLAT.sh"
	run() { # name, plan
		R="$TMP/$PLAT-$1"; mkdir -p "$R/tmp" "$R/proc"; : > "$R/calls"; : > "$R/ran"
		echo "156.72 300.00" > "$R/proc/uptime"
		R="$R" PLAN="$2" LOGS_PATH="$R/tmp" PATH="$STUBS:$PATH" sh "$TMP/$PLAT.sh" >/dev/null 2>&1 </dev/null ||
			fail "$PLAT $1: the loop ended with an error"
		STARTS=$(($(wc -l < "$R/starts"))); WAITS=$(grep -c '^sleep' "$R/calls" || true)
		[ "$(tail -n 1 "$R/calls")" = poweroff_next ] || fail "$PLAT $1: no power-off after the loop"
	}

	run crash crash
	[ "$STARTS" = 10 ] || fail "$PLAT: a launcher that always crashes was started $STARTS times, not 10"
	[ "$WAITS" = 9 ] || fail "$PLAT: $WAITS waits between 10 crashes, not 9"

	run next "next next next next next next next next next next next next next next next gone"
	[ "$STARTS" = 16 ] && [ "$WAITS" = 0 ] || fail "$PLAT: launches counted as crashes ($STARTS starts, $WAITS waits)"
	[ "$(($(wc -l < "$R/ran")))" = 15 ] || fail "$PLAT: not every command ran"

	c="crash crash crash crash crash crash crash crash crash"
	run reset-next "$c next $c gone"
	[ "$STARTS" = 20 ] || fail "$PLAT: a command did not reset the count ($STARTS starts)"
	run reset-stay "$c stay $c gone"
	[ "$STARTS" = 20 ] || fail "$PLAT: a launcher that stayed up did not reset the count ($STARTS starts)"

	run gone gone
	[ "$STARTS" = 1 ] && [ "$WAITS" = 0 ] || fail "$PLAT: a removed exec file did not end the loop at once"
done
# lowering the GPU clock with no program holding the GPU freezes the Smart Pro S
! grep -q '^[^#]*1800000\.gpu' skeleton/SYSTEM/tg5050/paks/MinUI.pak/launch.sh || fail "tg5050: launch.sh writes to the GPU"
[ "$FAIL" = 0 ] && echo "PASS: boot-launch-loop" || exit 1
