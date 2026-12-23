#!/usr/bin/env bash
# Host test for the folder-game-art block in each platform's install/update.sh:
# art named by a folder game's name cut at the last dot is renamed to the whole
# name, unless another game could own it. Extracts the marked block and runs it
# under sh against a fake card.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

for PLAT in tg5040 tg5050; do
	BLOCK="$(sed -n '/^# --- folder-game-art-begin/,/^# --- folder-game-art-end/p' "$ROOT/workspace/$PLAT/install/update.sh")"
	[ -n "$BLOCK" ] || { fail "$PLAT: folder-game-art block not found in update.sh"; continue; }
	C="$TMP/$PLAT"; PS="$C/Roms/Sony PlayStation (PS)"; M="$PS/.media"
	mkdir -p "$M/screenshot" "$M/boxart" "$M/info"
	has() { [ "$(cat "$M/$1" 2>/dev/null)" = "$2" ] || fail "$PLAT: $1 is not '$2'"; }
	gone() { [ ! -e "$M/$1" ] || fail "$PLAT: $1 still there"; }

	mkdir "$PS/FF VII (v1.1)" "$PS/It's [a] 50% \$game. Two"
	echo ff > "$M/FF VII (v1.png"; echo shot > "$M/screenshot/FF VII (v1.jpg"; echo info > "$M/info/FF VII (v1.json"
	echo odd > "$M/boxart/It's [a] 50% \$game.png"
	mkdir "$PS/Mr. Driller" "$PS/Mr. Do"                       # two games, one picture
	echo mr > "$M/screenshot/Mr.png"
	mkdir "$PS/Dr. Mario"; : > "$PS/Dr.chd"                    # a plain game owns the cut name
	echo dr > "$M/screenshot/Dr.png"
	mkdir "$PS/Vol. 2"                                         # already has art under its own name
	echo old > "$M/boxart/Vol.png"; echo new > "$M/boxart/Vol. 2.webp"
	mkdir "$PS/logo.x"; echo logo > "$M/logo.png"              # the console's own logo
	mkdir -p "$C/Roms/Hacks (GB)/Sub/Game v1.0" "$C/Roms/Hacks (GB)/Sub/.media"
	echo sub > "$C/Roms/Hacks (GB)/Sub/.media/Game v1.png"
	mkdir -p "$C/Roms/Ports (PORTS)/data.d" "$C/Roms/Ports (PORTS)/.media"
	echo port > "$C/Roms/Ports (PORTS)/.media/data.png"

	for RUN in 1 2; do
		SDCARD_PATH="$C" sh -c "$BLOCK" >/dev/null 2>&1 || fail "$PLAT: block exited non-zero (run $RUN)"
		has "FF VII (v1.1).png" ff; has "screenshot/FF VII (v1.1).jpg" shot; has "info/FF VII (v1.1).json" info
		gone "FF VII (v1.png"
		has "boxart/It's [a] 50% \$game. Two.png" odd
		has screenshot/Mr.png mr; gone "screenshot/Mr. Do.png"; gone "screenshot/Mr. Driller.png"
		has screenshot/Dr.png dr; gone "screenshot/Dr. Mario.png"
		has boxart/Vol.png old; has "boxart/Vol. 2.webp" new; gone "boxart/Vol. 2.png"
		has logo.png logo
		[ -f "$C/Roms/Hacks (GB)/Sub/.media/Game v1.0.png" ] || fail "$PLAT: a sub-folder's art not renamed"
		[ -f "$C/Roms/Ports (PORTS)/.media/data.png" ] || fail "$PLAT: a Port's picture renamed"
	done
	rm -rf "$C/Roms"
	SDCARD_PATH="$C" sh -c "$BLOCK" >/dev/null 2>&1 || fail "$PLAT: block failed without a Roms folder"
done
[ "$FAIL" = 0 ] && echo "update-folder-game-art: OK"
exit "$FAIL"
