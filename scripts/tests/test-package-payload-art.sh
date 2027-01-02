#!/usr/bin/env bash
# Host test for the Makefile `package` target: each device's MinUI.zip (what the
# in-app updater and `make deploy` install) must carry the stock Shaders and the
# stock Overlays resolved for that device's overlay set, with no 720p/768p
# source folders and nothing from another device's set, while the full release
# zip keeps its layout. The real recipe runs against a small fake build tree;
# the per-device steps that need a real build (OSD assembly, commit log) are
# stubbed.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

T="$TMP/tree"; B="$T/build/BASE"
mkdir -p "$T/workspace/readmes" "$T/scripts" "$T/releases" \
	"$T/build/SYSTEM/tg5040" "$T/build/SYSTEM/tg5050" "$T/build/SYSTEM/res" \
	"$T/build/SYSTEM/shared" "$T/build/BOOT/.tmp_update"
for p in tg5040 tg5050; do mkdir -p "$T/build/SYSTEM/$p/bin"; echo elf > "$T/build/SYSTEM/$p/bin/minarch.elf"; done
echo readme > "$T/workspace/readmes/BASE-out.txt"
printf '#!/bin/sh\necho commits\n' > "$T/commits.sh"
printf '#!/bin/sh\nexit 0\n' > "$T/scripts/assemble-osd.sh"
chmod +x "$T/commits.sh" "$T/scripts/assemble-osd.sh"
echo updater > "$T/build/BOOT/.tmp_update/updater"
mkdir -p "$B/Emus/shared" "$B/Tools" "$B/Roms" "$B/Shaders/glsl"
echo e > "$B/Emus/README.txt"; echo t > "$B/Tools/README.txt"; echo s > "$B/Emus/shared/x"
echo preset > "$B/Shaders/crt.cfg"; echo glsl > "$B/Shaders/glsl/crt.glsl"
# overlay sets: names shared by both sets, names in only one set, a console
# with only a 768p set and an empty placeholder console
for res in 720p 768p; do
	mkdir -p "$B/Overlays/GB/$res"
	echo "gb-$res" > "$B/Overlays/GB/$res/Aspect.png"
	echo "gb-grid-$res" > "$B/Overlays/GB/$res/Aspect - LCD Grid.png"
done
mkdir -p "$B/Overlays/FC/720p" "$B/Overlays/FC/768p" "$B/Overlays/LYNX/768p" "$B/Overlays/32X"
echo fc-720p > "$B/Overlays/FC/720p/Native.png"
echo fc-768p > "$B/Overlays/FC/768p/Fullscreen.png"
echo lynx-768p > "$B/Overlays/LYNX/768p/Aspect.png"
(cd "$B/Overlays" && find . | sort && find . -type f -exec cat {} +) > "$TMP/overlays-before"

make -f "$ROOT/Makefile" -C "$T" package RELEASE_NAME=T > "$TMP/make.log" 2>&1 \
	|| { cat "$TMP/make.log"; fail "make package failed"; exit 1; }

(cd "$B/Overlays" && find . | sort && find . -type f -exec cat {} +) > "$TMP/overlays-after"
cmp -s "$TMP/overlays-before" "$TMP/overlays-after" || fail "build/BASE/Overlays was modified"

has() { unzip -Z1 "$1" > "$TMP/list"; grep -qxF "$2" "$TMP/list"; }
has_re() { unzip -Z1 "$1" > "$TMP/list"; grep -q "$2" "$TMP/list"; }
content() { unzip -p "$1" "$2" 2>/dev/null; }

