#!/usr/bin/env bash
# Host test for cleanup() in each platform's ports_launch.sh: the mounts a port
# left under HOME or the ports dir are unmounted, deepest first, and nothing
# else is. tg5050's /mnt/SDCARD is a symlink while /proc/mounts lists the real
# path, so both card layouts are run, and both with the folders or the card gone.
# The mount table is made up and umount only logs: nothing is mounted.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"
TMP="$(cd "$(mktemp -d)" && pwd -P)"
trap 'rm -rf "$TMP"' EXIT
FAIL=0
fail() { echo "FAIL: $*" >&2; FAIL=1; }

mkdir "$TMP/bin"
printf '#!/bin/sh\necho "$*" >> "$UMOUNTS"\n' > "$TMP/bin/umount"
printf '#!/bin/sh\n:\n' | tee "$TMP/bin/killall" > "$TMP/bin/nxlayer.elf"
chmod +x "$TMP/bin/"*

for PLAT in tg5040 tg5050; do
	SRC="$ROOT/skeleton/SYSTEM/$PLAT/paks/Tools/Xtras.pak/catalog/portmaster/pak/ports_launch.sh"
	for LAYOUT in plain symlink; do for GONE in none home temp both card; do
		W="$PLAT, $LAYOUT card, missing: $GONE"
		D="$TMP/$PLAT-$LAYOUT-$GONE"
		CARD="$D/mnt/SDCARD"
		REAL="$CARD"
		mkdir -p "$D/mnt"
		if [ "$LAYOUT" = symlink ]; then
			REAL="$D/media/mmcblk1p1"
			ln -s "$REAL" "$CARD"
		fi
		H=.userdata/shared/PORTS-portmaster
		T=.ports_temp
		[ "$GONE" = card ] || mkdir -p "$REAL/$H" "$REAL/$T/ports"
		case "$GONE" in home | both) rm -r "${REAL:?}/$H" ;; esac
		case "$GONE" in temp | both) rm -r "${REAL:?}/$T" ;; esac

		cat > "$D/mounts" <<-MOUNTS
			/dev/root / ext4 rw 0 0
			proc /proc proc rw 0 0
			tmpfs /tmp tmpfs rw 0 0
			/dev/mmcblk1p1 $REAL exfat rw 0 0
			/dev/mmcblk1p1 $REAL/$H/.config/game exfat rw 0 0
			/dev/mmcblk1p1 $REAL/$H/.config/game/my\\040saves exfat rw 0 0
			/dev/mmcblk1p1 $REAL/${H}2/other exfat rw 0 0
			/dev/loop0 $REAL/$T/ports/game/runtime squashfs ro 0 0
			/dev/mmcblk1p1 $REAL/Roms/other exfat rw 0 0
		MOUNTS
		{
			sed -n '/^cleanup() {/,/^}/p' "$SRC" | sed "s#/proc/mounts#$D/mounts#"
			echo cleanup
		} > "$D/cleanup.sh"
		export UMOUNTS="$D/umounts"
		env LC_ALL=C PATH="$TMP/bin:$PATH" SDCARD_PATH="$CARD" HOME="$CARD/$H" TEMP_DATA_DIR="$CARD/$T" SYNC_PID= \
			NX_PORTS_ACTIVE="$D/active" NX_DPAD_FLAGS="$D/dpad" NX_APP_LAYER_MARK="$D/layer" \
			NX_ASOUND="$D/asound" NX_ASOUND_DEST="$D/asound.conf" sh "$D/cleanup.sh" 2>/dev/null \
			|| fail "$W: cleanup failed"

		# the ports bind and the audio routing are always unmounted by name
		LEFT="$REAL/$H/.config/game/my saves
$REAL/$H/.config/game
$REAL/$T/ports/game/runtime
"
		# a symlink whose card is gone cannot be resolved: nothing more is unmounted
		[ "$LAYOUT-$GONE" != symlink-card ] || LEFT=
		[ "$(cat "$UMOUNTS")" = "$LEFT$CARD/$T/ports
$D/asound.conf" ] || fail "$W: unmounted: $(cat "$UMOUNTS")"
	done; done
done
[ "$FAIL" = 0 ] && echo "PASS: ports-cleanup" || exit 1
