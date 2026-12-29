#!/usr/bin/env bash
# Host test for the cheats move in both NDS.pak/launch.sh: with Cheats/NDS still
# bound over drastic's cheats folder by a killed session, a move from one to the
# other deletes every cheat file.
#
# The block is cut out of the script by its text and run under busybox sh with
# real bind mounts, in a privileged container. /mnt/SDCARD is a symlink, as on
# the Smart Pro S. Needs docker.
set -euo pipefail
cd "$(dirname "$0")/../.."
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

cat > "$TMP/run.sh" <<'EOS'
set -eo pipefail
fail() { echo "FAIL: $1"; exit 1; }
mkdir -p /mnt /data/card && ln -s /data/card /mnt/SDCARD
SDCARD_PATH=/mnt/SDCARD
EMU_DIR="$SDCARD_PATH/Emus/shared/drastic"
CHEATS="$SDCARD_PATH/Cheats/NDS"
mkdir -p "$EMU_DIR/config" "$EMU_DIR/backup" "$EMU_DIR/cheats" "$EMU_DIR/savestates" "$CHEATS"
binds() { grep -c '/drastic/cheats ' /proc/mounts || true; }
kept() { # every file, with its text
	for f in usrcheat.dat "my cheat file.dat" "left over.cht"; do
		[ "$(cat "$CHEATS/$f" 2>/dev/null)" = "$f" ] || fail "$1: '$f' lost"
	done
}
echo usrcheat.dat > "$CHEATS/usrcheat.dat"
echo "my cheat file.dat" > "$CHEATS/my cheat file.dat"

# no bind: a file left in drastic's folder is moved
echo "left over.cht" > "$EMU_DIR/cheats/left over.cht"
. /block.sh
kept "plain start"
[ -z "$(ls -A "$EMU_DIR/cheats")" ] || fail "plain start: leftover not moved"

# binds a killed session left, stacked: unmounted
mount -o bind "$CHEATS" "$EMU_DIR/cheats"
mount -o bind "$CHEATS" "$EMU_DIR/cheats"
[ "$(binds)" = 2 ] || fail "stacked: setup"
. /block.sh
kept "stacked binds"
[ "$(binds)" = 0 ] || fail "stacked: still bound"

# a bind something holds open cannot be unmounted: nothing is moved
mount -o bind "$CHEATS" "$EMU_DIR/cheats"
exec 9< "$EMU_DIR/cheats/usrcheat.dat"
. /block.sh
[ "$(binds)" = 1 ] || fail "held: setup, the bind was not held"
kept "held bind"
EOS

for PLAT in tg5040 tg5050; do
	sed -n '/^    for d in config backup cheats savestates; do/,/^    fi$/p' \
		"skeleton/SYSTEM/$PLAT/paks/Emus/NDS.pak/launch.sh" > "$TMP/block.sh"
	grep -q 'umount "$EMU_DIR/$d"' "$TMP/block.sh" && grep -q 'mv .*Cheats/NDS/' "$TMP/block.sh" ||
		{ echo "FAIL: $PLAT: cheats block not found"; exit 1; }
	for V in 1.27.2 1.35.0; do
		docker run --rm --privileged -v "$TMP/block.sh:/block.sh:ro" -v "$TMP/run.sh:/run.sh:ro" \
			"busybox:$V" sh /run.sh || { echo "FAIL: $PLAT, busybox $V"; exit 1; }
	done
done
echo "nds cheats mount: OK"