for entry in brick:768p brickpro:768p smartpro:720p smartpros:720p; do
	dev=${entry%%:*}; res=${entry#*:}
	[ "$res" = 720p ] && other=768p || other=720p
	REL="$T/releases/T-$dev.zip"
	[ -f "$REL" ] || { fail "$dev: no release zip"; continue; }
	M="$TMP/$dev-MinUI.zip"; unzip -p "$REL" MinUI.zip > "$M"
	cmp -s "$M" "$B/MinUI-$dev.zip" || fail "$dev: deploy copy differs from the release MinUI.zip"

	for z in "$M" "$REL"; do
		w=$([ "$z" = "$M" ] && echo MinUI.zip || echo "release zip")
		[ "$(content "$z" Overlays/GB/Aspect.png)" = "gb-$res" ] || fail "$dev $w: GB/Aspect.png is not the $res overlay"
		[ "$(content "$z" "Overlays/GB/Aspect - LCD Grid.png")" = "gb-grid-$res" ] || fail "$dev $w: name with spaces not resolved"
		! has_re "$z" "/720p/\|/768p/" || fail "$dev $w: carries a 720p/768p source folder"
		if [ "$res" = 720p ]; then
			[ "$(content "$z" Overlays/FC/Native.png)" = fc-720p ] || fail "$dev $w: FC/Native.png missing"
			! has "$z" Overlays/FC/Fullscreen.png || fail "$dev $w: 768p-only FC overlay leaked in"
			! has "$z" Overlays/LYNX/Aspect.png || fail "$dev $w: 768p-only LYNX overlay leaked in"
		else
			[ "$(content "$z" Overlays/FC/Fullscreen.png)" = fc-768p ] || fail "$dev $w: FC/Fullscreen.png missing"
			[ "$(content "$z" Overlays/LYNX/Aspect.png)" = lynx-768p ] || fail "$dev $w: LYNX/Aspect.png missing"
			! has "$z" Overlays/FC/Native.png || fail "$dev $w: 720p-only FC overlay leaked in"
		fi
		[ "$(content "$z" Shaders/crt.cfg)" = preset ] || fail "$dev $w: Shaders preset missing"
		[ "$(content "$z" Shaders/glsl/crt.glsl)" = glsl ] || fail "$dev $w: Shaders/glsl missing"
	done
	# the empty placeholder folders stay a full-zip install's, not an update's
	has "$REL" Overlays/32X/ || fail "$dev: release zip lost the Overlays/32X placeholder"
	! has_re "$M" '^Overlays/32X' || fail "$dev: MinUI.zip carries the empty 32X folder"
	[ "$res" = 768p ] || ! has_re "$M" '^Overlays/LYNX' || fail "$dev: MinUI.zip carries an empty LYNX folder"

	# installed the way boot.sh does (unzip -o over the card): stock names
	# replaced, the player's own files kept
	C="$TMP/card-$dev"; mkdir -p "$C/Overlays/GB" "$C/Shaders"
	echo stale > "$C/Overlays/GB/Aspect.png"; echo mine > "$C/Overlays/GB/Mine.png"
	echo mine > "$C/Shaders/mine.cfg"
	unzip -qo "$M" -d "$C"
	[ "$(cat "$C/Overlays/GB/Aspect.png")" = "gb-$res" ] || fail "$dev: stock overlay not replaced on install"
	[ "$(cat "$C/Overlays/GB/Mine.png")" = mine ] || fail "$dev: user overlay touched on install"
	[ "$(cat "$C/Shaders/mine.cfg")" = mine ] || fail "$dev: user shader preset touched on install"
	[ ! -e "$C/Overlays/GB/$other" ] || fail "$dev: $other folder created on the card"
done

# one platform: only its devices' zips, and never a zip of a platform that was not built
rm -f "$T/build/SYSTEM/tg5040/bin/minarch.elf"; mkdir -p "$T/workspace/readmes"
echo readme > "$T/workspace/readmes/BASE-out.txt"
! make -f "$ROOT/Makefile" -C "$T" package RELEASE_NAME=T > "$TMP/make.log" 2>&1 || fail "a platform without programs was packaged"
grep -q 'tg5040 was not built' "$TMP/make.log" || fail "the missing platform is not named"
ls "$T/releases/T-brick.zip" > /dev/null || fail "the refused package deleted a zip"
rm -f "$T/releases/"*
make -f "$ROOT/Makefile" -C "$T" package RELEASE_NAME=T PLATFORMS=tg5050 > "$TMP/make.log" 2>&1 || fail "a tg5050-only package failed"
[ "$(ls "$T/releases")" = T-smartpros.zip ] || fail "tg5050-only package made: $(ls "$T/releases")"
[ "$FAIL" = 0 ] && echo "PASS: package-payload-art" || exit 1
