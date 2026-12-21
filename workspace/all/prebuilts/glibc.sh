#!/bin/bash
#
# Assemble the glibc 2.36 runtime that PortMaster ports built against a newer
# glibc than the firmware's 2.33 run on (#300: LTris, FNAF 1-4 and others,
# port.json min_glibc 2.34/2.35). Both platforms' firmware ships glibc 2.33
# and libstdc++ 6.0.28 (GLIBCXX_3.4.28), so one runtime serves both.
#
# Debian 12's arm64 libc6, libstdc++6 and libgcc-s1, pinned by sha256 and
# fetched from snapshot.debian.org (the main mirror drops superseded versions).
# Only the ports' own executables use it: the Ports launcher (pak/ports_launch.sh)
# has nxglibc.elf point their ELF interpreter at /tmp/nx_glibc/ld.so.1, a link
# to this folder. The system glibc and every other program are left alone.
#
# The loader is patched so that it uses this runtime without LD_LIBRARY_PATH
# (an exported LD_LIBRARY_PATH holding the new libc breaks every firmware
# program the port starts, which run on the old loader). Each path keeps its
# length, as the loader stores some of them with their size:
#   - its preload file, /etc/ld.so.preload, becomes /tmp/nx_glibc/load, which
#     lists this runtime's libraries. Preloaded, they come before any other
#     copy: LD_LIBRARY_PATH, and the RUNPATH /usr/lib some ports are linked
#     with (LTris, BoboBot), which held the firmware's libstdc++ 6.0.28 and
#     could hold its 2.33 libm, unusable with the new libc.
#   - its first default library folder, /lib/aarch64-linux-gnu/ (absent on the
#     device), becomes /tmp/nx_glibc/lib/ (padded with slashes), for libraries
#     a port loads later. The remaining defaults, /lib/ and /usr/lib/, still
#     find the firmware's GPU, SDL and ALSA libraries.
#   - its cache, /etc/ld.so.cache (absent on both firmwares today), becomes
#     /tmp/nx_glibc/nc, which never exists: a cache would map libc.so.6 to
#     the firmware's.
#
# Shared across platforms, so it is assembled once in the tg5040 toolchain
# image (for its tools; nothing is compiled); any other PLATFORM is refused.
#
# Runs INSIDE the toolchain container:
#   docker run --rm -v "$PWD/workspace":/root/workspace \
#     ghcr.io/loveretro/tg5040-toolchain:latest /bin/bash -c \
#     '. ~/.bashrc && cd /root/workspace && PLATFORM=tg5040 bash all/prebuilts/glibc.sh'
#
# Output: all/prebuilts/output/tg5040/SYSTEM/shared/glibc/ (ld.so.1, load,
# lib/); its licenses are committed in licenses/glibc.txt. Scratch lives in
# /tmp/glibc-build inside the container.
#
set -e

SNAPSHOT=https://snapshot.debian.org/file
# name, sha1 (snapshot.debian.org's file id), sha256
DEBS="
libc6_2.36-9+deb12u14_arm64.deb 85af57bf1f9fa075163e51c99d9536154c21ab7e 01f4330719fd4f65580e16ea5a0527f372fca750e8f588d26deaf09f2d3b1cf4
libstdc++6_12.2.0-14+deb12u1_arm64.deb d0ab5371c1259b637436b4e61381e47385386650 26e138c677a985775331373828a6c286c551ff397cb735d00e2383cb273d1cb2
libgcc-s1_12.2.0-14+deb12u1_arm64.deb 6534755fbb89e7bd0ef86c53fce6f34b4f7bfbd4 576926b283613db80168ddf76380a3bd877602778cf0d226caa7bfbfa71eacf3
"
# The libraries ports link against (glibc's debugging, profiling and legacy
# NIS/hesiod ones are left out); all but the NSS modules, which libc loads
# itself, are preloaded.
GLIBC_LIBS="libc.so.6 libm.so.6 libpthread.so.0 libdl.so.2 librt.so.1 libresolv.so.2 libutil.so.1 libanl.so.1"
NSS_LIBS="libnss_files.so.2 libnss_dns.so.2"
CXX_LIBS="libstdc++.so.6 libgcc_s.so.1"

if [ "$PLATFORM" != "tg5040" ]; then
    echo "glibc is shared: build it with PLATFORM=tg5040 (got '${PLATFORM}')" >&2
    exit 1
fi

PREBUILTS_DIR="$(cd "$(dirname "$0")" && pwd)"
OUT="$PREBUILTS_DIR/output/$PLATFORM/SYSTEM/shared/glibc"
BUILD_DIR=/tmp/glibc-build

rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR/root"
cd "$BUILD_DIR"

echo "$DEBS" | while read -r name sha1 sha256; do
    [ -n "$name" ] || continue
    wget -q "$SNAPSHOT/$sha1" -O "$name"
    echo "$sha256  $name" | sha256sum -c --quiet -
    mkdir "x" && (cd x && ar x "../$name" && tar -C ../root -xf data.tar.*) && rm -rf x
done

LIB=root/lib/aarch64-linux-gnu
rm -rf "$OUT"
mkdir -p "$OUT/lib"
for l in $GLIBC_LIBS $NSS_LIBS; do
    cp -L "$LIB/$l" "$OUT/lib/"
done
cp -L root/usr/lib/aarch64-linux-gnu/libstdc++.so.6 "$LIB/libgcc_s.so.1" "$OUT/lib/"
for l in $GLIBC_LIBS $CXX_LIBS; do
    echo "/tmp/nx_glibc/lib/$l"
done >"$OUT/load"

python3 - "$LIB/ld-linux-aarch64.so.1" "$OUT/ld.so.1" <<'EOF'
import sys
data = open(sys.argv[1], 'rb').read()
dirs = b'/lib/aarch64-linux-gnu/\0/usr/lib/aarch64-linux-gnu/\0/lib/\0/usr/lib/\0'
first = b'/tmp/nx_glibc/lib/'.ljust(len(b'/lib/aarch64-linux-gnu/'), b'/')
cache = b'/etc/ld.so.cache\0'
preload = b'/etc/ld.so.preload\0'
# Two copies of the folder list (the search path and the one --help prints)
# and one NUL-terminated cache and preload path; anything else means another
# loader.
assert data.count(dirs) == 2 and data.count(cache) == 1 and data.count(preload) == 1, 'unexpected ld.so layout'
data = data.replace(dirs, first + dirs[len(first):])
data = data.replace(cache, b'/tmp/nx_glibc/nc\0')
data = data.replace(preload, b'/tmp/nx_glibc/load\0')
open(sys.argv[2], 'wb').write(data)
EOF
chmod 755 "$OUT/ld.so.1"

echo "glibc runtime -> $OUT"
ls -l "$OUT" "$OUT/lib"
