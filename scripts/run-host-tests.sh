#!/bin/sh
# Runs every host-side test: each workspace/all/<component>/tests/run_tests.sh, the
# sio_lockstep core link tests, and
# each scripts/tests/test-*.sh except the device ones. No device, no cross toolchain.
# Exits non-zero if any suite fails; a summary is printed last. CI runs it on Linux
# (like the device: GCC, glibc); on macOS the Linux-only suites go through docker.
#
# Some steps need sources a minarch build clones (libretro-common, rcheevos,
# libchdr) and are skipped without them: scripts/fetch-test-deps.sh fetches them.
set -u
cd "$(dirname "$0")/.."

# Driven over adb on a connected device; run by hand.
DEVICE="artfetch-cli deep-sleep-e2e music-service-e2e n64-core-device rumble-switch-e2e wifi-connect-e2e"
# Need Linux: run in a container they start themselves (DOCKER), on Linux or in
# docker off it (LINUX: pico8native's process-shared semaphores), or on Linux
# only (HOST_LINUX: osdmusic-launch's /proc).
DOCKER="osd-overlay-tg5050 sync-rsync-fat32 update-btmgr-cleanup"
LINUX="pico8native"
HOST_LINUX="osdmusic-launch"

has() { # word, list
	case " $2 " in *" $1 "*) return 0 ;; esac
	return 1
}

if [ "$(uname -s)" = Linux ]; then on_linux=1; else on_linux=0; fi
if docker info >/dev/null 2>&1; then have_docker=1; else have_docker=0; fi

LOG_DIR="${TMPDIR:-/tmp}/nx-host-tests"
rm -rf "$LOG_DIR"
mkdir -p "$LOG_DIR"

passed=0
skipped=""
failed=""

run() { # name, command...
	name="$1"
	shift
	if has "$name" "$DOCKER"; then
		[ "$have_docker" = 1 ] || {
			skipped="$skipped $name"
			echo "skip  $name (needs docker)"
			return
		}
	elif has "$name" "$LINUX"; then
		[ "$on_linux" = 1 ] || [ "$have_docker" = 1 ] || {
			skipped="$skipped $name"
			echo "skip  $name (needs Linux or docker)"
			return
		}
	elif has "$name" "$HOST_LINUX"; then
		[ "$on_linux" = 1 ] || {
			skipped="$skipped $name"
			echo "skip  $name (needs Linux)"
			return
		}
	fi
	if "$@" >"$LOG_DIR/$name.log" 2>&1; then
		passed=$((passed + 1))
		echo "ok    $name"
		grep '^SKIP' "$LOG_DIR/$name.log" | sed 's/^/      /'
	else
		failed="$failed $name"
		echo "FAIL  $name (log: $LOG_DIR/$name.log)"
		if [ -n "${GITHUB_ACTIONS:-}" ]; then
			echo "::group::$name log"
			cat "$LOG_DIR/$name.log"
			echo "::endgroup::"
			echo "::error title=Host test failed::$name"
		fi
	fi
}

# Core link code lives one level deeper. gba_wifi_link's runner is left out:
# it clones gpSP to diff against, so it cannot run offline.
for runner in workspace/all/*/tests/run_tests.sh workspace/all/cores/sio_lockstep/tests/run_tests.sh; do
	component=$(basename "$(dirname "$(dirname "$runner")")")
	run "$component" sh "$runner"
done

for t in scripts/tests/test-*.sh; do
	name=$(basename "$t" .sh)
	name=${name#test-}
	has "$name" "$DEVICE" && continue
	run "$name" bash "$t"
done

echo
[ -n "$skipped" ] && echo "skipped:$skipped"
if [ -n "$failed" ]; then
	echo "$passed passed, failed:$failed"
	exit 1
fi
echo "$passed passed"
