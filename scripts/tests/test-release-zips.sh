#!/usr/bin/env bash
# Host test for scripts/check-release-zips.sh: complete zips pass; a missing device,
# file, core or a wrong version is named.
set -euo pipefail
cd "$(dirname "$0")/../.."
CHECK="$PWD/scripts/check-release-zips.sh"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }
T="$TMP/t"; mkdir -p "$T/releases" "$T/workspace/tg5040/cores/output"
grep '^DEVICES = ' Makefile > "$T/Makefile"; cd "$T"
touch workspace/tg5040/cores/output/x_libretro.so

make_zip() { # device, platform, name to leave out
	D="$TMP/d"; rm -rf "$D"; mkdir -p "$D/in"
	sh "$CHECK" --names "$1" "$2" | while IFS= read -r f; do
		case "$f" in
		MinUI.zip | "$3") continue ;;
		README.txt | *.pakz | trimui/*) o="$D/$f" ;;
		*) o="$D/in/$f" ;;
		esac
		mkdir -p "$(dirname "$o")"; echo x > "$o"
	done
	[ -f "$D/in/.system/version.txt" ] && printf 'n\nh\nv9.9.9\nd\n' > "$D/in/.system/version.txt"
	[ "$3" = core ] || { mkdir -p "$D/in/.system/cores"; echo x > "$D/in/.system/cores/x_libretro.so"; }
	(cd "$D/in" && zip -qr ../MinUI.zip .); rm -rf "$D/in"
	rm -f "releases/N-$1.zip"; (cd "$D" && zip -qr "$T/releases/N-$1.zip" .)
}
check() { sh "$CHECK" N "${1:-v9.9.9}" > "$TMP/out" 2>&1; }

make_zip brick tg5040 -; make_zip brickpro tg5040 -; make_zip smartpro tg5040 -; make_zip smartpros tg5050 -
check || { cat "$TMP/out" >&2; fail "complete zips refused"; }
! check v9.9.8 || fail "a wrong version was accepted"

for gone in .system/version.txt .system/bin/nextui.elf .tmp_update/tg5040/unzip tg5040-brick nextui.upgrade_bluez.tg5040.pakz core; do
	make_zip brick tg5040 "$gone"
	! check || fail "a zip without $gone was accepted"
	[ "$gone" = core ] && gone=x_libretro.so
	grep -qF "N-brick.zip lacks" "$TMP/out" && grep -qF "$gone" "$TMP/out" || fail "$gone: not named"
done
make_zip brick tg5040 -
touch releases/extra; ! check || fail "a stray file was accepted"; rm releases/extra
rm releases/N-smartpros.zip; ! check || fail "a missing device was accepted"
[ "$FAIL" = 0 ] && echo "PASS: release-zips" || exit 1
