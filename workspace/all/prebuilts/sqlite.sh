#!/bin/bash
#
# Build the libsqlite3.so.0 that PortMaster ports load from
# .system/shared/portslib (put on their LD_LIBRARY_PATH by the Ports launcher,
# tg5040 pak/ports_launch.sh). The tg5040 firmware ships SQLite 3.12 (2016);
# newer ports call sqlite3_prepare_v3 (3.20) and use upsert (3.24), e.g.
# Dusklight (#364). tg5050's firmware has 3.38 and does not use this copy.
# Only ports see it: the launcher and its apps keep the firmware's.
#
# Shared across platforms, so it is built once with the tg5040 toolchain; any
# other PLATFORM is refused. Linked dynamically against the device's glibc
# (the toolchain's static glibc aborts on the Brick's 4.9 kernel).
#
# Runs INSIDE the toolchain container:
#   docker run --rm -v "$PWD/workspace":/root/workspace \
#     ghcr.io/loveretro/tg5040-toolchain:latest /bin/bash -c \
#     '. ~/.bashrc && cd /root/workspace && PLATFORM=tg5040 bash all/prebuilts/sqlite.sh'
#
# Output: all/prebuilts/output/tg5040/SYSTEM/shared/portslib/libsqlite3.so.0
# (stripped). Scratch lives in /tmp/sqlite-build inside the container.
#
set -e

SQLITE_VERSION=3460100
SQLITE_URL="https://www.sqlite.org/2024/sqlite-amalgamation-${SQLITE_VERSION}.zip"
SQLITE_SHA256=77823cb110929c2bcb0f5d48e4833b5c59a8a6e40cdea3936b99e199dbbe5784

if [ "$PLATFORM" != "tg5040" ]; then
    echo "sqlite is shared: build it with PLATFORM=tg5040 (got '${PLATFORM}')" >&2
    exit 1
fi
if [ -z "$CROSS_COMPILE" ]; then
    echo "CROSS_COMPILE is not set: run this inside the toolchain container" >&2
    exit 1
fi

PREBUILTS_DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="$PREBUILTS_DIR/output/$PLATFORM/SYSTEM/shared/portslib/libsqlite3.so.0"
BUILD_DIR=/tmp/sqlite-build

rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

wget -q "$SQLITE_URL" -O sqlite.zip
echo "$SQLITE_SHA256  sqlite.zip" | sha256sum -c --quiet -
unzip -q sqlite.zip
cd "sqlite-amalgamation-${SQLITE_VERSION}"

# The options distributions build with (Debian's set, less ICU/Tcl).
"${CROSS_COMPILE}gcc" -shared -fPIC -O2 \
    -DSQLITE_THREADSAFE=1 \
    -DSQLITE_ENABLE_COLUMN_METADATA \
    -DSQLITE_ENABLE_FTS3 -DSQLITE_ENABLE_FTS3_PARENTHESIS \
    -DSQLITE_ENABLE_FTS4 -DSQLITE_ENABLE_FTS5 \
    -DSQLITE_ENABLE_RTREE \
    -DSQLITE_ENABLE_UNLOCK_NOTIFY \
    -DSQLITE_ENABLE_DBSTAT_VTAB \
    -DSQLITE_SECURE_DELETE \
    -Wl,-soname,libsqlite3.so.0 \
    -o libsqlite3.so.0 sqlite3.c -lpthread -ldl -lm
"${CROSS_COMPILE}strip" libsqlite3.so.0

mkdir -p "$(dirname "$OUT")"
cp libsqlite3.so.0 "$OUT"
echo "libsqlite3.so.0 -> $OUT"
