#!/usr/bin/env bash
# Host test for the prebuilts rules (Makefile, scripts/prebuilts.sh) with a stand-in
# docker: only current prebuilts ship, a changed source or image stops the build, and
# files nothing builds any more stay out.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$PWD"; TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAIL=0; fail() { echo "FAIL: $*" >&2; FAIL=1; }

T="$TMP/t"; OUT=workspace/all/prebuilts/output
mkdir -p "$T/scripts" "$T/workspace/all/prebuilts" "$T/workspace/all/other/sdl2-drastic" "$T/build" "$TMP/bin"
cp scripts/prebuilts.sh "$T/scripts/"; cp toolchains.mk .gitignore "$T/"
for n in ffplay rsync sqlite glibc sdl2-drastic tun-ko; do echo "# $n" > "$T/workspace/all/prebuilts/$n.sh"; done
echo fix > "$T/workspace/all/other/sdl2-drastic/fix.patch"
echo "include $ROOT/Makefile" > "$T/Makefile"
git -C "$T" init -q
# builds one file, named after the prebuilt, into the folder mounted as output/
cat > "$TMP/bin/docker" <<'D'
#!/bin/sh
for a in "$@"; do
	case "$a" in *:/root/workspace/all/prebuilts/output) DIR=${a%%:*} ;; esac
	CMD=$a
done
PLAT=$(echo "$CMD" | sed 's/.*PLATFORM=\([a-z0-9]*\) .*/\1/')
NAME=${DIR##*/}
echo "$NAME/$PLAT" >> "$DOCKER_LOG"
[ "$NAME" != "${BREAK:-}" ] || exit 1
rm -rf "${DIR:?}/$PLAT"
mkdir -p "$DIR/$PLAT/SYSTEM"
echo "$NAME" > "$DIR/$PLAT/SYSTEM/$NAME"
D
chmod +x "$TMP/bin/docker"; export DOCKER_LOG="$TMP/log" PATH="$TMP/bin:$PATH"; : > "$DOCKER_LOG"
mk() { make -C "$T" "$@" > "$TMP/out" 2>&1; }

! mk prebuilts PLATFORM=tg5050 || fail "missing prebuilts accepted"
grep -q 'ffplay/tg5040 is missing' "$TMP/out" || fail "a tg5050 build does not ask for the shared ones"
mk build-prebuilts PLATFORM=tg5050 || { cat "$TMP/out" >&2; fail "build-prebuilts failed"; }
[ "$(sort "$DOCKER_LOG" | tr '\n' ' ')" = "ffplay/tg5040 glibc/tg5040 rsync/tg5040 sdl2-drastic/tg5050 sqlite/tg5040 tun-ko/tg5050 " ] \
	|| fail "built: $(tr '\n' ' ' < "$DOCKER_LOG")"
mkdir -p "$T/$OUT/mupen64plus/tg5050/SYSTEM" "$T/$OUT/tg5050/SYSTEM"
touch "$T/$OUT/mupen64plus/tg5050/SYSTEM/retired" "$T/$OUT/tg5050/SYSTEM/old-layout"
mk prebuilts PLATFORM=tg5050 || fail "current prebuilts refused"
[ "$(ls "$T/build/SYSTEM" | LC_ALL=C sort | tr '\n' ' ')" = "ffplay glibc rsync sdl2-drastic sqlite tun-ko " ] || fail "copied: $(ls "$T/build/SYSTEM")"

: > "$DOCKER_LOG"; mk build-prebuilts PLATFORM=tg5050; [ ! -s "$DOCKER_LOG" ] || fail "current prebuilts were built again"
echo changed >> "$T/workspace/all/other/sdl2-drastic/fix.patch"
! mk prebuilts PLATFORM=tg5050 || fail "a changed patch was accepted"
grep -q 'sdl2-drastic/tg5050 is older' "$TMP/out" || fail "the old prebuilt is not named"
! BREAK=sdl2-drastic mk build-prebuilts PLATFORM=tg5050 || fail "a failed build passed"
! mk prebuilts PLATFORM=tg5050 || fail "the output of a failed build was accepted"
: > "$DOCKER_LOG"; mk build-prebuilts PLATFORM=tg5050 || fail "rebuild failed"
[ "$(cat "$DOCKER_LOG")" = "sdl2-drastic/tg5050" ] || fail "rebuilt more than the old one"
mk prebuilts PLATFORM=tg5050 || fail "the rebuilt prebuilt was refused"

sed -i.bak 's/^\(TOOLCHAIN_IMAGE_tg5050=\).*/\1other/' "$T/toolchains.mk"
! mk prebuilts PLATFORM=tg5050 || fail "another toolchain image was accepted"
! grep -q 'tg5040 is older' "$TMP/out" || fail "tg5050's image made tg5040's prebuilts old"
[ "$FAIL" = 0 ] && echo "PASS: prebuilts" || exit 1
