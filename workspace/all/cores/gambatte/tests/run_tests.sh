#!/bin/sh
# Host-side test for Gambatte's network link (net_serial.cpp, patches 002 and up):
# its own file at the pinned commit, with our patches, against a second instance
# and against a bare socket. Run from anywhere. Fetches Gambatte once, then uses
# the cached copy; skipped when it cannot be fetched.
set -e
D=$(cd "$(dirname "$0")" && pwd)
CORES=$(cd "$D/../.." && pwd)
HASH=$(sed -n 's/^gambatte_HASH *= *//p' "$CORES/cores.mk")
[ -n "$HASH" ] || { echo "error: gambatte_HASH not found in all/cores/cores.mk" >&2; exit 1; }
SUM=$(cat "$CORES/patches/gambatte"/*.patch | cksum | cut -d' ' -f1-2)
T=${TMPDIR:-/tmp}
SRC=${T%/}/test_gambatte_$HASH
if [ "$(cat "$SRC/.patched-sum" 2>/dev/null)" != "$SUM" ]; then
	rm -rf "$SRC"
	mkdir -p "$SRC"
	(
		cd "$SRC"
		git init -q
		git fetch -q --depth 1 https://github.com/libretro/gambatte-libretro "$HASH"
		git checkout -q FETCH_HEAD
	) || { echo "SKIP: the Game Boy link (Gambatte's source could not be fetched)"; exit 0; }
	sh "$CORES/apply-patches.sh" "$SRC" "$CORES/patches/gambatte" .patched-all
	echo "$SUM" > "$SRC/.patched-sum"
fi

L="$SRC/libgambatte"
# The 10 s wait for a reply is cut to 1 s, to keep the test short.
sed 's/^\(static const int REPLY_TIMEOUT_SECS = \)10;/\11;/' "$L/libretro/net_serial.cpp" > "$SRC/net_serial_test.cpp"
grep -q '^static const int REPLY_TIMEOUT_SECS = 1;' "$SRC/net_serial_test.cpp"
# C++98, as the core is built. gambatte.h leaves out stdint.h, which newer compilers want.
c++ -std=c++98 -O1 -Wall -DHAVE_NETWORK -include stdint.h -I"$L/libretro" -I"$L/libretro-common/include" -I"$L/include" -I"$L/src" -I"$SRC/common" \
	"$SRC/net_serial_test.cpp" "$D/test_net_serial.cpp" -o "$SRC/test_net_serial" -lpthread
"$SRC/test_net_serial"
