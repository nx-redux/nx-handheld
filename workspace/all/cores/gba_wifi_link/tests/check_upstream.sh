#!/bin/sh
# check_upstream.sh: fails unless rfu.c and serial_proto.c are gpSP's own files
# at the pinned commit with patches 001, 002, 007, 009 and 010 applied, with only the
# "common.h" include swapped for gwl_shim.h. That keeps the wire protocol
# exactly gpSP's. The patched checkout is cached and reused by run_tests.sh:
# the last line printed is its path. Exits 75 when gpSP cannot be fetched.
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
CORES=$(cd "$D/.." && pwd)
WS=$(cd "$CORES/../.." && pwd)
# Same commit the gpSP core builds from, so a pin bump re-checks this port.
HASH=$(sed -n 's/^gpsp_HASH *= *//p' "$WS/all/cores/cores.mk")
[ -n "$HASH" ] || { echo "error: gpsp_HASH not found in all/cores/cores.mk" >&2; exit 1; }
PATCHES=""
for N in 001-rfu_disconnect_fix 002-rfu_queue_size 007-rfu-net-bounds 009-link-buffer-bounds 010-rfu-close-after-data; do
	PATCHES="$PATCHES $CORES/patches/gpsp/$N.patch"
done
SUM=$(cat $PATCHES | cksum | cut -d' ' -f1-2)
T=${TMPDIR:-/tmp}
SRC=${T%/}/gwl_gpsp_$HASH
if [ "$(cat "$SRC/.gwl-patched" 2>/dev/null)" != "$SUM" ]; then
	rm -rf "$SRC"
	mkdir -p "$SRC"
	(
		cd "$SRC"
		git init -q
		git fetch -q --depth 1 https://github.com/libretro/gpsp "$HASH" || exit 75
		git checkout -q FETCH_HEAD
		# libretro.c hunks may sit on patches that are not applied here.
		for P in $PATCHES; do git apply -p1 --include=rfu.c --include=serial_proto.c < "$P"; done
	) >&2
	echo "$SUM" > "$SRC/.gwl-patched"
fi
FAIL=0
for F in rfu.c serial_proto.c; do
	if [ ! -f "$D/$F" ]; then
		echo "check_upstream: $F missing" >&2
		FAIL=1
		continue
	fi
	sed 's|^#include "common.h"$|#include "gwl_shim.h"|' "$SRC/$F" > "$SRC/$F.gwl"
	if ! diff -u "$SRC/$F.gwl" "$D/$F" >&2; then
		echo "check_upstream: $F differs from gpSP $HASH + 001/002/007/009/010" >&2
		FAIL=1
	fi
done
[ "$FAIL" = 0 ] || exit 1
echo "check_upstream: rfu.c, serial_proto.c match gpSP $HASH + 001/002/007/009/010" >&2
echo "$SRC"
